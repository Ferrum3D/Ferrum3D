#include <Core/IO/FileStream.h>
#include <Core/Logging/Logger.h>
#include <Core/Strings/Encoding.h>
#include <Core/Time/BaseTime.h>
#include <Scripting/MathLibrary.h>
#include <Scripting/VM.h>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>

namespace FE::Scripting
{
    namespace
    {
        //! Registry table of loaded modules, keyed by resolved path.
        constexpr const char* kModulesKey = "FE.Modules";
        constexpr uint32_t kMaxCachedChunks = 256;
        constexpr uint32_t kErrorBufferSize = 1024;


        void* Allocate(void*, void* pointer, size_t, const size_t newSize)
        {
            if (newSize == 0)
            {
                Memory::DefaultFree(pointer);
                return nullptr;
            }

            return Memory::DefaultReallocate(pointer, newSize);
        }


        bool ReadFile(const IO::Path& path, festd::vector<char>& bytes)
        {
            auto file = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
            if (!file || (*file)->Length() > Constants::kMaxU32)
                return false;

            bytes.resize(static_cast<uint32_t>((*file)->Length()));
            return (*file)->ReadToBuffer(bytes.data(), bytes.size()) == bytes.size();
        }


        void CopyError(const festd::string_view message, char (&buffer)[kErrorBufferSize])
        {
            const uint32_t size = Math::Min(message.size(), kErrorBufferSize - 1);
            memcpy(buffer, message.data(), size);
            buffer[size] = 0;
        }


        void AssignError(lua_State* thread, festd::string& error)
        {
            size_t length = 0;
            const char* message = lua_tolstring(thread, -1, &length);
            if (message == nullptr || !UTF8::IsValid(message, static_cast<uint32_t>(length)))
            {
                error = "error object is not a string";
                return;
            }

            error.assign(message, static_cast<uint32_t>(length));
        }


        void AppendTrace(lua_State* thread, festd::string& error)
        {
            const char* trace = lua_debugtrace(thread);
            if (trace == nullptr || *trace == 0)
                return;

            const uint32_t length = ASCII::Length(trace);
            if (!UTF8::IsValid(trace, length))
                return;

            error += "\n";
            error.append(trace, length);
            while (!error.empty() && error.byte_at(error.size() - 1) == '\n')
                error.resize(error.size() - 1, ' ');
        }


        //! @brief Load a module into a thread of its own and leave its value on the stack; returns false with a message.
        bool LoadModule(VM& vm, lua_State* state, const festd::string_view name, char (&message)[kErrorBufferSize])
        {
            lua_getfield(state, LUA_REGISTRYINDEX, kModulesKey);
            lua_pushlstring(state, name.data(), name.size());
            lua_rawget(state, -2);
            if (!lua_isnil(state, -1))
            {
                lua_remove(state, -2);
                return true;
            }

            lua_pop(state, 1);

            // Modules see only the VM's globals, not those of the script that requires them.
            lua_State* main = vm.GetState();
            lua_State* thread = lua_newthread(main);
            const int32_t reference = lua_ref(main, -1);
            lua_pop(main, 1);
            luaL_sandboxthread(thread);

            festd::string error;
            bool isLoaded = vm.LoadFile(thread, name, error);
            if (isLoaded)
            {
                const int32_t status = lua_resume(thread, state, 0);
                if (status == LUA_YIELD)
                {
                    error = Fmt::Format("module '{}' cannot wait while it loads", name);
                    isLoaded = false;
                }
                else if (status != LUA_OK)
                {
                    AssignError(thread, error);
                    isLoaded = false;
                }
            }

            if (!isLoaded)
            {
                lua_unref(main, reference);
                lua_pop(state, 1);
                CopyError(error, message);
                return false;
            }

            if (lua_gettop(thread) == 0)
                lua_pushboolean(thread, true);

            lua_xmove(thread, state, 1);
            lua_unref(main, reference);

            lua_pushlstring(state, name.data(), name.size());
            lua_pushvalue(state, -2);
            lua_rawset(state, -4);
            lua_remove(state, -2);
            return true;
        }
    } // namespace


