#include <Core/Env/Process.h>
#include <Core/IO/Pipe.h>
#include <DevTools/McpServer.h>
#include <GameFramework/Components/TransformComponents.h>
#include <gtest/gtest.h>

using namespace FE;
using namespace FE::Commands;

namespace
{
    struct McpFixture : testing::Test
    {
        Framework::EntityWorld m_world;
        Framework::EntityRegistry& m_registry = m_world.CreateRegistry(Uuid::Random());
        CommandHost m_host;
        ScriptHost m_scripts{ m_host };
        ConsoleSink m_log;
        McpServer m_server{ m_scripts, McpServerDesc{ .m_log = &m_log } };

        void SetUp() override
        {
            m_host.Attach(m_world);
        }

        void TearDown() override
        {
            m_scripts.StopAll();
            m_host.Detach();
        }

        //! Send a message, handle it and return the reply, or an empty string when there is none yet.
        festd::string Call(const festd::string_view message)
        {
            m_server.Receive(message);
            m_server.Process();
            return TakeReply();
        }

        festd::string TakeReply()
        {
            festd::string reply;
            m_server.TakeOutgoing(reply);
            return reply;
        }

        festd::string CallTool(const festd::string_view tool, const festd::string_view arguments)
        {
            return Call(Fmt::Format(R"({{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{{"name":"{}","arguments":{}}}}})",
                                    tool,
                                    arguments));
        }

        [[nodiscard]] TransactionInfo GetLastStep() const
        {
            TransactionInfo last;
            m_host.GetHistory().VisitTransactions([&last](const TransactionInfo& info) {
                last = info;
                return true;
            });

            return last;
        }
    };


    bool Contains(const festd::string_view text, const festd::string_view part)
    {
        return text.find(part) != text.end();
    }


    struct McpPipeFixture : McpFixture
    {
        IO::Path m_instanceDirectory = IO::GetAbsolutePath("mcp-transport-test.ferrum-test-dir");
        McpServer m_pipeServer{ m_scripts, McpServerDesc{ .m_instanceDirectory = m_instanceDirectory, .m_log = &m_log } };
        McpInstanceInfo m_instance;

        void SetUp() override
        {
            McpFixture::SetUp();

            festd::string error;
            ASSERT_TRUE(m_pipeServer.Start(error)) << error.c_str();

            const IO::Path instanceFile = m_instanceDirectory / Fmt::FixedFormat("{}.json", Env::GetCurrentProcessID());
            ASSERT_TRUE(McpServer::ReadInstanceFile(instanceFile, m_instance));
            EXPECT_EQ(festd::string_view{ m_instance.m_pipeName }, m_pipeServer.GetPipeName());
        }

        void TearDown() override
        {
            m_pipeServer.Stop();
            IO::Directory::Delete(m_instanceDirectory);
            McpFixture::TearDown();
        }

        void Connect(IO::Pipe& client, const festd::string_view token)
        {
            ASSERT_EQ(IO::Pipe::Connect(m_instance.m_pipeName, IO::OpenMode::kReadWrite, client, 5000), IO::ResultCode::kSuccess);
            Send(client, token);
        }

        static void Send(IO::Pipe& client, const festd::string_view line)
        {
            const festd::string message = Fmt::Format("{}\n", line);
            ASSERT_EQ(client.Write(message.data(), message.size(), 5000), IO::ResultCode::kSuccess);
        }

        //! Handle messages on this thread until the client receives a line; empty when the server closed the connection.
        festd::string ReceiveLine(IO::Pipe& client)
        {
            festd::string received;
            for (uint32_t attempt = 0; attempt < 250; ++attempt)
            {
                m_pipeServer.Process();

                char byte = 0;
                size_t bytesRead = 0;
                const IO::ResultCode result = client.Read(&byte, 1, bytesRead, 20);
                if (result == IO::ResultCode::kTimedOut)
                    continue;

                if (result != IO::ResultCode::kSuccess || bytesRead == 0)
                    return {};

                if (byte == '\n')
                    return received;

                received.push_back(byte);
                attempt = 0;
            }

            ADD_FAILURE() << "The server did not reply in time";
            return {};
        }
    };
} // namespace


