#pragma once
#include <DevTools/CommandHost.h>
#include <DevTools/Console.h>
#include <Scripting/VM.h>

namespace FE::Commands
{
    struct ScriptHost;


    //! @brief Custom conversion of one command argument, registered per command type and field.
    struct ArgumentHandler final
    {
        //! @brief Read the argument instead of the default conversion; null uses the default conversion.
        bool (*m_read)(ScriptHost& host, lua_State* state, int32_t index, void* field, festd::string& error) = nullptr;

        //! @brief Prepare the field before the default conversion, from the arguments read before it.
        //!
        //! For example, component.set's value receives the current value of the field its path names, so a table changes only
        //! the fields it names.
        bool (*m_prepare)(ScriptHost& host, const void* command, void* field, festd::string& error) = nullptr;
    };


    struct ScriptHostDesc final
    {
        festd::span<const Scripting::ModuleAlias> m_aliases;
        //! Expose only the commands flagged kRuntime, e.g. in development game clients.
        bool m_runtimeCommandsOnly = false;
        uint32_t m_timeoutMilliseconds = 10000;
    };


    enum class ScriptState : uint8_t
    {
        //! Released long ago, or never started.
        kUnknown,
        kRunning,
        kFinished,
        kFailed,
    };


    //! @brief Development Luau environment over a command host.
    //!
    //! Every command is a function named like the command, e.g. component.set(sel(), "Transform", "local", value). Arguments
    //! follow the order of the command's fields, or one table names them. Each resume of a script records its commands as
    //! one undo step labeled with the script's name. Scripts run on the main thread outside world updates; as an extension,
    //! the host resumes them at the world safe point after the command host drained its requests.
    struct ScriptHost final
        : public GameFramework::ApplicationExtension
        , private Scripting::ScriptListener
    {
        explicit ScriptHost(CommandHost& commands, const ScriptHostDesc& desc = {});
        ~ScriptHost() override;

        ScriptHost(const ScriptHost&) = delete;
        ScriptHost& operator=(const ScriptHost&) = delete;

        //! @brief Queue console input; Tick evaluates it. Expressions print their values, e.g. "sel().name".
        void Submit(festd::string_view input);

        //! @brief Evaluate console input now; it shares globals with earlier input.
        void Evaluate(festd::string_view input);

        //! @brief Start a script now and run it until it first waits; the name labels its undo steps.
        Scripting::ScriptID Run(festd::string_view name, festd::string_view source, festd::string& error,
                                Source origin = Source::kScript);

        //! @brief Start a script that calls a function referenced with lua_ref, e.g. from a key binding file.
        Scripting::ScriptID RunFunction(festd::string_view name, int32_t functionReference, Source origin, festd::string& error);

        //! @brief Start a script file, "@alias/name" or a path, with arguments passed as its "..." values.
        Scripting::ScriptID RunFile(festd::string_view path, festd::string& error);

        [[nodiscard]] ScriptState GetState(Scripting::ScriptID script) const;
        [[nodiscard]] festd::string_view GetError(Scripting::ScriptID script) const;

        //! @brief Evaluate submitted input and resume the scripts whose wait ended.
        void Tick();

        //! @brief Stop every script, e.g. because the world they edit unloads.
        void StopAll();

        void BeforeWorldUpdate(Framework::EntityWorld& world) override;
        void OnWorldUnloading(Framework::EntityWorld& world) override;

        //! @brief Completions of the name that ends a text, e.g. "entity.create" for "entity.cr".
        void Complete(festd::string_view text, festd::vector<festd::string>& candidates);

        //! @brief Signature and description of the command called at the end of a text, e.g. for "entity.create(".
        bool DescribeCall(festd::string_view text, festd::string& result) const;

        void AddArgumentHandler(Rtti::TypeID command, festd::ascii_view field, const ArgumentHandler& handler);

        //! @brief Resolve a component name among the components registered in the edited world.
        const Rtti::Type* FindComponentType(festd::string_view name, festd::string& error) const;
        //! @brief Resolve a service name among the services of the edited world.
        const Rtti::Type* FindServiceType(festd::string_view name, festd::string& error) const;

        [[nodiscard]] Scripting::VM& GetVM()
        {
            return *m_vm;
        }

        [[nodiscard]] CommandHost& GetCommands()
        {
            return *m_commands;
        }

        //! @brief Luau declarations of the development globals and commands, e.g. ferrum.d.luau for luau-lsp.
        static void WriteDeclarations(const CommandRegistry& registry, festd::string& result);

        //! @brief Execute a command for the running script; called by the generated command functions.
        //! @return The number of results pushed, or -1 with a message to raise as the script's error.
        int32_t InvokeCommand(lua_State* state, const CommandInfo& info, festd::span<char> message);

        //! @brief Record the commands of the running script as one step labeled by the string argument, until closed.
        bool OpenScriptTransaction(lua_State* state, festd::span<char> message);
        void CloseScriptTransaction();

    private:
        struct ScriptRecord final
        {
            Scripting::ScriptID m_script;
            Source m_source = Source::kScript;
            Env::Name m_label;
            ScriptState m_state = ScriptState::kRunning;
            festd::string m_error;
            bool m_printsResults = false;
        };

        struct HandlerEntry final
        {
            Rtti::TypeID m_command;
            festd::ascii_view m_field;
            ArgumentHandler m_handler;
        };

        static void RegisterLibrary(lua_State* state, void* userData);

        void OnBeforeResume(Scripting::ScriptID script) override;
        void OnAfterResume(Scripting::ScriptID script, Scripting::RunStatus status, festd::string_view error) override;

        Scripting::ScriptID Start(festd::string_view name, festd::string_view source, Source origin, bool printsResults,
                                  int32_t argumentCount, festd::string& error, festd::span<const festd::string_view> arguments);
        Scripting::ScriptID Launch(Scripting::ScriptID script, festd::string_view name, Source origin, bool printsResults,
                                   festd::span<const festd::string_view> arguments, festd::string& error);
        void PrintResults(Scripting::ScriptID script);
        ScriptRecord* FindRecord(Scripting::ScriptID script);
        const ScriptRecord* FindRecord(Scripting::ScriptID script) const;
        bool ReadArguments(lua_State* state, const CommandInfo& info, void* command, festd::string& error);
        bool ReadArgument(lua_State* state, int32_t index, const CommandInfo& info, void* command, const Rtti::FieldInfo& field,
                          festd::string& error);
        const ArgumentHandler* FindHandler(Rtti::TypeID command, festd::ascii_view field) const;

        CommandHost* m_commands = nullptr;
        festd::unique_ptr<Scripting::VM> m_vm;
        Scripting::EnvironmentID m_console;
        festd::vector<ScriptRecord> m_records;
        festd::vector<HandlerEntry> m_handlers;
        festd::vector<festd::string> m_submitted;
        bool m_runtimeCommandsOnly = false;
        //! Script whose resume is running, for the source of the commands it executes.
        Scripting::ScriptID m_running;
        //! Label of the explicit transaction the running script opened; empty while there is none.
        Env::Name m_transactionLabel;
        ConsoleOrigin m_previousOrigin = ConsoleOrigin::kLog;
    };
} // namespace FE::Commands