    festd::unique_ptr<VM> VM::Create(const VMDesc& desc)
    {
        festd::unique_ptr<VM> vm{ new (Memory::DefaultAllocate(sizeof(VM), alignof(VM))) VM() };
        if (!vm->Initialize(desc))
            return nullptr;

        return vm;
    }


    VM::~VM()
    {
        ReleaseAll();
        for (const Environment& environment : m_environments)
            lua_unref(m_state, environment.m_reference);

        m_environments.clear();
        if (m_state)
            lua_close(m_state);
    }


    bool VM::Initialize(const VMDesc& desc)
    {
        m_kind = desc.m_kind;
        m_aliases.assign(desc.m_aliases.begin(), desc.m_aliases.end());
        m_timeoutTicks = static_cast<uint64_t>(desc.m_timeoutMilliseconds * Platform::GetTicksPerSecond() / 1000.0);

        m_state = lua_newstate(Allocate, nullptr);
        if (m_state == nullptr)
            return false;

        lua_Callbacks* callbacks = lua_callbacks(m_state);
        callbacks->userdata = this;
        callbacks->interrupt = &VM::Interrupt;

        luaL_openlibs(m_state);
        lua_pushcfunction(m_state, &VM::Print, "print");
        lua_setglobal(m_state, "print");
        lua_pushcfunction(m_state, &VM::Wait, "wait");
        lua_setglobal(m_state, "wait");
        lua_pushcfunction(m_state, &VM::Require, "require");
        lua_setglobal(m_state, "require");
        RegisterMathLibrary(m_state);

        lua_newtable(m_state);
        lua_setfield(m_state, LUA_REGISTRYINDEX, kModulesKey);

        for (const Library& library : desc.m_libraries)
        {
            if (library.m_register)
                library.m_register(m_state, library.m_userData);

            if (library.m_prelude.empty())
                continue;

            festd::string error;
            const festd::string name = Fmt::Format("={}", library.m_name);
            if (!LoadSource(m_state, name, festd::string_view{ library.m_prelude }, error))
            {
                Logger::LogError("Script library '{}': {}", library.m_name, error);
                return false;
            }

            if (lua_pcall(m_state, 0, 0, 0) != LUA_OK)
            {
                AssignError(m_state, error);
                lua_pop(m_state, 1);
                Logger::LogError("Script library '{}': {}", library.m_name, error);
                return false;
            }
        }

        luaL_sandbox(m_state);
        return true;
    }


    EnvironmentID VM::CreateEnvironment()
    {
        lua_State* thread = lua_newthread(m_state);
        Environment environment;
        environment.m_id = EnvironmentID{ m_nextEnvironment++ };
        environment.m_thread = thread;
        environment.m_reference = lua_ref(m_state, -1);
        lua_pop(m_state, 1);
        luaL_sandboxthread(thread);
        m_environments.push_back(environment);
        return environment.m_id;
    }


    void VM::ReleaseEnvironment(const EnvironmentID environment)
    {
        for (uint32_t index = 0; index < m_environments.size(); ++index)
        {
            if (m_environments[index].m_id != environment)
                continue;

            lua_unref(m_state, m_environments[index].m_reference);
            m_environments.erase(m_environments.begin() + index);
            return;
        }
    }


    lua_State* VM::GetEnvironmentThread(const EnvironmentID environment) const
    {
        for (const Environment& candidate : m_environments)
        {
            if (candidate.m_id == environment)
                return candidate.m_thread;
        }

        return nullptr;
    }


