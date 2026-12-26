#include <Core/Env/Process.h>
#include <Core/IO/Pipe.h>
#include <Core/Threading/Thread.h>
#include <atomic>
#include <festd/vector.h>
#include <gtest/gtest.h>

namespace FE::IO::Tests
{
    namespace
    {
        festd::string MakeTestAddress()
        {
            static std::atomic<uint32_t> counter = 0;
            return MakePipeAddress(Fmt::Format("ferrum-pipe-test-{}-{}", Env::GetCurrentProcessID(), counter.fetch_add(1)));
        }


        festd::string ReadAll(Pipe& pipe)
        {
            festd::string result;
            char buffer[64];
            while (true)
            {
                size_t bytesRead = 0;
                EXPECT_EQ(pipe.Read(buffer, sizeof(buffer), bytesRead), ResultCode::kSuccess);
                if (bytesRead == 0)
                    return result;

                result.append(buffer, static_cast<uint32_t>(bytesRead));
            }
        }


        void ConnectPair(const OpenMode serverMode, const OpenMode clientMode, PipeServer& server, Pipe& serverEnd,
                         Pipe& clientEnd)
        {
            const festd::string address = MakeTestAddress();
            ASSERT_EQ(PipeServer::Create(address, serverMode, server), ResultCode::kSuccess);
            ASSERT_EQ(Pipe::Connect(address, clientMode, clientEnd), ResultCode::kSuccess);
            ASSERT_EQ(server.Accept(serverEnd, 5000), ResultCode::kSuccess);
        }
    } // namespace


    TEST(Pipe, TransfersBothWaysAndEndsWhenClosed)
    {
        PipeServer server;
        Pipe serverEnd;
        Pipe clientEnd;
        ConnectPair(OpenMode::kReadWrite, OpenMode::kReadWrite, server, serverEnd, clientEnd);

        constexpr festd::string_view kRequest = "request\n";
        constexpr festd::string_view kResponse = "response\n";
        ASSERT_EQ(clientEnd.Write(kRequest.data(), kRequest.size()), ResultCode::kSuccess);

        char buffer[32];
        size_t bytesRead = 0;
        ASSERT_EQ(serverEnd.Read(buffer, sizeof(buffer), bytesRead), ResultCode::kSuccess);
        EXPECT_EQ(festd::string_view(buffer, static_cast<uint32_t>(bytesRead)), kRequest);

        // Data written before the writer closes still arrives.
        ASSERT_EQ(serverEnd.Write(kResponse.data(), kResponse.size()), ResultCode::kSuccess);
        serverEnd.Close();
        EXPECT_EQ(ReadAll(clientEnd), kResponse);
        EXPECT_EQ(clientEnd.Write(kRequest.data(), kRequest.size()), ResultCode::kBrokenPipe);
    }


    TEST(Pipe, OneWayServerFeedsReadOnlyClients)
    {
        const festd::string address = MakeTestAddress();
        PipeServer server;
        ASSERT_EQ(PipeServer::Create(address, OpenMode::kWriteOnly, server), ResultCode::kSuccess);

        Pipe first;
        Pipe firstServerEnd;
        ASSERT_EQ(Pipe::Connect(address, OpenMode::kReadOnly, first), ResultCode::kSuccess);
        ASSERT_EQ(server.Accept(firstServerEnd, 5000), ResultCode::kSuccess);

        Pipe second;
        Pipe secondServerEnd;
        ASSERT_EQ(Pipe::Connect(address, OpenMode::kReadOnly, second), ResultCode::kSuccess);
        ASSERT_EQ(server.Accept(secondServerEnd, 5000), ResultCode::kSuccess);

        constexpr festd::string_view kStatus = "status";
        ASSERT_EQ(firstServerEnd.Write(kStatus.data(), kStatus.size()), ResultCode::kSuccess);
        ASSERT_EQ(secondServerEnd.Write(kStatus.data(), kStatus.size()), ResultCode::kSuccess);
        firstServerEnd.Close();
        secondServerEnd.Close();

        EXPECT_EQ(ReadAll(first), kStatus);
        EXPECT_EQ(ReadAll(second), kStatus);
    }


    TEST(Pipe, TransfersLargeBuffers)
    {
        PipeServer server;
        Pipe serverEnd;
        Pipe clientEnd;
        ConnectPair(OpenMode::kReadWrite, OpenMode::kReadWrite, server, serverEnd, clientEnd);

        // Larger than the pipe buffer, so the writer blocks until the reader catches up.
        festd::vector<uint8_t> data;
        data.resize(1024 * 1024);
        for (uint32_t index = 0; index < data.size(); ++index)
            data[index] = static_cast<uint8_t>(index * 31);

        Threading::Thread writer{ "Pipe writer", [&] {
                                     EXPECT_EQ(clientEnd.Write(data.data(), data.size()), ResultCode::kSuccess);
                                     clientEnd.Close();
                                 } };

        festd::vector<uint8_t> received;
        received.resize(data.size() + 1);
        size_t receivedSize = 0;
        while (true)
        {
            size_t bytesRead = 0;
            const size_t remaining = received.size() - receivedSize;
            ASSERT_EQ(serverEnd.Read(received.data() + receivedSize, remaining, bytesRead), ResultCode::kSuccess);
            if (bytesRead == 0)
                break;

            receivedSize += bytesRead;
        }

        writer.Join();
        ASSERT_EQ(receivedSize, data.size());
        EXPECT_EQ(memcmp(received.data(), data.data(), data.size()), 0);
    }


