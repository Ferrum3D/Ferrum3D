#include <AssetBuilder/AssetServer.h>
#include <AssetBuilder/StatusPipe.h>

namespace FE::AssetBuilder
{
    namespace
    {
        //! Time a client gets to accept a message before it is disconnected.
        constexpr uint32_t kWriteTimeoutMilliseconds = 100;
    } // namespace


    bool StatusPipe::Open(const festd::string_view address)
    {
        return IO::PipeServer::Create(address, IO::OpenMode::kWriteOnly, m_server) == IO::ResultCode::kSuccess;
    }


    void StatusPipe::AcceptClients()
    {
        if (!m_server.IsOpen())
            return;

        while (true)
        {
            IO::Pipe client;
            if (m_server.Accept(client, 0) != IO::ResultCode::kSuccess)
                return;

            m_clients.push_back(std::move(client));
        }
    }


    void StatusPipe::Broadcast(const festd::string_view line)
    {
        AcceptClients();

        festd::string message{ line };
        message.push_back('\n');

        for (uint32_t index = m_clients.size(); index > 0; --index)
        {
            IO::Pipe& client = m_clients[index - 1];
            if (client.Write(message.data(), message.size(), kWriteTimeoutMilliseconds) != IO::ResultCode::kSuccess)
                m_clients.erase(m_clients.begin() + (index - 1));
        }
    }


    festd::string GetAssetServerPipeName(const IO::Path& outputDirectory)
    {
        const IO::Path normalizedOutput = IO::GetAbsolutePath(outputDirectory);
        const uint64_t key = HashPathKey(normalizedOutput);

        return IO::MakePipeAddress(Fmt::Format("ferrum-asset-server-{:016x}", key));
    }
} // namespace FE::AssetBuilder
