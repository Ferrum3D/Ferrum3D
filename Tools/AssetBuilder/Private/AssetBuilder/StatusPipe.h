#pragma once
#include <Core/IO/Pipe.h>
#include <festd/vector.h>

namespace FE::AssetBuilder
{
    //! @brief Broadcasts text lines to every client connected to a local pipe.
    //!
    //! Writes never block for long: a client that does not read its messages in time is disconnected. Not thread-safe.
    struct StatusPipe final
    {
        //! @brief Create the pipe. Fails if another process already serves a pipe at the same address.
        bool Open(festd::string_view address);

        //! @brief Accept clients that connected since the previous call.
        void AcceptClients();

        //! @brief Send one line to every connected client.
        void Broadcast(festd::string_view line);

        [[nodiscard]] uint32_t GetClientCount() const
        {
            return m_clients.size();
        }

    private:
        IO::PipeServer m_server;
        festd::vector<IO::Pipe> m_clients;
    };
} // namespace FE::AssetBuilder
