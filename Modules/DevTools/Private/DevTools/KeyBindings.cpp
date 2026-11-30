#include <Core/IO/FileStream.h>
#include <Core/Logging/Logger.h>
#include <Core/Strings/Encoding.h>
#include <DevTools/KeyBindings.h>
#include <Scripting/Marshal.h>
#include <lua.h>
#include <lualib.h>

namespace FE::Commands
{
    namespace
    {
        using Scripting::ToStringView;

        using Input::Core::Key;

        constexpr festd::ascii_view kTextInputContext = "textInput";
        constexpr festd::ascii_view kGlobalContext = "global";
        constexpr uint32_t kMaxSegmentSize = 128;


        struct KeyName final
        {
            festd::ascii_view m_name;
            Key m_key;
        };


        constexpr KeyName kKeyNames[] = {
#define FE_KEY_NAME(name, vk) { #name, Key::k##name },
            FE_EXPAND_KEYS(FE_KEY_NAME)
#undef FE_KEY_NAME
        };


        //! Short names; the first name of a key is the one Format writes.
        constexpr KeyName kKeyAliases[] = {
            { "`", Key::kGraveAccent },    { "-", Key::kMinus },     { "=", Key::kEqual },        { "[", Key::kLeftBracket },
            { "]", Key::kRightBracket },   { ";", Key::kSemicolon }, { "'", Key::kApostrophe },   { ",", Key::kComma },
            { ".", Key::kPeriod },         { "/", Key::kSlash },     { "\\", Key::kBackslash },   { "Left", Key::kLeftArrow },
            { "Right", Key::kRightArrow }, { "Up", Key::kUpArrow },  { "Down", Key::kDownArrow },
        };


        //! Names that only Parse reads.
        constexpr KeyName kParsedAliases[] = {
            { "Del", Key::kDelete },
            { "Esc", Key::kEscape },
            { "Return", Key::kEnter },
            { "Grave", Key::kGraveAccent },
        };


        [[nodiscard]] bool EqualsIgnoreCase(const festd::ascii_view lhs, const festd::ascii_view rhs)
        {
            if (lhs.size() != rhs.size())
                return false;

            for (uint32_t index = 0; index < lhs.size(); ++index)
            {
                if (ASCII::ToLower(lhs[index]) != ASCII::ToLower(rhs[index]))
                    return false;
            }

            return true;
        }


        [[nodiscard]] festd::ascii_view Strip(festd::ascii_view text)
        {
            while (!text.empty() && text.front() == ' ')
                text.remove_prefix(1);

            while (!text.empty() && text.back() == ' ')
                text.remove_suffix(1);

            return text;
        }


        [[nodiscard]] Key ParseKey(const festd::ascii_view name)
        {
            if (name.size() == 1 && ASCII::IsLetter(name[0]))
                return static_cast<Key>(ASCII::ToUpper(name[0]));

            if (name.size() == 1 && ASCII::IsDigit(name[0]))
                return static_cast<Key>(name[0]);

            for (const KeyName& alias : kKeyAliases)
            {
                if (EqualsIgnoreCase(alias.m_name, name))
                    return alias.m_key;
            }

            for (const KeyName& alias : kParsedAliases)
            {
                if (EqualsIgnoreCase(alias.m_name, name))
                    return alias.m_key;
            }

            for (const KeyName& key : kKeyNames)
            {
                if (EqualsIgnoreCase(key.m_name, name))
                    return key.m_key;
            }

            return Key::kInvalid;
        }


