#include <Core/Env/Process.h>
#include <Core/Platform/Windows/Common.h>
#include <Core/Strings/Encoding.h>

namespace FE::Env
{
    namespace
    {
        HANDLE ToNative(const uint64_t handle)
        {
            return reinterpret_cast<HANDLE>(handle);
        }


        bool NeedsQuotes(const festd::string_view argument)
        {
            if (argument.empty())
                return true;

            for (uint32_t index = 0; index < argument.size(); ++index)
            {
                const char byte = argument.byte_at(index);
                if (byte == ' ' || byte == '\t' || byte == '\n' || byte == '\v' || byte == '"')
                    return true;
            }

            return false;
        }


        //! @brief Quote an argument so that CommandLineToArgvW and the C runtime parse it back unchanged.
        void AppendArgument(festd::string& commandLine, const festd::string_view argument)
        {
            if (!commandLine.empty())
                commandLine.push_back(' ');

            if (!NeedsQuotes(argument))
            {
                commandLine.append(argument);
                return;
            }

            commandLine.push_back('"');

            uint32_t index = 0;
            while (index < argument.size())
            {
                uint32_t backslashCount = 0;
                while (index < argument.size() && argument.byte_at(index) == '\\')
                {
                    ++backslashCount;
                    ++index;
                }

                // Backslashes are literal unless a quote follows them, and the closing quote follows the last ones.
                if (index == argument.size())
                {
                    commandLine.append(backslashCount * 2, '\\');
                    break;
                }

                if (argument.byte_at(index) == '"')
                {
                    commandLine.append(backslashCount * 2 + 1, '\\');
                    commandLine.push_back('"');
                    ++index;
                    continue;
                }

                commandLine.append(backslashCount, '\\');

                // Runs between ASCII separators keep multibyte UTF-8 sequences whole.
                const uint32_t runStart = index;
                while (index < argument.size() && argument.byte_at(index) != '\\' && argument.byte_at(index) != '"')
                    ++index;

                commandLine.append(argument.data() + runStart, index - runStart);
            }

            commandLine.push_back('"');
        }


        //! @brief Inheritable handles that become the standard streams of a new process.
        struct InheritedStreams final
        {
            HANDLE m_streams[3] = {};
            HANDLE m_uniqueHandles[3] = {};
            uint32_t m_uniqueCount = 0;

            InheritedStreams() = default;
            InheritedStreams(const InheritedStreams&) = delete;
            InheritedStreams& operator=(const InheritedStreams&) = delete;

            ~InheritedStreams()
            {
                for (uint32_t index = 0; index < m_uniqueCount; ++index)
                    CloseHandle(m_uniqueHandles[index]);
            }

            [[nodiscard]] bool IsEmpty() const
            {
                return m_uniqueCount == 0;
            }

            IO::ResultCode OpenNull()
            {
                SECURITY_ATTRIBUTES security = {};
                security.nLength = sizeof(security);
                security.bInheritHandle = TRUE;

                const HANDLE nullDevice = CreateFileW(L"NUL",
                                                      GENERIC_READ | GENERIC_WRITE,
                                                      FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                      &security,
                                                      OPEN_EXISTING,
                                                      0,
                                                      nullptr);
                if (nullDevice == INVALID_HANDLE_VALUE)
                    return Platform::ConvertWin32IOError(GetLastError());

                m_uniqueHandles[m_uniqueCount++] = nullDevice;
                for (HANDLE& stream : m_streams)
                    stream = nullDevice;

                return IO::ResultCode::kSuccess;
            }

            IO::ResultCode DuplicateStandard()
            {
                constexpr DWORD kStandardHandles[] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
                const HANDLE process = GetCurrentProcess();
                for (uint32_t index = 0; index < festd::size(kStandardHandles); ++index)
                {
                    // Processes without a console, such as GUI applications, may have no standard streams.
                    const HANDLE source = GetStdHandle(kStandardHandles[index]);
                    if (source == nullptr || source == INVALID_HANDLE_VALUE)
                        continue;

                    HANDLE duplicate = nullptr;
                    if (!DuplicateHandle(process, source, process, &duplicate, 0, TRUE, DUPLICATE_SAME_ACCESS))
                        return Platform::ConvertWin32IOError(GetLastError());

                    m_uniqueHandles[m_uniqueCount++] = duplicate;
                    m_streams[index] = duplicate;
                }

                return IO::ResultCode::kSuccess;
            }
        };


