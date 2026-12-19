#include <Core/IO/Pipe.h>
#include <Core/Platform/Windows/Common.h>
#include <Core/Strings/Encoding.h>
#include <Core/Threading/SpinLock.h>
#include <mutex>

namespace FE::IO
{
    namespace
    {
        constexpr DWORD kPipeBufferSize = 64 * 1024;


        //! @brief A real handle to the calling thread, which CancelSynchronousIo needs.
        struct CurrentThreadHandle final
        {
            HANDLE m_handle = nullptr;

            ~CurrentThreadHandle()
            {
                if (m_handle != nullptr)
                    CloseHandle(m_handle);
            }

            HANDLE Get()
            {
                if (m_handle == nullptr)
                    m_handle = OpenThread(THREAD_TERMINATE, FALSE, GetCurrentThreadId());

                return m_handle;
            }
        };

        thread_local CurrentThreadHandle GCurrentThread;


        DWORD GetClientAccess(const OpenMode mode)
        {
            switch (mode)
            {
            case OpenMode::kReadOnly:
                return GENERIC_READ;
            case OpenMode::kWriteOnly:
                return GENERIC_WRITE;
            case OpenMode::kReadWrite:
                return GENERIC_READ | GENERIC_WRITE;
            default:
                return 0;
            }
        }


        DWORD GetServerAccess(const OpenMode mode)
        {
            switch (mode)
            {
            case OpenMode::kReadOnly:
                return PIPE_ACCESS_INBOUND;
            case OpenMode::kWriteOnly:
                return PIPE_ACCESS_OUTBOUND;
            case OpenMode::kReadWrite:
                return PIPE_ACCESS_DUPLEX;
            default:
                return 0;
            }
        }


        HANDLE CreateManualResetEvent()
        {
            return CreateEventW(nullptr, TRUE, FALSE, nullptr);
        }


        void CloseEvent(HANDLE& event)
        {
            if (event != nullptr)
                CloseHandle(event);

            event = nullptr;
        }


        uint32_t GetRemainingTimeout(const uint32_t timeoutMilliseconds, const uint64_t startTicks)
        {
            if (timeoutMilliseconds == kInfiniteTimeout)
                return kInfiniteTimeout;

            const uint64_t elapsed = GetTickCount64() - startTicks;
            return elapsed >= timeoutMilliseconds ? 0 : static_cast<uint32_t>(timeoutMilliseconds - elapsed);
        }
    } // namespace


    festd::string MakePipeAddress(const festd::string_view name)
    {
        return Fmt::Format("\\\\.\\pipe\\{}", name);
    }


    struct Pipe::Impl final
    {
        HANDLE m_handle = INVALID_HANDLE_VALUE;
        bool m_isOwned = true;
        bool m_isOverlapped = false;
        std::atomic<bool> m_isShutdown = false;

        //! Events of overlapped handles; the shutdown event wakes operations waiting for them.
        HANDLE m_readEvent = nullptr;
        HANDLE m_writeEvent = nullptr;
        HANDLE m_shutdownEvent = nullptr;

        //! Threads in synchronous reads and writes of handles without overlapped I/O, which Shutdown cancels.
        Threading::SpinLock m_blockedLock;
        HANDLE m_blockedReader = nullptr;
        HANDLE m_blockedWriter = nullptr;

        ~Impl()
        {
            if (m_isOwned && m_handle != INVALID_HANDLE_VALUE)
                CloseHandle(m_handle);

            CloseEvent(m_readEvent);
            CloseEvent(m_writeEvent);
            CloseEvent(m_shutdownEvent);
        }

        //! @brief Take ownership of a handle opened for overlapped I/O.
        static ResultCode AttachOverlapped(const HANDLE handle, Pipe& result)
        {
            auto impl = festd::make_unique<Impl>();
            impl->m_handle = handle;
            impl->m_isOverlapped = true;
            impl->m_readEvent = CreateManualResetEvent();
            impl->m_writeEvent = CreateManualResetEvent();
            impl->m_shutdownEvent = CreateManualResetEvent();

            const bool hasEvents = impl->m_readEvent && impl->m_writeEvent && impl->m_shutdownEvent;
            if (!hasEvents)
                return Platform::ConvertWin32IOError(GetLastError());

            result.m_impl = std::move(impl);
            return ResultCode::kSuccess;
        }

        ResultCode Transfer(const bool isRead, void* buffer, const DWORD byteSize, const uint32_t timeoutMilliseconds,
                            DWORD& transferred)
        {
            transferred = 0;
            if (m_isOverlapped)
                return TransferOverlapped(isRead, buffer, byteSize, timeoutMilliseconds, transferred);

            FE_Assert(timeoutMilliseconds == kInfiniteTimeout, "Standard streams do not support timeouts");
            return TransferBlocking(isRead, buffer, byteSize, transferred);
        }