        void AppendKeyName(const Key key, festd::string& result)
        {
            const auto code = festd::to_underlying(key);
            const bool isLetterOrDigit = (code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9');
            if (isLetterOrDigit)
            {
                result += static_cast<char>(code);
                return;
            }

            for (const KeyName& alias : kKeyAliases)
            {
                if (alias.m_key != key)
                    continue;

                result.append(alias.m_name.data(), static_cast<uint32_t>(alias.m_name.size()));
                return;
            }

            for (const KeyName& name : kKeyNames)
            {
                if (name.m_key != key)
                    continue;

                result.append(name.m_name.data(), static_cast<uint32_t>(name.m_name.size()));
                return;
            }

            result += "?";
        }


        [[nodiscard]] bool IsModifier(const Key key)
        {
            // The platform also reports the side-independent VK_SHIFT, VK_CONTROL and VK_MENU codes.
            constexpr uint32_t kShift = 0x10;
            constexpr uint32_t kControl = 0x11;
            constexpr uint32_t kMenu = 0x12;

            const auto code = festd::to_underlying(key);
            if (code == kShift || code == kControl || code == kMenu)
                return true;

            switch (key)
            {
            case Key::kLeftShift:
            case Key::kRightShift:
            case Key::kLeftCtrl:
            case Key::kRightCtrl:
            case Key::kLeftAlt:
            case Key::kRightAlt:
            case Key::kLeftSuper:
            case Key::kRightSuper:
                return true;
            default:
                return false;
            }
        }


        [[nodiscard]] bool IsHeld(const festd::bitset<256>& held, const Key key)
        {
            return held.test(festd::to_underlying(key));
        }


        [[nodiscard]] KeyModifiers GetModifiers(const festd::bitset<256>& held)
        {
            KeyModifiers result = KeyModifiers::kNone;
            if (held.test(0x11) || IsHeld(held, Key::kLeftCtrl) || IsHeld(held, Key::kRightCtrl))
                result |= KeyModifiers::kCtrl;

            if (held.test(0x10) || IsHeld(held, Key::kLeftShift) || IsHeld(held, Key::kRightShift))
                result |= KeyModifiers::kShift;

            if (held.test(0x12) || IsHeld(held, Key::kLeftAlt) || IsHeld(held, Key::kRightAlt))
                result |= KeyModifiers::kAlt;

            return result;
        }


        //! @brief Read an optional string field; false when the field holds something else.
        bool ReadStringField(lua_State* state, const int32_t table, const char* name, festd::string& result, bool& isPresent)
        {
            lua_getfield(state, table, name);
            isPresent = !lua_isnil(state, -1);
            festd::string_view text;
            const bool isValid = !isPresent || ToStringView(state, -1, text);
            if (isPresent && isValid)
                result = text;

            lua_pop(state, 1);
            return isValid;
        }


        void SetBindingLabel(const KeyBinding& binding, festd::string& result)
        {
            if (!binding.m_label.empty())
            {
                result = binding.m_label;
                return;
            }

            result = "key binding ";
            binding.m_keys.Format(result);
        }
    } // namespace


    bool KeyChord::Parse(const festd::string_view text, KeyChord& result)
    {
        result = {};
        const festd::ascii_view chord = Strip(festd::ascii_view{ text.data(), text.size() });
        if (chord.empty())
            return false;

        // The key follows the last "+", except that a chord ending in "+" names that key, e.g. "Ctrl++".
        festd::ascii_view keyName;
        festd::ascii_view modifiers;
        const bool endsWithPlus = chord.back() == '+' && (chord.size() == 1 || chord[chord.size() - 2] == '+');
        if (endsWithPlus)
        {
            keyName = "+";
            modifiers = chord.substr(0, chord.size() > 1 ? chord.size() - 2 : 0);
        }
        else
        {
            const size_t separator = chord.rfind('+');
            keyName = separator == festd::ascii_view::npos ? chord : Strip(chord.substr(separator + 1));
            modifiers = separator == festd::ascii_view::npos ? festd::ascii_view{} : chord.substr(0, separator);
        }

        result.m_key = keyName == "+" ? Key::kEqual : ParseKey(keyName);
        if (!result.IsValid())
            return false;

        while (!modifiers.empty())
        {
            const size_t separator = modifiers.find('+');
            const festd::ascii_view token = Strip(modifiers.substr(0, separator));
            if (EqualsIgnoreCase(token, "ctrl") || EqualsIgnoreCase(token, "control"))
                result.m_modifiers |= KeyModifiers::kCtrl;
            else if (EqualsIgnoreCase(token, "shift"))
                result.m_modifiers |= KeyModifiers::kShift;
            else if (EqualsIgnoreCase(token, "alt"))
                result.m_modifiers |= KeyModifiers::kAlt;
            else
                return false;

            if (separator == festd::ascii_view::npos)
                break;

            modifiers = modifiers.substr(separator + 1);
        }

        return true;
    }


