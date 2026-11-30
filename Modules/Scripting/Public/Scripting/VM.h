#pragma once
#include <Core/IO/Path.h>
#include <Core/Memory/Memory.h>
#include <festd/string.h>
#include <festd/vector.h>

struct lua_State;

namespace FE::Scripting
{
    enum class EnvironmentKind : uint8_t
    {
        //! Gameplay scripts, which ship; they never see development libraries.
        kGameplay,
        //! Console, editor and tool scripts of development builds.
        kDevelopment,
    };


    //! @brief Tags of the userdata types the engine defines; owners of other userdata start at kFirstCustom.
    enum class UserdataTag : int32_t
    {
        kQuaternion = 1,
        kEntity = 2,
        kFirstCustom = 16,
    };


    //! @brief Globals registered while a VM is created, before its globals become read-only.
    struct Library final
    {
        festd::ascii_view m_name;
        void (*m_register)(lua_State* state, void* userData) = nullptr;
        void* m_userData = nullptr;
        //! Luau source run after m_register in the global environment, e.g. helpers written in Luau; may be empty.
        festd::ascii_view m_prelude;
    };


    //! @brief Directory that require("@alias/name") and run("@alias/name") load modules from.
    struct ModuleAlias final
    {
        //! Without the "@", e.g. "project".
        festd::ascii_view m_alias;
        IO::Path m_directory;
    };


    struct VMDesc final
    {
        EnvironmentKind m_kind = EnvironmentKind::kGameplay;
        festd::span<const Library> m_libraries;
        festd::span<const ModuleAlias> m_aliases;
        //! Longest time a script may run without yielding; zero disables the limit.
        uint32_t m_timeoutMilliseconds = 10000;
    };


    enum class RunStatus : uint8_t
    {
        kFinished,
        kYielded,
        kFailed,
    };


    struct ScriptID final
    {
        uint32_t m_value = 0;

        [[nodiscard]] bool IsValid() const
        {
            return m_value != 0;
        }

        friend bool operator==(ScriptID, ScriptID) = default;
    };


    //! @brief Globals shared by the scripts started in it, e.g. the lines typed into a console.
    struct EnvironmentID final
    {
        uint32_t m_value = 0;

        [[nodiscard]] bool IsValid() const
        {
            return m_value != 0;
        }

        friend bool operator==(EnvironmentID, EnvironmentID) = default;
    };


    //! @brief Notified around every resume of a script, e.g. to record its commands as one undo step per resume.
    struct ScriptListener
    {
        virtual ~ScriptListener() = default;

        virtual void OnBeforeResume(ScriptID) {}

        //! @brief A finished script's return values are on the stack of its thread until the script is released.
        virtual void OnAfterResume(ScriptID, RunStatus, festd::string_view) {}
    };


    //! @brief One Luau state with engine allocation, sandboxed globals, require, a bytecode cache and coroutine scripts.
    //!
    //! Every script runs as a coroutine on its own thread. Its globals are a table of its own over the read-only globals of
    //! the VM, or the globals of the environment it was started in. A VM is used on one thread at a time.
    struct VM final
    {
        static festd::unique_ptr<VM> Create(const VMDesc& desc);

        ~VM();

        VM(const VM&) = delete;
        VM& operator=(const VM&) = delete;

        [[nodiscard]] lua_State* GetState() const
        {
            return m_state;
        }

        [[nodiscard]] EnvironmentKind GetKind() const
        {
            return m_kind;
        }

        //! @brief Create globals that later scripts can share; they read through to the VM's globals.
        EnvironmentID CreateEnvironment();
        void ReleaseEnvironment(EnvironmentID environment);
        //! @brief The thread whose globals are the environment's, e.g. to list the variables it defines.
        [[nodiscard]] lua_State* GetEnvironmentThread(EnvironmentID environment) const;

        //! @brief Compile source into a script that has not run yet; push its arguments onto GetThread before Resume.
        ScriptID Start(festd::string_view name, festd::string_view source, festd::string& error, EnvironmentID environment = {});

        //! @brief Create a script that calls a function referenced with lua_ref; it keeps the function's globals.
        ScriptID StartFunction(festd::string_view name, int32_t functionReference, festd::string& error);

        //! @brief Run a script until it yields, finishes or fails; finished and failed scripts stay until Release.
        RunStatus Resume(ScriptID script, int32_t argumentCount, festd::string& error);

        void Release(ScriptID script);
        void ReleaseAll();

        [[nodiscard]] lua_State* GetThread(ScriptID script) const;
        [[nodiscard]] festd::string_view GetName(ScriptID script) const;
        [[nodiscard]] bool IsAlive(ScriptID script) const;

        [[nodiscard]] uint32_t GetScriptCount() const
        {
            return m_scripts.size();
        }

        //! @brief Script that a thread belongs to; invalid for the main thread and coroutines a script created.
        [[nodiscard]] ScriptID FindScript(lua_State* thread) const;

        //! @brief Forbid or allow wait() in a script, e.g. while it records an explicit transaction.
        void SetYieldAllowed(ScriptID script, bool isAllowed);

        //! @brief Count down frame waits and resume the scripts whose wait ended; they are released when they stop.
        void Tick();

        void SetListener(ScriptListener* listener)
        {
            m_listener = listener;
        }

        //! @brief Compile a file and push it as a function onto a thread; it shares the thread's globals.
        //!
        //! The path is "@alias/name" (".luau" may be omitted) or a file path.
        bool LoadFile(lua_State* thread, festd::string_view path, festd::string& error);

        //! @brief Compile source and push it as a function onto a thread.
        bool LoadSource(lua_State* thread, festd::string_view name, festd::string_view source, festd::string& error);

        //! @brief The VM that owns a state or one of its threads.
        static VM& Get(lua_State* state);

    private:
        struct Script final
        {
            ScriptID m_id;
            lua_State* m_thread = nullptr;
            int32_t m_reference = 0;
            festd::string m_name;
            uint32_t m_waitFrames = 0;
            bool m_isStarted = false;
            bool m_isSuspended = false;
            bool m_isYieldAllowed = true;
        };

        struct Environment final
        {
            EnvironmentID m_id;
            lua_State* m_thread = nullptr;
            int32_t m_reference = 0;
        };

        struct CachedChunk final
        {
            uint64_t m_hash = 0;
            festd::vector<char> m_bytecode;
        };

        VM() = default;

        bool Initialize(const VMDesc& desc);
        ScriptID AddScript(festd::string_view name, lua_State* thread, int32_t reference);
        bool Compile(festd::string_view source, const festd::vector<char>*& bytecode, festd::string& error);
        bool ResolveModulePath(festd::string_view path, IO::Path& result, festd::string& error) const;
        Script* FindScriptByID(ScriptID script);
        const Script* FindScriptByID(ScriptID script) const;

        static void Interrupt(lua_State* state, int32_t gc);
        static int32_t Wait(lua_State* state);
        static int32_t Require(lua_State* state);
        static int32_t Print(lua_State* state);

        lua_State* m_state = nullptr;
        EnvironmentKind m_kind = EnvironmentKind::kGameplay;
        ScriptListener* m_listener = nullptr;
        festd::vector<Script> m_scripts;
        festd::vector<Environment> m_environments;
        festd::vector<CachedChunk> m_chunks;
        festd::vector<ModuleAlias> m_aliases;
        uint32_t m_nextScript = 1;
        uint32_t m_nextEnvironment = 1;
        uint64_t m_timeoutTicks = 0;
        //! Tick count after which the running script fails; zero while no script runs or without a limit.
        uint64_t m_deadline = 0;
    };
} // namespace FE::Scripting