    TEST(Pipe, ShutdownWakesBlockedRead)
    {
        PipeServer server;
        Pipe serverEnd;
        Pipe clientEnd;
        ConnectPair(OpenMode::kReadWrite, OpenMode::kReadWrite, server, serverEnd, clientEnd);

        std::atomic<ResultCode> readResult = ResultCode::kUnknownError;
        Threading::Thread reader{ "Pipe reader", [&] {
                                     char buffer[16];
                                     size_t bytesRead = 0;
                                     readResult.store(clientEnd.Read(buffer, sizeof(buffer), bytesRead));
                                 } };

        Threading::Sleep(50);
        clientEnd.Shutdown();
        reader.Join();
        EXPECT_EQ(readResult.load(), ResultCode::kCanceled);

        char byte = 0;
        size_t bytesRead = 0;
        EXPECT_EQ(clientEnd.Read(&byte, 1, bytesRead), ResultCode::kCanceled);
        EXPECT_EQ(clientEnd.Write(&byte, 1), ResultCode::kCanceled);
    }


    TEST(Pipe, ReadAndWriteTimeOut)
    {
        PipeServer server;
        Pipe serverEnd;
        Pipe clientEnd;
        ConnectPair(OpenMode::kReadWrite, OpenMode::kReadWrite, server, serverEnd, clientEnd);

        char byte = 0;
        size_t bytesRead = 0;
        EXPECT_EQ(clientEnd.Read(&byte, 1, bytesRead, 20), ResultCode::kTimedOut);
        EXPECT_EQ(bytesRead, 0u);

        // More than the pipe buffers hold, while nobody reads.
        festd::vector<uint8_t> data;
        data.resize(1024 * 1024);
        EXPECT_EQ(serverEnd.Write(data.data(), data.size(), 50), ResultCode::kTimedOut);

        // A read that times out loses no data.
        constexpr festd::string_view kMessage = "after timeout";
        ASSERT_EQ(clientEnd.Write(kMessage.data(), kMessage.size(), 5000), ResultCode::kSuccess);
        char buffer[32];
        ASSERT_EQ(serverEnd.Read(buffer, sizeof(buffer), bytesRead, 5000), ResultCode::kSuccess);
        EXPECT_EQ(festd::string_view(buffer, static_cast<uint32_t>(bytesRead)), kMessage);
    }


    TEST(Pipe, ConnectReportsMissingServer)
    {
        Pipe pipe;
        EXPECT_EQ(Pipe::Connect(MakeTestAddress(), OpenMode::kReadWrite, pipe), ResultCode::kNoFileOrDirectory);
        EXPECT_FALSE(pipe.IsOpen());
    }


    TEST(PipeServer, RejectsSecondServerAtAddress)
    {
        const festd::string address = MakeTestAddress();
        PipeServer first;
        ASSERT_EQ(PipeServer::Create(address, OpenMode::kReadWrite, first), ResultCode::kSuccess);

        PipeServer second;
        EXPECT_EQ(PipeServer::Create(address, OpenMode::kReadWrite, second), ResultCode::kFileExists);
        EXPECT_FALSE(second.IsOpen());
    }


    TEST(PipeServer, AcceptTimesOutAndShutdownWakesIt)
    {
        const festd::string address = MakeTestAddress();
        PipeServer server;
        ASSERT_EQ(PipeServer::Create(address, OpenMode::kReadWrite, server), ResultCode::kSuccess);

        Pipe client;
        EXPECT_EQ(server.Accept(client, 20), ResultCode::kTimedOut);
        EXPECT_FALSE(client.IsOpen());

        std::atomic<ResultCode> acceptResult = ResultCode::kUnknownError;
        Threading::Thread acceptor{ "Pipe acceptor", [&] {
                                       Pipe accepted;
                                       acceptResult.store(server.Accept(accepted));
                                   } };

        Threading::Sleep(50);
        server.Shutdown();
        acceptor.Join();
        EXPECT_EQ(acceptResult.load(), ResultCode::kCanceled);
    }


    TEST(PipeServer, ClientsConnectBetweenAccepts)
    {
        const festd::string address = MakeTestAddress();
        PipeServer server;
        ASSERT_EQ(PipeServer::Create(address, OpenMode::kReadWrite, server), ResultCode::kSuccess);

        for (uint32_t index = 0; index < 3; ++index)
        {
            Pipe client;
            ASSERT_EQ(Pipe::Connect(address, OpenMode::kReadWrite, client, 5000), ResultCode::kSuccess);

            const uint8_t value = static_cast<uint8_t>(index);
            ASSERT_EQ(client.Write(&value, 1), ResultCode::kSuccess);
            client.Close();

            Pipe accepted;
            ASSERT_EQ(server.Accept(accepted, 5000), ResultCode::kSuccess);

            uint8_t received = 0xFF;
            size_t bytesRead = 0;
            ASSERT_EQ(accepted.Read(&received, 1, bytesRead), ResultCode::kSuccess);
            ASSERT_EQ(bytesRead, 1u);
            EXPECT_EQ(received, value);
        }
    }
} // namespace FE::IO::Tests