    void KeyChord::Format(festd::string& result) const
    {
        if (festd::to_underlying(m_modifiers & KeyModifiers::kCtrl))
            result += "Ctrl+";

        if (festd::to_underlying(m_modifiers & KeyModifiers::kShift))
            result += "Shift+";

        if (festd::to_underlying(m_modifiers & KeyModifiers::kAlt))
            result += "Alt+";

        AppendKeyName(m_key, result);
    }


    void KeyContext::Clear()
    {
        m_tags.clear();
        m_facts.clear();
        m_isTextInput = false;
    }


    void KeyContext::AddTag(const Env::Name tag)
    {
        if (!HasTag(tag))
            m_tags.push_back(tag);
    }


    bool KeyContext::HasTag(const Env::Name tag) const
    {
        return festd::find(m_tags, tag) != m_tags.end();
    }


    void KeyContext::SetFact(const festd::ascii_view name, const bool value)
    {
        Fact& fact = FindOrAdd(name);
        fact.m_number = value ? 1.0 : 0.0;
        fact.m_isBoolean = true;
    }


    void KeyContext::SetFact(const festd::ascii_view name, const double value)
    {
        Fact& fact = FindOrAdd(name);
        fact.m_number = value;
        fact.m_isBoolean = false;
    }


    KeyContext::Fact& KeyContext::FindOrAdd(const festd::ascii_view name)
    {
        for (Fact& fact : m_facts)
        {
            if (festd::string_view{ fact.m_name } == festd::string_view{ name })
                return fact;
        }

        Fact& fact = m_facts.push_back();
        fact.m_name = festd::string{ name };
        return fact;
    }


    KeyBindings::KeyBindings(ScriptHost& scripts)
        : m_scripts(&scripts)
    {
        m_conditions = scripts.GetVM().CreateEnvironment();
    }


    KeyBindings::~KeyBindings()
    {
        for (KeyBindingLayer& layer : m_layers)
        {
            for (KeyBinding& binding : layer.m_bindings)
                ReleaseFunction(binding.m_function);
        }

        m_scripts->GetVM().ReleaseEnvironment(m_conditions);
    }


    void KeyBindings::AddAction(const festd::ascii_view name, KeyAction action)
    {
        ActionEntry& entry = m_actions.push_back();
        entry.m_name = festd::string{ name };
        entry.m_action = std::move(action);
    }


    bool KeyBindings::Bind(const Env::Name context, const festd::string_view keys, const festd::string_view run,
                           const festd::string_view when, const festd::string_view label)
    {
        KeyBinding binding;
        if (!KeyChord::Parse(keys, binding.m_keys))
        {
            Logger::LogError("Key binding '{}' names unknown keys", keys);
            return false;
        }

        binding.m_run = run;
        binding.m_when = when;
        binding.m_label = label;
        FindOrAddLayer(context).m_bindings.push_back(std::move(binding));
        return true;
    }


    void KeyBindings::SetLayer(const Env::Name context, const int32_t priority, const bool modal)
    {
        KeyBindingLayer& layer = FindOrAddLayer(context);
        layer.m_priority = priority;
        layer.m_modal = modal;
    }


    bool KeyBindings::LoadOverrideFile(const IO::Path& path, festd::string& error)
    {
        auto file = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
        if (!file || (*file)->Length() > Constants::kMaxU32)
        {
            error = Fmt::Format("cannot read '{}'", path);
            return false;
        }

        festd::vector<char> source(static_cast<uint32_t>((*file)->Length()));
        if ((*file)->ReadToBuffer(source.data(), source.size()) != source.size() || !UTF8::IsValid(source.data(), source.size()))
        {
            error = Fmt::Format("'{}' is not valid UTF-8", path);
            return false;
        }

        const IO::PathView view{ path };
        const festd::string name{ view.filename() };
        return LoadOverrides(name, festd::string_view{ source.data(), source.size() }, error);
    }