TEST_F(McpFixture, InitializesAndListsTools)
{
    const festd::string reply =
        Call(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26","capabilities":{}}})");
    EXPECT_TRUE(Contains(reply, R"("id":1)")) << reply.c_str();
    EXPECT_TRUE(Contains(reply, R"("protocolVersion":"2025-03-26")")) << reply.c_str();
    EXPECT_TRUE(Contains(reply, R"("serverInfo":{"name":"ferrum")")) << reply.c_str();

    EXPECT_TRUE(Call(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").empty()) << "Notifications get no reply";

    const festd::string tools = Call(R"({"jsonrpc":"2.0","id":"list","method":"tools/list"})");
    EXPECT_TRUE(Contains(tools, R"("id":"list")")) << tools.c_str();
    for (const char* name : { "execute_command", "run_script", "query_world", "screenshot", "get_history" })
        EXPECT_TRUE(Contains(tools, Fmt::Format(R"("name":"{}")", name))) << name;
}


TEST_F(McpFixture, ReportsProtocolErrors)
{
    EXPECT_TRUE(Contains(Call("{not json"), R"("code":-32700)"));
    EXPECT_TRUE(Contains(Call(R"({"jsonrpc":"2.0","id":2,"method":"resources/list"})"), R"("code":-32601)"));

    const festd::string unknown = CallTool("execute_command", R"({"name":"entity.explode"})");
    EXPECT_TRUE(Contains(unknown, R"("isError":true)")) << unknown.c_str();
    EXPECT_TRUE(Contains(unknown, "Unknown command 'entity.explode'")) << unknown.c_str();
}


TEST_F(McpFixture, ExecutesCommandsAsUndoableAgentSteps)
{
    const festd::string reply =
        CallTool("execute_command",
                 Fmt::Format(R"({{"name":"entity.create","arguments":{{"name":"Lamp","registry":"{}"}}}})", m_registry.GetKey()));
    EXPECT_TRUE(Contains(reply, R"("isError":false)")) << reply.c_str();
    EXPECT_TRUE(Contains(reply, R"(\"results\":[\")")) << "The command's output is the UUID: " << reply.c_str();

    const TransactionInfo step = GetLastStep();
    EXPECT_EQ(step.m_label, Env::Name("MCP: entity.create"));
    EXPECT_EQ(step.m_source, Source::kAgent);

    const festd::string world = CallTool("query_world", R"({"filter":{"name":"Lamp"}})");
    EXPECT_TRUE(Contains(world, R"(\"name\":\"Lamp\")")) << world.c_str();

    const festd::string history = CallTool("get_history", "{}");
    EXPECT_TRUE(Contains(history, R"(\"label\":\"MCP: entity.create\")")) << history.c_str();
    EXPECT_TRUE(Contains(history, R"(\"source\":\"agent\")")) << history.c_str();

    const festd::string undo = CallTool("undo", "{}");
    EXPECT_TRUE(Contains(undo, R"(\"undone\":1)")) << undo.c_str();
    EXPECT_TRUE(Contains(CallTool("query_world", R"({"filter":{"name":"Lamp"}})"), R"("text":"[]")"));
}


TEST_F(McpFixture, ScriptsReplyWhenTheyFinish)
{
    const festd::string immediate =
        CallTool("run_script", R"json({"source":"print('waiting') wait() return 1 + 1, vec(1, 2, 3)"})json");
    EXPECT_TRUE(immediate.empty()) << "A waiting script has not replied yet: " << immediate.c_str();

    m_scripts.Tick();
    const festd::string reply = TakeReply();
    EXPECT_TRUE(Contains(reply, R"("id":7)")) << reply.c_str();
    EXPECT_TRUE(Contains(reply, R"(\"results\":[2,{\"x\":1.0,\"y\":2.0,\"z\":3.0}])")) << reply.c_str();
    EXPECT_TRUE(Contains(reply, R"(\"output\":\"waiting\\n\")")) << reply.c_str();

    const festd::string failed = CallTool("run_script", R"json({"source":"error('broken')"})json");
    EXPECT_TRUE(Contains(failed, R"("isError":true)")) << failed.c_str();
    EXPECT_TRUE(Contains(failed, "broken")) << failed.c_str();
}


TEST_F(McpFixture, DescribesCommandArguments)
{
    const festd::string reply = CallTool("list_commands", R"({"filter":"entity.rename"})");
    EXPECT_TRUE(Contains(reply, R"(\"name\":\"entity.rename\")")) << reply.c_str();
    EXPECT_TRUE(Contains(reply, R"(\"name\":{\"type\":\"string\"})")) << reply.c_str();
    EXPECT_FALSE(Contains(reply, R"(\"name\":\"entity.create\")")) << "The filter selects commands";
}


TEST_F(McpFixture, ReadsTheLog)
{
    Logger::LogWarning("MCP log check");
    const festd::string reply = CallTool("get_log", R"({"minSeverity":"warning"})");
    EXPECT_TRUE(Contains(reply, "MCP log check")) << reply.c_str();
    EXPECT_TRUE(Contains(reply, R"(\"severity\":\"warning\")")) << reply.c_str();

    const festd::string screenshot = CallTool("screenshot", "{}");
    EXPECT_TRUE(Contains(screenshot, R"("isError":true)")) << "Without a host there is nothing to capture";
}


TEST_F(McpPipeFixture, ServesAuthenticatedClientsOverThePipe)
{
    constexpr festd::string_view kInitialize =
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26","capabilities":{}}})";

    {
        IO::Pipe client;
        Connect(client, m_instance.m_token);
        Send(client, kInitialize);
        const festd::string reply = ReceiveLine(client);
        EXPECT_TRUE(Contains(reply, R"("id":1)")) << reply.c_str();
        EXPECT_TRUE(Contains(reply, R"("serverInfo":{"name":"ferrum")")) << reply.c_str();
    }

    // A client without the token is disconnected without a reply.
    {
        IO::Pipe client;
        Connect(client, "not the token");
        Send(client, kInitialize);
        EXPECT_TRUE(ReceiveLine(client).empty());
    }

    // The server stops without waiting for a connected client.
    IO::Pipe client;
    Connect(client, m_instance.m_token);
    Send(client, R"({"jsonrpc":"2.0","id":"list","method":"tools/list"})");
    const festd::string tools = ReceiveLine(client);
    EXPECT_TRUE(Contains(tools, R"("id":"list")")) << tools.c_str();

    m_pipeServer.Stop();
    char byte = 0;
    size_t bytesRead = 0;
    EXPECT_EQ(client.Read(&byte, 1, bytesRead, 5000), IO::ResultCode::kSuccess);
    EXPECT_EQ(bytesRead, 0u);
}