        //! @brief Limits inheritance to the standard stream handles, so that the new process gets no other handles.
        struct HandleListAttribute final
        {
            festd::inline_vector<uint64_t, 16> m_storage;
            LPPROC_THREAD_ATTRIBUTE_LIST m_list = nullptr;

            HandleListAttribute() = default;
            HandleListAttribute(const HandleListAttribute&) = delete;
            HandleListAttribute& operator=(const HandleListAttribute&) = delete;

            ~HandleListAttribute()
            {
                if (m_list != nullptr)
                    DeleteProcThreadAttributeList(m_list);
            }

            IO::ResultCode Initialize(HANDLE* handles, const uint32_t handleCount)
            {
                SIZE_T byteSize = 0;
                InitializeProcThreadAttributeList(nullptr, 1, 0, &byteSize);
                m_storage.resize(static_cast<uint32_t>((byteSize + sizeof(uint64_t) - 1) / sizeof(uint64_t)));

                auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(m_storage.data());
                if (!InitializeProcThreadAttributeList(list, 1, 0, &byteSize))
                    return Platform::ConvertWin32IOError(GetLastError());

                m_list = list;
                if (!UpdateProcThreadAttribute(list,
                                               0,
                                               PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                               handles,
                                               handleCount * sizeof(HANDLE),
                                               nullptr,
                                               nullptr))
                {
                    return Platform::ConvertWin32IOError(GetLastError());
                }

                return IO::ResultCode::kSuccess;
            }
        };


        IO::ResultCode OpenStreams(const ProcessStreams streams, InheritedStreams& result)
        {
            switch (streams)
            {
            case ProcessStreams::kInherit:
                return result.DuplicateStandard();
            case ProcessStreams::kNull:
                return result.OpenNull();
            case ProcessStreams::kNewConsole:
            default:
                return IO::ResultCode::kSuccess;
            }
        }
    } // namespace


    ProcessID GetCurrentProcessID()
    {
        return GetCurrentProcessId();
    }


    bool IsProcessRunning(const ProcessID processID)
    {
        const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, processID);
        if (process == nullptr)
            return GetLastError() == ERROR_ACCESS_DENIED;