    bool KeyBindings::LoadOverrides(const festd::string_view name, const festd::string_view source, festd::string& error)
    {
        Scripting::VM& vm = m_scripts->GetVM();
        const Scripting::ScriptID script = vm.Start(name, source, error);
        if (!script.IsValid())
            return false;

        const Scripting::RunStatus status = vm.Resume(script, 0, error);
        if (status != Scripting::RunStatus::kFinished)
        {
            if (status == Scripting::RunStatus::kYielded)
                error = Fmt::Format("{}: binding files cannot wait", name);

            vm.Release(script);
            return false;
        }

        lua_State* thread = vm.GetThread(script);
        if (!lua_istable(thread, -1))
        {
            error = Fmt::Format("{}: a binding file returns a list of layers", name);
            vm.Release(script);
            return false;
        }

        const int32_t layers = lua_gettop(thread);
        const int32_t count = lua_objlen(thread, layers);
        for (int32_t index = 1; index <= count; ++index)
        {
            lua_rawgeti(thread, layers, index);
            festd::string layerError;
            const bool isRead = lua_istable(thread, -1) && ReadOverrideLayer(thread, lua_gettop(thread), layerError);
            lua_pop(thread, 1);
            if (isRead)
                continue;

            error = Fmt::Format("{}: layer {}: {}", name, index, layerError.empty() ? "expected a table" : layerError);
            vm.Release(script);
            return false;
        }

        vm.Release(script);
        return true;
    }


    void KeyBindings::Dispatch(const festd::span<const KeyEvent> events)
    {
        m_areFactsWritten = false;
        for (const KeyEvent& event : events)
        {
            const auto code = festd::to_underlying(event.m_key);
            if (code == 0 || code >= 256)
                continue;

            if (!event.m_isDown)
            {
                m_heldKeys.reset(code);
                continue;
            }

            const bool isRepeat = m_heldKeys.test(code);
            m_heldKeys.set(code);
            if (isRepeat || IsModifier(event.m_key))
                continue;

            Press(KeyChord{ event.m_key, GetModifiers(m_heldKeys) });
        }
    }


    void KeyBindings::ReleaseKeys()
    {
        m_heldKeys.reset();
    }


    bool KeyBindings::FindShortcut(const festd::string_view run, festd::string& result) const
    {
        const KeyBinding* found = nullptr;
        int32_t foundPriority = 0;
        for (const KeyBindingLayer& layer : m_layers)
        {
            for (const KeyBinding& binding : layer.m_bindings)
            {
                const bool matches = binding.m_function == 0 && festd::string_view{ binding.m_run } == run;
                if (!matches || (found && foundPriority >= layer.m_priority))
                    continue;

                found = &binding;
                foundPriority = layer.m_priority;
            }
        }

        if (found == nullptr)
            return false;

        result.clear();
        found->m_keys.Format(result);
        return true;
    }


    KeyBindingLayer& KeyBindings::FindOrAddLayer(const Env::Name context)
    {
        for (KeyBindingLayer& layer : m_layers)
        {
            if (layer.m_context == context)
                return layer;
        }

        KeyBindingLayer& layer = m_layers.push_back();
        layer.m_context = context;
        return layer;
    }


    void KeyBindings::Press(const KeyChord chord)
    {
        festd::inline_vector<const KeyBindingLayer*, 16> active;
        for (const KeyBindingLayer& layer : m_layers)
        {
            if (IsActive(layer))
                active.push_back(&layer);
        }

        // Stable, so layers of equal priority keep the order they were added in.
        for (uint32_t index = 1; index < active.size(); ++index)
        {
            for (uint32_t other = index; other > 0 && active[other]->m_priority > active[other - 1]->m_priority; --other)
                std::swap(active[other], active[other - 1]);
        }

        for (const KeyBindingLayer* layer : active)
        {
            for (const KeyBinding& binding : layer->m_bindings)
            {
                if (binding.m_keys != chord || !Evaluate(binding))
                    continue;

                // Running may change the bindings, e.g. a script that loads a binding file.
                const KeyBinding copy = binding;
                Run(copy);
                return;
            }

            if (layer->m_modal)
                return;
        }
    }


