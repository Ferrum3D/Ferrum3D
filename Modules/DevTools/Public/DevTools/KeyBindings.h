#pragma once
#include <DevTools/ScriptHost.h>
#include <Framework/Input/Core/Keys.h>
#include <festd/fixed_function.h>

namespace FE::Commands
{
    enum class KeyModifiers : uint8_t
    {
        kNone = 0,
        kCtrl = 1 << 0,
        kShift = 1 << 1,
        kAlt = 1 << 2,
    };

    FE_ENUM_OPERATORS(KeyModifiers);


    //! @brief A key with the modifiers held while it is pressed, e.g. Ctrl+Shift+Z.
    struct KeyChord final
    {
        Input::Core::Key m_key = Input::Core::Key::kInvalid;
        KeyModifiers m_modifiers = KeyModifiers::kNone;

        //! @brief Parse "Ctrl+Shift+Z", "`", "F5" or "Delete"; modifier and key names are case-insensitive.
        static bool Parse(festd::string_view text, KeyChord& result);

        //! @brief Append the text form that Parse reads, e.g. "Ctrl+Shift+Z".
        void Format(festd::string& result) const;

        [[nodiscard]] bool IsValid() const
        {
            return m_key != Input::Core::Key::kInvalid;
        }

        friend bool operator==(const KeyChord&, const KeyChord&) = default;
    };


    struct KeyBinding final
    {
        KeyChord m_keys;
        //! An action added with KeyBindings::AddAction, a command name such as "history.undo", or Luau source.
        festd::string m_run;
        //! Luau expression over the context facts, e.g. "selection.any and not viewport.hovered"; empty always holds.
        festd::string m_when;
        //! Label of the undo step; empty uses the command name, or "key binding" for Luau.
        festd::string m_label;
        //! Function of a binding file, referenced with lua_ref; zero when m_run is used.
        int32_t m_function = 0;
    };


    //! @brief Bindings that apply while their context tag is active.
    struct KeyBindingLayer final
    {
        //! Context tag that activates the layer, e.g. "global", "viewport", "hierarchy". "textInput" layers are the only ones
        //! active while a text field has keyboard focus.
        Env::Name m_context;
        //! Layers with higher priorities match first.
        int32_t m_priority = 0;
        //! While active, layers with lower priorities do not match.
        bool m_modal = false;
        festd::vector<KeyBinding> m_bindings;
    };


    //! @brief What key bindings can see, rebuilt every frame by the application: active tags and named facts.
    struct KeyContext final
    {
        struct Fact final
        {
            festd::string m_name;
            double m_number = 0.0;
            bool m_isBoolean = false;
        };

        void Clear();

        void AddTag(Env::Name tag);
        [[nodiscard]] bool HasTag(Env::Name tag) const;

        //! @brief Set a fact that `when` expressions read by its dotted name, e.g. "selection.any".
        void SetFact(festd::ascii_view name, bool value);
        void SetFact(festd::ascii_view name, double value);

        [[nodiscard]] festd::span<const Fact> GetFacts() const
        {
            return m_facts;
        }

        //! A text field has keyboard focus; only "textInput" layers match.
        bool m_isTextInput = false;

    private:
        Fact& FindOrAdd(festd::ascii_view name);

        festd::inline_vector<Env::Name, 8> m_tags;
        festd::vector<Fact> m_facts;
    };


    struct KeyEvent final
    {
        Input::Core::Key m_key = Input::Core::Key::kInvalid;
        bool m_isDown = false;
    };


    using KeyAction = festd::fixed_function<32, void()>;


    //! @brief Contextual key bindings that run actions, commands and Luau.
    //!
    //! A key press runs the first binding of the active layers, in priority order, whose keys match and whose `when` holds;
    //! held keys do not repeat. Commands and Luau run through the script host with the key binding source, so each binding
    //! records one undo step labeled with its label.
    struct KeyBindings final
    {
        explicit KeyBindings(ScriptHost& scripts);
        ~KeyBindings();

        KeyBindings(const KeyBindings&) = delete;
        KeyBindings& operator=(const KeyBindings&) = delete;

        //! @brief Run native code for a run name, e.g. "console.toggle"; actions take precedence over commands.
        void AddAction(festd::ascii_view name, KeyAction action);

        //! @brief Add a binding to the layer of a context, creating the layer; returns false for keys that do not parse.
        bool Bind(Env::Name context, festd::string_view keys, festd::string_view run, festd::string_view when = {},
                  festd::string_view label = {});

        //! @brief Set the priority and modality of the layer of a context, creating it.
        void SetLayer(Env::Name context, int32_t priority, bool modal = false);

        //! @brief Merge the layers returned by a Luau binding file over the current ones.
        //!
        //! The file returns { { context = "viewport", priority = 10, bindings = { { keys = "F", run = "...", when = "..." } } } }.
        //! A binding with the keys of an existing one in the same context replaces it; run = false removes it. run is a run
        //! name or Luau source, or a function. Layers before an invalid one stay merged.
        bool LoadOverrides(festd::string_view name, festd::string_view source, festd::string& error);
        bool LoadOverrideFile(const IO::Path& path, festd::string& error);

        [[nodiscard]] KeyContext& GetContext()
        {
            return m_context;
        }

        //! @brief Run the bindings of the key presses of a frame against the current context.
        void Dispatch(festd::span<const KeyEvent> events);

        //! @brief Forget held keys, e.g. when the window loses focus and their releases go elsewhere.
        void ReleaseKeys();

        //! @brief The keys of the binding that runs a name, from the layer with the highest priority, for menus.
        bool FindShortcut(festd::string_view run, festd::string& result) const;

        [[nodiscard]] festd::span<const KeyBindingLayer> GetLayers() const
        {
            return m_layers;
        }

    private:
        struct ActionEntry final
        {
            festd::string m_name;
            KeyAction m_action;
        };

        KeyBindingLayer& FindOrAddLayer(Env::Name context);
        void Press(KeyChord chord);
        bool IsActive(const KeyBindingLayer& layer) const;
        bool Evaluate(const KeyBinding& binding);
        void Run(const KeyBinding& binding);
        void ReleaseFunction(int32_t& reference);
        void WriteFacts();
        bool ReadOverrideLayer(lua_State* state, int32_t table, festd::string& error);

        ScriptHost* m_scripts = nullptr;
        Scripting::EnvironmentID m_conditions;
        KeyContext m_context;
        festd::vector<KeyBindingLayer> m_layers;
        festd::vector<ActionEntry> m_actions;
        festd::bitset<256> m_heldKeys;
        bool m_areFactsWritten = false;
    };
} // namespace FE::Commands
