#pragma once
#include <Core/IO/BaseIO.h>
#include <Core/Memory/Memory.h>

namespace FE::IO
{
    //! @brief Get the address of a local pipe that servers and clients on this machine share.
    //!
    //! The address is `\\.\pipe\<name>` on Windows and a socket path in the user's runtime directory on POSIX systems.
    //! Names consist of ASCII letters, digits, '-', '_' and '.'.
    [[nodiscard]] festd::string MakePipeAddress(festd::string_view name);


    //! @brief One end of a byte stream: a connection to a local pipe or a standard stream of this process.
    //!
    //! One thread may read while another writes, and any thread may call Shutdown meanwhile. Close a pipe only when no other
    //! thread uses it.
    struct Pipe final
    {
        Pipe();
        ~Pipe();

        Pipe(const Pipe&) = delete;
        Pipe& operator=(const Pipe&) = delete;

        Pipe(Pipe&& other) noexcept;
        Pipe& operator=(Pipe&& other) noexcept;

        //! @brief Connect to a pipe server.
        //!
        //! @param address The address from MakePipeAddress.
        //! @param mode    kReadOnly, kWriteOnly or kReadWrite; it must agree with the direction the server serves.
        //! @param result  The connected pipe.
        //! @param timeoutMilliseconds How long to wait for a server that is busy with other clients.
        //!
        //! @return kNoFileOrDirectory if no server listens at the address, kBusy if the server stayed busy.
        static ResultCode Connect(festd::string_view address, OpenMode mode, Pipe& result, uint32_t timeoutMilliseconds = 0);

        //! @brief Get a pipe that reads or writes a standard stream; closing it leaves the stream open.
        [[nodiscard]] static Pipe OpenStandard(StandardDescriptor descriptor);

        //! @brief Check if the object refers to an open pipe.
        [[nodiscard]] bool IsOpen() const;

        //! @brief Wait for data and read what is available, up to the buffer size.
        //!
        //! Standard streams only support kInfiniteTimeout.
        //!
        //! @return kSuccess with zero bytes read when the other end has closed, kTimedOut when no data arrived in time,
        //!         kCanceled after Shutdown.
        ResultCode Read(void* buffer, size_t byteSize, size_t& bytesRead, uint32_t timeoutMilliseconds = kInfiniteTimeout);

        //! @brief Write the whole buffer.
        //!
        //! Standard streams only support kInfiniteTimeout. After kTimedOut part of the buffer may have been written.
        //!
        //! @return kBrokenPipe when the other end has closed, kTimedOut when the reader did not take the data in time,
        //!         kCanceled after Shutdown.
        ResultCode Write(const void* buffer, size_t byteSize, uint32_t timeoutMilliseconds = kInfiniteTimeout);

        //! @brief Make blocked and later reads and writes return kCanceled; any thread may call it.
        void Shutdown();

        //! @brief Close the pipe. Does nothing if it is not open.
        void Close();

    private:
        struct Impl;
        festd::unique_ptr<Impl> m_impl;

        friend struct PipeServer;
    };


    //! @brief Accepts connections of clients to a local pipe address.
    //!
    //! While the server is open, one client can connect before the next call to Accept; more clients wait in Connect.
    struct PipeServer final
    {
        PipeServer();
        ~PipeServer();

        PipeServer(const PipeServer&) = delete;
        PipeServer& operator=(const PipeServer&) = delete;

        PipeServer(PipeServer&& other) noexcept;
        PipeServer& operator=(PipeServer&& other) noexcept;

        //! @brief Start listening at an address.
        //!
        //! @param address The address from MakePipeAddress.
        //! @param mode    The direction the server serves in: kReadOnly, kWriteOnly or kReadWrite.
        //! @param result  The listening server.
        //!
        //! @return kFileExists if another server listens at the address.
        static ResultCode Create(festd::string_view address, OpenMode mode, PipeServer& result);

        //! @brief Check if the server is open.
        [[nodiscard]] bool IsOpen() const;

        //! @brief Wait for the next client.
        //!
        //! @return kTimedOut when no client connected in time, kCanceled after Shutdown.
        ResultCode Accept(Pipe& result, uint32_t timeoutMilliseconds = kInfiniteTimeout);

        //! @brief Make a blocked call and later calls to Accept return kCanceled; any thread may call it.
        void Shutdown();

        //! @brief Close the server. Does nothing if it is not open.
        void Close();

    private:
        struct Impl;
        festd::unique_ptr<Impl> m_impl;
    };
} // namespace FE::IO