    bool KeyBindings::IsActive(const KeyBindingLayer& layer) const
    {
        const festd::ascii_view context = layer.m_context.IsValid() ? festd::ascii_view{ layer.m_context } : festd::ascii_view{};
        if (m_context.m_isTextInput)
            return context == kTextInputContext;

        return context == kGlobalContext || m_context.HasTag(layer.m_context);
    }


    bool KeyBindings::Evaluate(const KeyBinding& binding)
    {
        if (binding.m_when.empty())
            return true;

        if (!m_areFactsWritten)
        {
            WriteFacts();
            m_areFactsWritten = true;
        }

        Scripting::VM& vm = m_scripts->GetVM();
        festd::string error;
        const festd::string source = Fmt::Format("return ({})", binding.m_when);
        const Scripting::ScriptID script = vm.Start("when", source, error, m_conditions);
        if (!script.IsValid())
        {
            Logger::LogError("Key binding condition '{}': {}", binding.m_when, error);
            return false;
        }

        const Scripting::RunStatus status = vm.Resume(script, 0, error);
        lua_State* thread = vm.GetThread(script);
        const bool holds = status == Scripting::RunStatus::kFinished && lua_gettop(thread) > 0 && lua_toboolean(thread, -1);
        if (status == Scripting::RunStatus::kFailed)
            Logger::LogError("Key binding condition '{}': {}", binding.m_when, error);

        vm.Release(script);
        return holds;
    }


    void KeyBindings::Run(const KeyBinding& binding)
    {
        festd::string label;
        SetBindingLabel(binding, label);

        festd::string error;
        if (binding.m_function != 0)
        {
            if (!m_scripts->RunFunction(label, binding.m_function, Source::kKeyBinding, error).IsValid())
                Logger::LogError("{}: {}", label, error);

            return;
        }

        for (ActionEntry& action : m_actions)
        {
            if (festd::string_view{ action.m_name } != festd::string_view{ binding.m_run })
                continue;

            action.m_action();
            return;
        }

        CommandHost& host = m_scripts->GetCommands();
        const festd::ascii_view run{ binding.m_run.data(), binding.m_run.size() };
        if (const CommandInfo* info = host.GetRegistry().Find(run))
        {
            Rtti::Any command;
            if (!command.Emplace(*info->m_type))
            {
                Logger::LogError("{}: the command cannot be constructed", info->m_name);
                return;
            }

            const Env::Name stepLabel =
                binding.m_label.empty() ? info->m_name : Env::Name{ std::string_view{ label.data(), label.size() } };
            RequestOptions options;
            options.m_source = Source::kKeyBinding;
            host.BeginTransaction(Source::kKeyBinding, stepLabel);
            host.Execute(*info->m_type, *AsCommand(*info->m_type, command.GetValue()), options);
            host.EndTransaction();
            return;
        }

        if (!m_scripts->Run(label, binding.m_run, error, Source::kKeyBinding).IsValid())
            Logger::LogError("{}: {}", label, error);
    }


    void KeyBindings::ReleaseFunction(int32_t& reference)
    {
        if (reference == 0)
            return;

        lua_unref(m_scripts->GetVM().GetState(), reference);
        reference = 0;
    }


    void KeyBindings::WriteFacts()
    {
        lua_State* thread = m_scripts->GetVM().GetEnvironmentThread(m_conditions);
        lua_pushvalue(thread, LUA_GLOBALSINDEX);
        const int32_t globals = lua_gettop(thread);
        lua_cleartable(thread, globals);

        lua_pushboolean(thread, m_context.m_isTextInput);
        lua_setfield(thread, globals, "textInput");

        for (const KeyContext::Fact& fact : m_context.GetFacts())
        {
            // Raw access only: reads through to the VM's read-only globals, e.g. the selection namespace, must not happen.
            lua_pushvalue(thread, globals);
            const festd::string& name = fact.m_name;
            uint32_t start = 0;
            while (true)
            {
                uint32_t end = start;
                while (end < name.size() && name.byte_at(end) != '.')
                    ++end;

                char segment[kMaxSegmentSize];
                const uint32_t size = Math::Min(end - start, kMaxSegmentSize - 1);
                memcpy(segment, name.data() + start, size);
                segment[size] = 0;

                if (end >= name.size())
                {
                    if (fact.m_isBoolean)
                        lua_pushboolean(thread, fact.m_number != 0.0);
                    else
                        lua_pushnumber(thread, fact.m_number);

                    lua_setfield(thread, -2, segment);
                    break;
                }

                lua_pushstring(thread, segment);
                lua_rawget(thread, -2);
                if (!lua_istable(thread, -1))
                {
                    lua_pop(thread, 1);
                    lua_newtable(thread);
                    lua_pushstring(thread, segment);
                    lua_pushvalue(thread, -2);
                    lua_rawset(thread, -4);
                }

                lua_remove(thread, -2);
                start = end + 1;
            }

            lua_pop(thread, 1);
        }

        lua_pop(thread, 1);
    }