    ScriptID VM::Start(const festd::string_view name, const festd::string_view source, festd::string& error,
                       const EnvironmentID environment)
    {
        lua_State* parent = m_state;
        if (environment.IsValid())
        {
            parent = GetEnvironmentThread(environment);
            if (parent == nullptr)
            {
                error = "the script environment was released";
                return {};
            }
        }

        // A thread created from an environment shares its globals; others get globals of their own.
        lua_State* thread = lua_newthread(parent);
        const int32_t reference = lua_ref(parent, -1);
        lua_pop(parent, 1);
        if (!environment.IsValid())
            luaL_sandboxthread(thread);

        const festd::string chunkName = Fmt::Format("={}", name);
        if (!LoadSource(thread, chunkName, source, error))
        {
            lua_unref(m_state, reference);
            return {};
        }

        return AddScript(name, thread, reference);
    }


    ScriptID VM::StartFunction(const festd::string_view name, const int32_t functionReference, festd::string& error)
    {
        lua_State* thread = lua_newthread(m_state);
        const int32_t reference = lua_ref(m_state, -1);
        lua_pop(m_state, 1);

        lua_getref(thread, functionReference);
        if (!lua_isfunction(thread, -1))
        {
            lua_unref(m_state, reference);
            error = "the reference does not name a function";
            return {};
        }

        return AddScript(name, thread, reference);
    }


    ScriptID VM::AddScript(const festd::string_view name, lua_State* thread, const int32_t reference)
    {
        Script script;
        script.m_id = ScriptID{ m_nextScript++ };
        script.m_thread = thread;
        script.m_reference = reference;
        script.m_name = name;
        lua_setthreaddata(thread, reinterpret_cast<void*>(static_cast<uintptr_t>(script.m_id.m_value)));
        m_scripts.push_back(std::move(script));
        return m_scripts.back().m_id;
    }


    RunStatus VM::Resume(const ScriptID scriptID, const int32_t argumentCount, festd::string& error)
    {
        Script* script = FindScriptByID(scriptID);
        FE_Assert(script, "The script was released");

        lua_State* thread = script->m_thread;
        script->m_isStarted = true;
        script->m_isSuspended = false;
        script->m_waitFrames = 0;

        if (m_listener)
            m_listener->OnBeforeResume(scriptID);

        m_deadline = m_timeoutTicks ? Platform::GetTicks() + m_timeoutTicks : 0;
        const int32_t status = lua_resume(thread, nullptr, argumentCount);
        m_deadline = 0;

        RunStatus result = RunStatus::kFinished;
        if (status == LUA_YIELD)
        {
            // Native functions that resume this list may have moved the script.
            if (Script* suspended = FindScriptByID(scriptID))
                suspended->m_isSuspended = true;

            result = RunStatus::kYielded;
        }
        else if (status != LUA_OK)
        {
            AssignError(thread, error);
            AppendTrace(thread, error);
            result = RunStatus::kFailed;
        }

        if (m_listener)
            m_listener->OnAfterResume(scriptID, result, error);

        return result;
    }


    void VM::Release(const ScriptID script)
    {
        for (uint32_t index = 0; index < m_scripts.size(); ++index)
        {
            if (m_scripts[index].m_id != script)
                continue;

            lua_setthreaddata(m_scripts[index].m_thread, nullptr);
            lua_unref(m_state, m_scripts[index].m_reference);
            m_scripts.erase(m_scripts.begin() + index);
            return;
        }
    }


    void VM::ReleaseAll()
    {
        for (const Script& script : m_scripts)
        {
            lua_setthreaddata(script.m_thread, nullptr);
            lua_unref(m_state, script.m_reference);
        }

        m_scripts.clear();
    }


    lua_State* VM::GetThread(const ScriptID script) const
    {
        const Script* found = FindScriptByID(script);
        return found ? found->m_thread : nullptr;
    }


    festd::string_view VM::GetName(const ScriptID script) const
    {
        const Script* found = FindScriptByID(script);
        return found ? festd::string_view{ found->m_name } : festd::string_view{};
    }


    bool VM::IsAlive(const ScriptID script) const
    {
        return FindScriptByID(script) != nullptr;
    }