        const bool isRunning = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
        CloseHandle(process);
        return isRunning;
    }


    Process::~Process()
    {
        Close();
    }


    Process::Process(Process&& other) noexcept
        : m_nativeHandle(other.m_nativeHandle)
        , m_id(other.m_id)
    {
        other.m_nativeHandle = 0;
        other.m_id = 0;
    }


    Process& Process::operator=(Process&& other) noexcept
    {
        if (this == &other)
            return *this;

        Close();
        m_nativeHandle = other.m_nativeHandle;
        m_id = other.m_id;
        other.m_nativeHandle = 0;
        other.m_id = 0;
        return *this;
    }


    IO::ResultCode Process::Spawn(const ProcessDesc& desc, Process& result)
    {
        FE_PROFILER_ZONE_TEXT("%.*s", desc.m_executable.size(), desc.m_executable.data());

        result.Close();
        if (desc.m_executable.empty())
            return IO::ResultCode::kInvalidArgument;

        const IO::Path executable = IO::MakeNativePath(desc.m_executable);
        festd::string commandLine;
        AppendArgument(commandLine, executable);
        for (const festd::string_view argument : desc.m_arguments)
            AppendArgument(commandLine, argument);

        InheritedStreams streams;
        if (const IO::ResultCode streamResult = OpenStreams(desc.m_streams, streams); streamResult != IO::ResultCode::kSuccess)
            return streamResult;

        STARTUPINFOEXW startup = {};
        startup.StartupInfo.cb = sizeof(startup.StartupInfo);
        DWORD creationFlags = 0;

        HandleListAttribute handleList;
        if (!streams.IsEmpty())
        {
            const IO::ResultCode attributeResult = handleList.Initialize(streams.m_uniqueHandles, streams.m_uniqueCount);
            if (attributeResult != IO::ResultCode::kSuccess)
                return attributeResult;

            startup.lpAttributeList = handleList.m_list;
            startup.StartupInfo.cb = sizeof(startup);
            creationFlags |= EXTENDED_STARTUPINFO_PRESENT;
            startup.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = streams.m_streams[0];
            startup.StartupInfo.hStdOutput = streams.m_streams[1];
            startup.StartupInfo.hStdError = streams.m_streams[2];
        }

        if (desc.m_streams == ProcessStreams::kNull)
            creationFlags |= CREATE_NO_WINDOW;

        if (desc.m_streams == ProcessStreams::kNewConsole)
        {
            creationFlags |= CREATE_NEW_CONSOLE;
            startup.StartupInfo.dwFlags |= STARTF_USESHOWWINDOW;
            startup.StartupInfo.wShowWindow = SW_SHOWMINNOACTIVE;
        }

        const Str::Utf8ToUtf16 wideExecutable{ executable.data(), executable.size() };
        Platform::WideString wideCommandLine{ commandLine };
        const Str::Utf8ToUtf16 wideWorkingDirectory{ desc.m_workingDirectory.data(), desc.m_workingDirectory.size() };

        PROCESS_INFORMATION process = {};
        const BOOL isCreated = CreateProcessW(wideExecutable.ToWideString(),
                                              wideCommandLine.data(),
                                              nullptr,
                                              nullptr,
                                              streams.IsEmpty() ? FALSE : TRUE,
                                              creationFlags,
                                              nullptr,
                                              desc.m_workingDirectory.empty() ? nullptr : wideWorkingDirectory.ToWideString(),
                                              &startup.StartupInfo,
                                              &process);
        if (!isCreated)
            return Platform::ConvertWin32IOError(GetLastError());

        CloseHandle(process.hThread);
        result.m_nativeHandle = reinterpret_cast<uint64_t>(process.hProcess);
        result.m_id = process.dwProcessId;
        return IO::ResultCode::kSuccess;
    }


    IO::ResultCode Process::Open(const ProcessID processID, Process& result)
    {
        result.Close();

        constexpr DWORD kWaitAccess = SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION;
        HANDLE process = OpenProcess(kWaitAccess | PROCESS_TERMINATE, FALSE, processID);
        if (process == nullptr && GetLastError() == ERROR_ACCESS_DENIED)
            process = OpenProcess(kWaitAccess, FALSE, processID);

        if (process == nullptr)
        {
            const DWORD error = GetLastError();
            return error == ERROR_INVALID_PARAMETER ? IO::ResultCode::kNoFileOrDirectory : Platform::ConvertWin32IOError(error);
        }

        result.m_nativeHandle = reinterpret_cast<uint64_t>(process);
        result.m_id = processID;
        return IO::ResultCode::kSuccess;
    }


    bool Process::IsRunning() const
    {
        return !Wait(0);
    }


    bool Process::Wait(const uint32_t timeoutMilliseconds) const
    {
        FE_Assert(IsOpen());

        static_assert(INFINITE == IO::kInfiniteTimeout);
        return WaitForSingleObject(ToNative(m_nativeHandle), timeoutMilliseconds) == WAIT_OBJECT_0;
    }


    bool Process::TryGetExitCode(int32_t& result) const
    {
        if (!Wait(0))
            return false;

        DWORD exitCode = 0;
        if (!GetExitCodeProcess(ToNative(m_nativeHandle), &exitCode))
            return false;

        result = static_cast<int32_t>(exitCode);
        return true;
    }


    bool Process::Terminate() const
    {
        FE_Assert(IsOpen());
        return TerminateProcess(ToNative(m_nativeHandle), 1) != FALSE;
    }


    void Process::Close()
    {
        if (m_nativeHandle != 0)
            CloseHandle(ToNative(m_nativeHandle));

        m_nativeHandle = 0;
        m_id = 0;
    }
} // namespace FE::Env