        void Shutdown()
        {
            m_isShutdown.store(true);
            if (m_isOverlapped)
            {
                SetEvent(m_shutdownEvent);
                return;
            }

            // A thread may have announced a call that has not reached the system yet, so cancel until the call is found.
            while (CancelBlockedCalls())
                SwitchToThread();
        }

    private:
        ResultCode TransferOverlapped(const bool isRead, void* buffer, const DWORD byteSize, const uint32_t timeoutMilliseconds,
                                      DWORD& transferred)
        {
            if (m_isShutdown.load())
                return ResultCode::kCanceled;

            OVERLAPPED operation = {};
            operation.hEvent = isRead ? m_readEvent : m_writeEvent;
            ResetEvent(operation.hEvent);

            const BOOL isDone = isRead ? ReadFile(m_handle, buffer, byteSize, nullptr, &operation)
                                       : WriteFile(m_handle, buffer, byteSize, nullptr, &operation);
            if (!isDone && GetLastError() != ERROR_IO_PENDING)
                return Platform::ConvertWin32IOError(GetLastError());

            const HANDLE waits[] = { operation.hEvent, m_shutdownEvent };
            const DWORD signaled = WaitForMultipleObjects(festd::size(waits), waits, FALSE, timeoutMilliseconds);
            if (signaled != WAIT_OBJECT_0)
            {
                // The operation references the stack, so it must finish before returning. It may complete before the
                // cancellation takes effect, and then its data must not be lost.
                CancelIoEx(m_handle, &operation);
                if (GetOverlappedResult(m_handle, &operation, &transferred, TRUE))
                    return ResultCode::kSuccess;

                return signaled == WAIT_TIMEOUT ? ResultCode::kTimedOut : ResultCode::kCanceled;
            }

            if (!GetOverlappedResult(m_handle, &operation, &transferred, FALSE))
                return Platform::ConvertWin32IOError(GetLastError());

            return ResultCode::kSuccess;
        }

        ResultCode TransferBlocking(const bool isRead, void* buffer, const DWORD byteSize, DWORD& transferred)
        {
            HANDLE& blockedThread = isRead ? m_blockedReader : m_blockedWriter;
            {
                std::lock_guard lock{ m_blockedLock };
                if (m_isShutdown.load())
                    return ResultCode::kCanceled;

                blockedThread = GCurrentThread.Get();
            }

            const BOOL isDone = isRead ? ReadFile(m_handle, buffer, byteSize, &transferred, nullptr)
                                       : WriteFile(m_handle, buffer, byteSize, &transferred, nullptr);
            const DWORD error = isDone ? ERROR_SUCCESS : GetLastError();

            {
                std::lock_guard lock{ m_blockedLock };
                blockedThread = nullptr;
            }

            if (!isDone)
                return Platform::ConvertWin32IOError(error);

            return ResultCode::kSuccess;
        }

        //! @brief Cancel the calls of blocked threads; returns true if a thread has not reached its system call yet.
        bool CancelBlockedCalls()
        {
            std::lock_guard lock{ m_blockedLock };

            bool isPending = false;
            for (const HANDLE thread : { m_blockedReader, m_blockedWriter })
            {
                if (thread == nullptr)
                    continue;

                if (!CancelSynchronousIo(thread) && GetLastError() == ERROR_NOT_FOUND)
                    isPending = true;
            }

            return isPending;
        }
    };


    Pipe::Pipe() = default;


    Pipe::~Pipe() = default;


    Pipe::Pipe(Pipe&& other) noexcept = default;


    Pipe& Pipe::operator=(Pipe&& other) noexcept = default;


    ResultCode Pipe::Connect(const festd::string_view address, const OpenMode mode, Pipe& result,
                             const uint32_t timeoutMilliseconds)
    {
        FE_PROFILER_ZONE_TEXT("%.*s", address.size(), address.data());

        result.Close();

        const DWORD access = GetClientAccess(mode);
        if (access == 0)
            return ResultCode::kInvalidArgument;

        const Str::Utf8ToUtf16 wideAddress{ address.data(), address.size() };
        const uint64_t startTicks = GetTickCount64();
        while (true)
        {
            // Identification-level impersonation keeps a server from acting as this process.
            const HANDLE pipe = CreateFileW(wideAddress.ToWideString(),
                                            access,
                                            0,
                                            nullptr,
                                            OPEN_EXISTING,
                                            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                                            nullptr);
            if (pipe != INVALID_HANDLE_VALUE)
            {
                const ResultCode attachResult = Impl::AttachOverlapped(pipe, result);
                if (attachResult != ResultCode::kSuccess)
                    CloseHandle(pipe);

                return attachResult;
            }

            const DWORD error = GetLastError();
            if (error != ERROR_PIPE_BUSY)
                return Platform::ConvertWin32IOError(error);

            const uint32_t remaining = GetRemainingTimeout(timeoutMilliseconds, startTicks);
            if (remaining == 0)
                return ResultCode::kBusy;

            if (WaitNamedPipeW(wideAddress.ToWideString(), remaining))
                continue;

            const DWORD waitError = GetLastError();
            return waitError == ERROR_SEM_TIMEOUT ? ResultCode::kBusy : Platform::ConvertWin32IOError(waitError);
        }
    }