    bool KeyBindings::ReadOverrideLayer(lua_State* state, const int32_t table, festd::string& error)
    {
        festd::string context;
        bool hasContext = false;
        if (!ReadStringField(state, table, "context", context, hasContext) || !hasContext || context.empty())
        {
            error = "'context' names the context tag of the layer, e.g. \"viewport\"";
            return false;
        }

        KeyBindingLayer& layer = FindOrAddLayer(Env::Name{ std::string_view{ context.data(), context.size() } });
        lua_getfield(state, table, "priority");
        if (lua_isnumber(state, -1))
            layer.m_priority = static_cast<int32_t>(lua_tonumber(state, -1));

        lua_pop(state, 1);
        lua_getfield(state, table, "modal");
        if (lua_isboolean(state, -1))
            layer.m_modal = lua_toboolean(state, -1) != 0;

        lua_pop(state, 1);

        lua_getfield(state, table, "bindings");
        const int32_t bindings = lua_gettop(state);
        const int32_t count = lua_istable(state, bindings) ? lua_objlen(state, bindings) : 0;
        for (int32_t index = 1; index <= count; ++index)
        {
            lua_rawgeti(state, bindings, index);
            const int32_t entry = lua_gettop(state);
            KeyBinding binding;
            festd::string keys;
            bool hasKeys = false;
            bool hasWhen = false;
            bool hasLabel = false;
            const bool isTable = lua_istable(state, entry);
            const bool hasValidKeys = isTable && ReadStringField(state, entry, "keys", keys, hasKeys) && hasKeys
                && KeyChord::Parse(keys, binding.m_keys);
            const bool hasValidText = isTable && ReadStringField(state, entry, "when", binding.m_when, hasWhen)
                && ReadStringField(state, entry, "label", binding.m_label, hasLabel);
            if (!hasValidKeys || !hasValidText)
            {
                lua_pop(state, 2);
                error = Fmt::Format("binding {}: expected keys such as \"Ctrl+S\" and optional when and label strings", index);
                return false;
            }

            lua_getfield(state, entry, "run");
            const bool removes = lua_isboolean(state, -1) && !lua_toboolean(state, -1);
            festd::string_view run;
            if (lua_isfunction(state, -1))
            {
                binding.m_function = lua_ref(state, -1);
            }
            else if (ToStringView(state, -1, run) && !run.empty())
            {
                binding.m_run = run;
            }
            else if (!removes)
            {
                lua_pop(state, 3);
                error = Fmt::Format("binding {} ({}): run is a run name, Luau source, a function or false", index, keys);
                return false;
            }

            lua_pop(state, 2);

            KeyBinding* existing = nullptr;
            for (KeyBinding& candidate : layer.m_bindings)
            {
                if (candidate.m_keys == binding.m_keys)
                    existing = &candidate;
            }

            if (existing != nullptr)
            {
                ReleaseFunction(existing->m_function);
                if (removes)
                    layer.m_bindings.erase(layer.m_bindings.begin() + static_cast<uint32_t>(existing - layer.m_bindings.data()));
                else
                    *existing = std::move(binding);
            }
            else if (!removes)
            {
                layer.m_bindings.push_back(std::move(binding));
            }
        }

        lua_pop(state, 1);
        return true;
    }
} // namespace FE::Commands
