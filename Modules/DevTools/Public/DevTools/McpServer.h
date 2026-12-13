#pragma once
#include <Core/Threading/SpinLock.h>
#include <DevTools/Console.h>
#include <DevTools/ScriptHost.h>
#include <atomic>

namespace FE::Commands
{
    enum class AsyncStatus : uint8_t
    {
        kPending,
        kReady,
        kFailed,
    };


    //! @brief Application features that the MCP server exposes beyond commands and scripts, e.g. the editor's viewport.
    struct McpHost
    {
        virtual ~McpHost() = default;

        //! @brief Begin capturing the application's view as a PNG no larger than maxSize pixels on either side.
        virtual bool BeginScreenshot(uint32_t maxSize, festd::string& error);

        //! @brief Poll the capture begun last; png receives the image once it is ready.
        virtual AsyncStatus PollScreenshot(festd::vector<std::byte>& png, festd::string& error);
    };


    struct McpServerDesc final
    {
        festd::string_view m_name = "ferrum";
        festd::string_view m_version = "1";
        //! Directory of the instance files that `ferrum mcp` looks for; empty serves no pipe, e.g. in tests.
        IO::Path m_instanceDirectory;
        //! Project file of the application, which `ferrum mcp` matches; editors of several projects can share the directory.
        IO::Path m_projectFile;
        ConsoleSink* m_log = nullptr;
        McpHost* m_host = nullptr;
    };


    //! @brief What the instance file of a running server says.
    struct McpInstanceInfo final
    {
        festd::string m_pipeName;
        festd::string m_token;
        uint32_t m_processID = 0;
        //! Normalized absolute path of the project file.
        festd::string m_projectFile;
    };


    //! @brief Model Context Protocol server over the development tools: commands, scripts, the world, the log and history.
    //!
    //! Messages are JSON-RPC 2.0, one per line. A pipe thread receives them and sends the replies; the server handles them on
    //! the main thread at the world safe point, through the script host, so agent edits are undoable like any other. Tools
    //! that take frames, such as scripts that wait and screenshots, reply when they complete.
    struct McpServer final : public GameFramework::ApplicationExtension
    {
        McpServer(ScriptHost& scripts, const McpServerDesc& desc);
        ~McpServer() override;

        McpServer(const McpServer&) = delete;
        McpServer& operator=(const McpServer&) = delete;

        //! @brief Listen on a named pipe and write an instance file that names it; false with a message when either fails.
        bool Start(festd::string& error);
        void Stop();

        //! @brief Queue a received message; any thread.
        void Receive(festd::string_view message);

        //! @brief Handle the queued messages and finish asynchronous calls; main thread outside world updates.
        void Process();

        //! @brief Take the next message to send; any thread.
        bool TakeOutgoing(festd::string& message);

        void BeforeWorldUpdate(Framework::EntityWorld& world) override;

        [[nodiscard]] festd::string_view GetPipeName() const
        {
            return m_pipeName;
        }

        //! @brief Read the instance file that a running server wrote.
        static bool ReadInstanceFile(const IO::Path& path, McpInstanceInfo& result);

    private:
        struct Transport;

        struct PendingCall final
        {
            uint64_t m_call = 0;
            //! JSON-RPC id of the request, as JSON text.
            festd::string m_requestID;
            uint32_t m_connection = 0;
        };

        struct Message final
        {
            uint32_t m_connection = 0;
            festd::string m_text;
        };

        void Handle(festd::string_view message);
        //! @brief Run a tool; arguments points to the parsed JSON arguments, or is null.
        void CallTool(festd::string_view requestID, festd::string_view tool, const void* arguments);
        void Send(festd::string&& message);
        void CompleteScript(uint64_t call, lua_State* thread, ScriptState state, festd::string_view error,
                            festd::string_view output, bool isWorldQuery);
        void FinishScreenshot();
        void RemoveInstanceFile();

        ScriptHost* m_scripts = nullptr;
        McpServerDesc m_desc;
        festd::string m_pipeName;
        festd::string m_token;
        IO::Path m_instanceFile;
        festd::unique_ptr<Transport> m_transport;

        Threading::SpinLock m_lock;
        festd::vector<Message> m_incoming;
        festd::vector<festd::string> m_outgoing;

        //! Calls that wait for a script to stop.
        festd::vector<PendingCall> m_calls;
        //! JSON-RPC id of the screenshot call waiting for the host, as JSON text; empty when none waits.
        festd::string m_screenshotCall;
        uint32_t m_screenshotConnection = 0;
        uint64_t m_nextCall = 1;

        //! Incremented for every client that connects; replies to earlier clients are dropped.
        std::atomic<uint32_t> m_connection = 0;
        //! Client of the request being answered.
        uint32_t m_replyConnection = 0;
    };
} // namespace FE::Commands