    Pipe Pipe::OpenStandard(const StandardDescriptor descriptor)
    {
        constexpr DWORD kStandardHandles[] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };

        Pipe result;
        const HANDLE handle = GetStdHandle(kStandardHandles[festd::to_underlying(descriptor)]);
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE)
            return result;

        result.m_impl = festd::make_unique<Impl>();
        result.m_impl->m_handle = handle;
        result.m_impl->m_isOwned = false;
        return result;
    }


    bool Pipe::IsOpen() const
    {
        return m_impl != nullptr;
    }


    ResultCode Pipe::Read(void* buffer, const size_t byteSize, size_t& bytesRead, const uint32_t timeoutMilliseconds)
    {
        FE_Assert(IsOpen());

        bytesRead = 0;
        if (byteSize == 0)
            return ResultCode::kSuccess;

        DWORD transferred = 0;
        const DWORD request = static_cast<DWORD>(Math::Min<size_t>(byteSize, Constants::kMaxValue<DWORD>));
        const ResultCode result = m_impl->Transfer(true, buffer, request, timeoutMilliseconds, transferred);
        bytesRead = transferred;

        // A closed writer ends the stream.
        if (result == ResultCode::kBrokenPipe)
            return ResultCode::kSuccess;

        return result;
    }


    ResultCode Pipe::Write(const void* buffer, const size_t byteSize, const uint32_t timeoutMilliseconds)
    {
        FE_Assert(IsOpen());

        const uint64_t startTicks = GetTickCount64();
        size_t bytesWritten = 0;
        while (bytesWritten < byteSize)
        {
            const uint32_t remaining = GetRemainingTimeout(timeoutMilliseconds, startTicks);
            if (remaining == 0)
                return ResultCode::kTimedOut;

            DWORD transferred = 0;
            const DWORD request = static_cast<DWORD>(Math::Min<size_t>(byteSize - bytesWritten, Constants::kMaxValue<DWORD>));
            void* data = const_cast<std::byte*>(static_cast<const std::byte*>(buffer) + bytesWritten);
            const ResultCode result = m_impl->Transfer(false, data, request, remaining, transferred);
            if (result != ResultCode::kSuccess)
                return result;

            bytesWritten += transferred;
        }

        return ResultCode::kSuccess;
    }


    void Pipe::Shutdown()
    {
        if (m_impl)
            m_impl->Shutdown();
    }


    void Pipe::Close()
    {
        m_impl.reset();
    }


    struct PipeServer::Impl final
    {
        Platform::WideString m_address;
        DWORD m_access = 0;
        std::atomic<bool> m_isShutdown = false;

        //! The instance that the next client connects to; clients can connect while no call to Accept waits.
        HANDLE m_listeningPipe = INVALID_HANDLE_VALUE;
        OVERLAPPED m_connect = {};
        bool m_isConnectPending = false;
        HANDLE m_connectEvent = nullptr;
        HANDLE m_shutdownEvent = nullptr;

        explicit Impl(const festd::string_view address)
            : m_address(address)
        {
        }

        ~Impl()
        {
            CloseListeningPipe();
            CloseEvent(m_connectEvent);
            CloseEvent(m_shutdownEvent);
        }

        ResultCode Listen(const bool isFirstInstance)
        {
            DWORD openMode = m_access | FILE_FLAG_OVERLAPPED;
            if (isFirstInstance)
                openMode |= FILE_FLAG_FIRST_PIPE_INSTANCE;

            const HANDLE pipe = CreateNamedPipeW(m_address.data(),
                                                 openMode,
                                                 PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                                 PIPE_UNLIMITED_INSTANCES,
                                                 kPipeBufferSize,
                                                 kPipeBufferSize,
                                                 0,
                                                 nullptr);
            if (pipe == INVALID_HANDLE_VALUE)
            {
                // The first instance flag fails with access denied when another server owns the address.
                const DWORD error = GetLastError();
                return isFirstInstance && error == ERROR_ACCESS_DENIED ? ResultCode::kFileExists
                                                                       : Platform::ConvertWin32IOError(error);
            }

            m_connect = {};
            m_connect.hEvent = m_connectEvent;
            ResetEvent(m_connectEvent);

            // A client that connected between creation and ConnectNamedPipe is reported as ERROR_PIPE_CONNECTED.
            const DWORD error = ConnectNamedPipe(pipe, &m_connect) ? ERROR_SUCCESS : GetLastError();
            m_isConnectPending = error == ERROR_IO_PENDING;
            if (error == ERROR_SUCCESS || error == ERROR_PIPE_CONNECTED)
            {
                SetEvent(m_connectEvent);
            }
            else if (!m_isConnectPending)
            {
                CloseHandle(pipe);
                return Platform::ConvertWin32IOError(error);
            }

            m_listeningPipe = pipe;
            return ResultCode::kSuccess;
        }

        void CloseListeningPipe()
        {
            if (m_listeningPipe == INVALID_HANDLE_VALUE)
                return;

            DWORD transferred = 0;
            if (m_isConnectPending && CancelIoEx(m_listeningPipe, &m_connect))
                GetOverlappedResult(m_listeningPipe, &m_connect, &transferred, TRUE);

            CloseHandle(m_listeningPipe);
            m_listeningPipe = INVALID_HANDLE_VALUE;
            m_isConnectPending = false;
        }

        //! @brief Take the connected instance, or report why it failed.
        ResultCode CompleteConnection(HANDLE& result)
        {
            if (m_isConnectPending)
            {
                DWORD transferred = 0;
                m_isConnectPending = false;
                if (!GetOverlappedResult(m_listeningPipe, &m_connect, &transferred, FALSE))
                {
                    const DWORD error = GetLastError();
                    CloseListeningPipe();
                    return Platform::ConvertWin32IOError(error);
                }
            }

            result = m_listeningPipe;
            m_listeningPipe = INVALID_HANDLE_VALUE;
            return ResultCode::kSuccess;
        }
    };


    PipeServer::PipeServer() = default;


    PipeServer::~PipeServer() = default;


    PipeServer::PipeServer(PipeServer&& other) noexcept = default;


    PipeServer& PipeServer::operator=(PipeServer&& other) noexcept = default;


    ResultCode PipeServer::Create(const festd::string_view address, const OpenMode mode, PipeServer& result)
    {
        FE_PROFILER_ZONE_TEXT("%.*s", address.size(), address.data());

        result.Close();

        auto impl = festd::make_unique<Impl>(address);
        impl->m_access = GetServerAccess(mode);
        if (impl->m_access == 0)
            return ResultCode::kInvalidArgument;

        impl->m_connectEvent = CreateManualResetEvent();
        impl->m_shutdownEvent = CreateManualResetEvent();
        if (impl->m_connectEvent == nullptr || impl->m_shutdownEvent == nullptr)
            return Platform::ConvertWin32IOError(GetLastError());

        const ResultCode listenResult = impl->Listen(true);
        if (listenResult != ResultCode::kSuccess)
            return listenResult;

        result.m_impl = std::move(impl);
        return ResultCode::kSuccess;
    }


    bool PipeServer::IsOpen() const
    {
        return m_impl != nullptr;
    }


    ResultCode PipeServer::Accept(Pipe& result, const uint32_t timeoutMilliseconds)
    {
        FE_Assert(IsOpen());

        result.Close();

        const uint64_t startTicks = GetTickCount64();
        while (true)
        {
            if (m_impl->m_isShutdown.load())
                return ResultCode::kCanceled;

            if (m_impl->m_listeningPipe == INVALID_HANDLE_VALUE)
            {
                const ResultCode listenResult = m_impl->Listen(false);
                if (listenResult != ResultCode::kSuccess)
                    return listenResult;
            }

            const HANDLE waits[] = { m_impl->m_connectEvent, m_impl->m_shutdownEvent };
            const uint32_t remaining = GetRemainingTimeout(timeoutMilliseconds, startTicks);
            const DWORD signaled = WaitForMultipleObjects(festd::size(waits), waits, FALSE, remaining);
            if (signaled == WAIT_TIMEOUT)
                return ResultCode::kTimedOut;

            if (signaled != WAIT_OBJECT_0)
                return ResultCode::kCanceled;

            // A client that disconnected before it was accepted leaves the instance broken; listen again.
            HANDLE client = INVALID_HANDLE_VALUE;
            if (m_impl->CompleteConnection(client) != ResultCode::kSuccess)
                continue;

            const ResultCode attachResult = Pipe::Impl::AttachOverlapped(client, result);
            if (attachResult != ResultCode::kSuccess)
            {
                CloseHandle(client);
                return attachResult;
            }

            // The next client can connect before the next call to Accept; Accept retries if this fails.
            m_impl->Listen(false);
            return ResultCode::kSuccess;
        }
    }


    void PipeServer::Shutdown()
    {
        if (!m_impl)
            return;

        m_impl->m_isShutdown.store(true);
        SetEvent(m_impl->m_shutdownEvent);
    }


    void PipeServer::Close()
    {
        m_impl.reset();
    }
} // namespace FE::IO