    ScriptID VM::FindScript(lua_State* thread) const
    {
        return ScriptID{ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lua_getthreaddata(thread))) };
    }


    void VM::SetYieldAllowed(const ScriptID script, const bool isAllowed)
    {
        if (Script* found = FindScriptByID(script))
            found->m_isYieldAllowed = isAllowed;
    }


    void VM::Tick()
    {
        // Scripts started or suspended while this tick resumes others wait for the next tick.
        festd::inline_vector<ScriptID, 16> ready;
        for (Script& script : m_scripts)
        {
            if (!script.m_isSuspended)
                continue;

            if (script.m_waitFrames > 1)
            {
                --script.m_waitFrames;
                continue;
            }

            ready.push_back(script.m_id);
        }

        for (const ScriptID script : ready)
        {
            const Script* found = FindScriptByID(script);
            if (found == nullptr || !found->m_isSuspended)
                continue;

            festd::string error;
            const RunStatus status = Resume(script, 0, error);
            if (status == RunStatus::kYielded)
                continue;

            if (status == RunStatus::kFailed && m_listener == nullptr)
                Logger::LogError("Script '{}': {}", GetName(script), error);

            Release(script);
        }
    }


    bool VM::LoadFile(lua_State* thread, const festd::string_view path, festd::string& error)
    {
        IO::Path resolved;
        if (!ResolveModulePath(path, resolved, error))
            return false;

        festd::vector<char> source;
        if (!ReadFile(resolved, source))
        {
            error = Fmt::Format("cannot read '{}'", resolved);
            return false;
        }

        if (!UTF8::IsValid(source.data(), source.size()))
        {
            error = Fmt::Format("'{}' is not valid UTF-8", resolved);
            return false;
        }

        const festd::string chunkName = Fmt::Format("@{}", resolved);
        return LoadSource(thread, chunkName, festd::string_view{ source.data(), source.size() }, error);
    }


    bool VM::LoadSource(lua_State* thread, const festd::string_view name, const festd::string_view source, festd::string& error)
    {
        const festd::vector<char>* bytecode = nullptr;
        if (!Compile(source, bytecode, error))
        {
            // Compiler messages start with the line, e.g. ":1: Expected identifier"; chunk names start with '=' or '@'.
            const bool hasPrefix = name.starts_with("=") || name.starts_with("@");
            error = Fmt::Format("{}{}", hasPrefix ? name.substr(1) : name, error);
            return false;
        }

        const festd::string chunkName{ name };
        if (luau_load(thread, chunkName.c_str(), bytecode->data(), bytecode->size(), 0) != 0)
        {
            AssignError(thread, error);
            lua_pop(thread, 1);
            return false;
        }

        return true;
    }


    VM& VM::Get(lua_State* state)
    {
        return *static_cast<VM*>(lua_callbacks(state)->userdata);
    }


    bool VM::Compile(const festd::string_view source, const festd::vector<char>*& bytecode, festd::string& error)
    {
        const uint64_t hash = DefaultHash(source.data(), source.size());
        for (const CachedChunk& chunk : m_chunks)
        {
            if (chunk.m_hash != hash)
                continue;

            bytecode = &chunk.m_bytecode;
            return true;
        }

        lua_CompileOptions options{};
        options.optimizationLevel = 1;
        options.debugLevel = 1;
        options.vectorCtor = "vec";

        size_t size = 0;
        char* compiled = luau_compile(source.data(), source.size(), &options, &size);
        if (compiled == nullptr)
        {
            error = "the compiler ran out of memory";
            return false;
        }

        // A failed compilation produces a zero byte followed by the message.
        if (size == 0 || compiled[0] == 0)
        {
            const festd::string_view message = size > 1 ? festd::string_view{ compiled + 1, static_cast<uint32_t>(size - 1) }
                                                        : festd::string_view{ "compilation failed" };
            error = message;
            free(compiled);
            return false;
        }

        if (m_chunks.size() >= kMaxCachedChunks)
            m_chunks.erase(m_chunks.begin());

        CachedChunk& chunk = m_chunks.push_back();
        chunk.m_hash = hash;
        chunk.m_bytecode.assign(compiled, compiled + size);
        free(compiled);

        bytecode = &chunk.m_bytecode;
        return true;
    }


    bool VM::ResolveModulePath(const festd::string_view path, IO::Path& result, festd::string& error) const
    {
        if (!path.starts_with("@"))
        {
            result = IO::Path{ path };
            return true;
        }

        const auto separator = path.find_first_of('/');
        const festd::string_view alias = path.substr(path.begin() + 1, separator);
        for (const ModuleAlias& candidate : m_aliases)
        {
            if (festd::string_view{ candidate.m_alias } != alias)
                continue;

            result = candidate.m_directory;
            if (separator != path.end())
                result /= path.substr(separator + 1);

            const festd::string_view extension = IO::PathView{ result }.extension();
            if (extension != ".luau" && extension != ".lua")
                result.append(".luau");

            return true;
        }

        error = Fmt::Format("unknown module alias '@{}'", alias);
        return false;
    }


    VM::Script* VM::FindScriptByID(const ScriptID script)
    {
        for (Script& candidate : m_scripts)
        {
            if (candidate.m_id == script)
                return &candidate;
        }

        return nullptr;
    }


    const VM::Script* VM::FindScriptByID(const ScriptID script) const
    {
        for (const Script& candidate : m_scripts)
        {
            if (candidate.m_id == script)
                return &candidate;
        }

        return nullptr;
    }


    void VM::Interrupt(lua_State* state, const int32_t gc)
    {
        // Errors cannot be raised from garbage collector interrupts.
        if (gc >= 0)
            return;

        VM& vm = Get(state);
        if (vm.m_deadline == 0 || Platform::GetTicks() < vm.m_deadline)
            return;

        // The deadline stays expired until the resume ends, so a protected call that catches the error cannot keep running.
        luaL_error(state, "the script ran too long without waiting");
    }


    int32_t VM::Wait(lua_State* state)
    {
        // Errors unwind native frames without running destructors, so only trivial locals live here.
        VM& vm = Get(state);
        Script* script = vm.FindScriptByID(vm.FindScript(state));
        if (script == nullptr || script->m_thread != state)
            luaL_error(state, "wait() can only be called from the main thread of a script");

        if (!script->m_isYieldAllowed)
            luaL_error(state, "wait() cannot be called inside a transaction");

        if (!lua_isyieldable(state))
            luaL_error(state, "wait() cannot be called here");

        const double frames = luaL_optnumber(state, 1, 1.0);
        script->m_waitFrames = frames >= 1.0 ? static_cast<uint32_t>(Math::Min(frames, 1.0e9)) : 1;
        return lua_yield(state, 0);
    }


    int32_t VM::Require(lua_State* state)
    {
        char message[kErrorBufferSize];
        size_t length = 0;
        const char* name = lua_tolstring(state, 1, &length);
        if (name == nullptr || length == 0 || name[0] != '@')
            luaL_error(state, "require expects a module name such as \"@project/module\"");

        if (!UTF8::IsValid(name, static_cast<uint32_t>(length)))
            luaL_error(state, "the module name is not valid UTF-8");

        if (!LoadModule(Get(state), state, festd::string_view{ name, static_cast<uint32_t>(length) }, message))
            luaL_error(state, "%s", message);

        return 1;
    }


    int32_t VM::Print(lua_State* state)
    {
        const int32_t count = lua_gettop(state);
        luaL_Strbuf buffer;
        luaL_buffinit(state, &buffer);
        for (int32_t index = 1; index <= count; ++index)
        {
            if (index > 1)
                luaL_addlstring(&buffer, "\t", 1);

            luaL_tolstring(state, index, nullptr);
            luaL_addvalue(&buffer);
        }

        luaL_pushresult(&buffer);

        size_t length = 0;
        const char* text = lua_tolstring(state, -1, &length);
        if (UTF8::IsValid(text, static_cast<uint32_t>(length)))
            Logger::LogInfo("{}", festd::string_view{ text, static_cast<uint32_t>(length) });
        else
            Logger::LogInfo("<text that is not valid UTF-8>");

        return 0;
    }
} // namespace FE::Scripting
