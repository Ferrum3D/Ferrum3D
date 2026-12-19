#include <Core/Env/Process.h>
#include <Core/IO/FileStream.h>
#include <Core/IO/Pipe.h>
#include <Core/Threading/Thread.h>
#include <Env/ProcessChild.h>
#include <atomic>
#include <gtest/gtest.h>

namespace FE::Env::Tests
{
    namespace
    {
        constexpr festd::string_view kTestDirectory = "process-test.ferrum-test-dir";


        //! @brief Write the working directory and the arguments, each followed by a zero byte.
        int32_t WriteArguments(const int32_t argc, const char* const* argv)
        {
            if (argc < 1)
                return 2;

            auto file = IO::FileStream::Open(festd::string_view{ argv[0] }, IO::OpenMode::kCreate);
            if (!file)
                return 3;

            constexpr char kSeparator = '\0';
            const IO::Path workingDirectory = IO::Directory::GetCurrentDirectory();
            (*file)->WriteFromBuffer(workingDirectory.data(), workingDirectory.size());
            (*file)->WriteFromBuffer(&kSeparator, 1);
            for (int32_t index = 1; index < argc; ++index)
            {
                (*file)->WriteFromBuffer(argv[index], strlen(argv[index]));
                (*file)->WriteFromBuffer(&kSeparator, 1);
            }

            return 0;
        }


        //! @brief Block reading standard input, then shut the read down from another thread; exits with 0 if it was canceled.
        int32_t ShutDownStandardInput()
        {
            IO::Pipe input = IO::Pipe::OpenStandard(IO::StandardDescriptor::kStdin);
            if (!input.IsOpen())
                return 2;

            std::atomic<IO::ResultCode> readResult = IO::ResultCode::kUnknownError;
            Threading::Thread reader{ "Standard input reader", [&] {
                                         char buffer[16];
                                         size_t bytesRead = 0;
                                         readResult.store(input.Read(buffer, sizeof(buffer), bytesRead));
                                     } };

            Threading::Sleep(100);
            input.Shutdown();
            reader.Join();
            return readResult.load() == IO::ResultCode::kCanceled ? 0 : 3;
        }


        festd::vector<festd::string> ReadSeparatedFile(const festd::string_view path)
        {
            festd::vector<festd::string> result;
            auto file = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
            EXPECT_TRUE(file);
            if (!file)
                return result;

            festd::vector<char> bytes;
            bytes.resize(static_cast<uint32_t>((*file)->Length()));
            (*file)->ReadToBuffer(bytes.data(), bytes.size());

            uint32_t start = 0;
            for (uint32_t index = 0; index < bytes.size(); ++index)
            {
                if (bytes[index] != '\0')
                    continue;

                result.push_back(festd::string{ bytes.data() + start, index - start });
                start = index + 1;
            }

            return result;
        }


        IO::ResultCode SpawnChild(const festd::span<const festd::string_view> childArguments, Process& result,
                                  const festd::string_view workingDirectory = {},
                                  const ProcessStreams streams = ProcessStreams::kNull)
        {
            festd::vector<festd::string_view> arguments;
            arguments.push_back(kProcessChildFlag);
            for (const festd::string_view argument : childArguments)
                arguments.push_back(argument);

            const IO::Path executable = GetExecutablePath();
            ProcessDesc desc;
            desc.m_executable = executable;
            desc.m_arguments = arguments;
            desc.m_workingDirectory = workingDirectory;
            desc.m_streams = streams;
            return Process::Spawn(desc, result);
        }
    } // namespace


    int32_t RunProcessChild(const int32_t argc, const char* const* argv)
    {
        if (argc < 1)
            return 1;

        const festd::string_view mode{ argv[0] };
        if (mode == "exit" && argc == 2)
            return atoi(argv[1]);

        if (mode == "write-args")
            return WriteArguments(argc - 1, argv + 1);

        if (mode == "stdin-shutdown")
            return ShutDownStandardInput();

        if (mode == "sleep")
        {
            while (true)
                Threading::Sleep(1000);
        }

        return 1;
    }


    TEST(Process, CurrentProcess)
    {
        EXPECT_TRUE(IsProcessRunning(GetCurrentProcessID()));
        EXPECT_TRUE(IO::File::Exists(GetExecutablePath()));

        Process process;
        ASSERT_EQ(Process::Open(GetCurrentProcessID(), process), IO::ResultCode::kSuccess);
        EXPECT_TRUE(process.IsOpen());
        EXPECT_EQ(process.GetID(), GetCurrentProcessID());
        EXPECT_TRUE(process.IsRunning());
        EXPECT_FALSE(process.Wait(0));

        int32_t exitCode = 0;
        EXPECT_FALSE(process.TryGetExitCode(exitCode));
    }


