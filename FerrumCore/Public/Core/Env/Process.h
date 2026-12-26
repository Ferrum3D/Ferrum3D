#pragma once
#include <Core/IO/BaseIO.h>

namespace FE::Env
{
    using ProcessID = uint32_t;


    //! @brief Get the operating system identifier of the current process.
    [[nodiscard]] ProcessID GetCurrentProcessID();

    //! @brief Get the absolute path of the executable image of the current process.
    [[nodiscard]] IO::Path GetExecutablePath();

    //! @brief Test whether a process with the identifier exists and has not exited.
    //!
    //! Identifiers are reused after a process exits, so a true result only means that some process has the identifier.
    //! Processes of other users that cannot be opened count as running.
    [[nodiscard]] bool IsProcessRunning(ProcessID processID);


    //! @brief Where the standard streams of a spawned process go.
    enum class ProcessStreams : uint32_t
    {
        kInherit,    //!< Share the standard input, output and error of this process.
        kNull,       //!< Read from and write to the null device; the process shows no console window.
        kNewConsole, //!< A console of its own, shown minimized and inactive; the same as kNull where consoles do not exist.
    };


    //! @brief Describes a process to start.
    struct ProcessDesc final
    {
        //! Path of the executable image; it is not searched for in the PATH.
        festd::string_view m_executable;

        //! Arguments after the executable path, passed to the process unchanged.
        festd::span<const festd::string_view> m_arguments;

        //! Working directory of the process; empty to inherit the working directory of this process.
        festd::string_view m_workingDirectory;

        ProcessStreams m_streams = ProcessStreams::kInherit;
    };


    //! @brief An owned reference to a running or exited process.
    //!
    //! Closing the reference, including by destruction, does not stop the process.
    struct Process final
    {
        Process() = default;
        ~Process();

        Process(const Process&) = delete;
        Process& operator=(const Process&) = delete;

        Process(Process&& other) noexcept;
        Process& operator=(Process&& other) noexcept;

        //! @brief Start a new process.
        static IO::ResultCode Spawn(const ProcessDesc& desc, Process& result);

        //! @brief Open a reference to an existing process to wait for it.
        static IO::ResultCode Open(ProcessID processID, Process& result);

        //! @brief Get the identifier assigned to the process by the operating system.
        [[nodiscard]] ProcessID GetID() const
        {
            return m_id;
        }

        //! @brief Check if the object refers to a process, which may have exited already.
        [[nodiscard]] bool IsOpen() const
        {
            return m_nativeHandle != 0;
        }

        //! @brief Check if the process has not exited yet.
        [[nodiscard]] bool IsRunning() const;

        //! @brief Wait until the process exits or the timeout elapses.
        //!
        //! @return True if the process has exited.
        bool Wait(uint32_t timeoutMilliseconds = IO::kInfiniteTimeout) const;

        //! @brief Get the exit code of an exited process.
        //!
        //! @return False if the process is still running or the code is not available.
        bool TryGetExitCode(int32_t& result) const;

        //! @brief Ask the operating system to end the process immediately.
        bool Terminate() const;

        //! @brief Release the reference without affecting the process.
        void Close();

    private:
        uint64_t m_nativeHandle = 0;
        ProcessID m_id = 0;
    };
} // namespace FE::Env