    TEST(Process, ReportsExitCode)
    {
        const festd::string_view arguments[] = { "exit", "42" };
        Process process;
        ASSERT_EQ(SpawnChild(arguments, process), IO::ResultCode::kSuccess);
        EXPECT_NE(process.GetID(), 0u);

        ASSERT_TRUE(process.Wait());
        EXPECT_FALSE(process.IsRunning());

        int32_t exitCode = 0;
        ASSERT_TRUE(process.TryGetExitCode(exitCode));
        EXPECT_EQ(exitCode, 42);
    }


    TEST(Process, PassesArgumentsUnchanged)
    {
        const IO::Path directory = IO::GetAbsolutePath(kTestDirectory);
        ASSERT_EQ(IO::Directory::Create(directory), IO::ResultCode::kSuccess);
        const IO::Path output = directory / "arguments.bin";
        IO::File::Delete(output);
        const auto deferCleanup = festd::defer([&] {
            IO::File::Delete(output);
            IO::Directory::Delete(directory);
        });

        const festd::string_view passed[] = {
            "plain",
            "with space",
            "",
            "quote\"inside",
            "trailing\\",
            "trailing space\\",
            "back\\\\slashes\\\"quote",
            "\\\\server\\share\\",
            "tab\there",
            "mixed \\\" \"\\",
            "--flag=value",
        };

        festd::vector<festd::string_view> arguments;
        arguments.push_back("write-args");
        arguments.push_back(output);
        for (const festd::string_view argument : passed)
            arguments.push_back(argument);

        Process process;
        ASSERT_EQ(SpawnChild(arguments, process, directory), IO::ResultCode::kSuccess);
        ASSERT_TRUE(process.Wait());

        int32_t exitCode = -1;
        ASSERT_TRUE(process.TryGetExitCode(exitCode));
        ASSERT_EQ(exitCode, 0);

        const festd::vector<festd::string> received = ReadSeparatedFile(output);
        ASSERT_EQ(received.size(), festd::size(passed) + 1);
        EXPECT_TRUE(IO::IsSamePath(festd::string_view{ received[0] }, directory)) << received[0].c_str();
        for (uint32_t index = 0; index < festd::size(passed); ++index)
            EXPECT_EQ(festd::string_view{ received[index + 1] }, passed[index]) << "argument " << index;
    }


    TEST(Process, WaitTimesOutAndTerminateEnds)
    {
        const festd::string_view arguments[] = { "sleep" };
        Process process;
        ASSERT_EQ(SpawnChild(arguments, process), IO::ResultCode::kSuccess);
        const ProcessID processID = process.GetID();

        EXPECT_FALSE(process.Wait(20));
        EXPECT_TRUE(process.IsRunning());
        EXPECT_TRUE(IsProcessRunning(processID));

        Process opened;
        ASSERT_EQ(Process::Open(processID, opened), IO::ResultCode::kSuccess);
        EXPECT_TRUE(opened.IsRunning());

        ASSERT_TRUE(process.Terminate());
        EXPECT_TRUE(process.Wait());
        EXPECT_TRUE(opened.Wait(5000));
        EXPECT_FALSE(IsProcessRunning(processID));

        // Closing a reference leaves the process alone, and a moved reference keeps the process.
        Process moved = std::move(process);
        EXPECT_FALSE(process.IsOpen());
        EXPECT_TRUE(moved.IsOpen());
        EXPECT_EQ(moved.GetID(), processID);
    }


    TEST(Process, ShutdownWakesBlockedStandardInputRead)
    {
        // A console of its own gives the child a standard input that blocks until someone types.
        const festd::string_view arguments[] = { "stdin-shutdown" };
        Process process;
        ASSERT_EQ(SpawnChild(arguments, process, {}, ProcessStreams::kNewConsole), IO::ResultCode::kSuccess);

        const bool hasExited = process.Wait(10000);
        if (!hasExited)
            process.Terminate();

        ASSERT_TRUE(hasExited);

        int32_t exitCode = -1;
        ASSERT_TRUE(process.TryGetExitCode(exitCode));
        EXPECT_EQ(exitCode, 0);
    }


    TEST(Process, SpawnFailsForMissingExecutable)
    {
        const IO::Path missing = IO::GetAbsolutePath("missing-executable.ferrum-test-file");
        ProcessDesc desc;
        desc.m_executable = missing;

        Process process;
        EXPECT_EQ(Process::Spawn(desc, process), IO::ResultCode::kNoFileOrDirectory);
        EXPECT_FALSE(process.IsOpen());
    }
} // namespace FE::Env::Tests
