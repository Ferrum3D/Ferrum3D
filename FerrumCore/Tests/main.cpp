#include <Core/Base/Platform.h>
#include <Core/Env/Environment.h>
#include <Core/IO/BaseIO.h>
#include <Core/IO/Path.h>
#include <Core/Jobs/Jobs.h>
#include <Env/ProcessChild.h>
#include <Reflection.gen.h>
#include <gtest/gtest.h>

using namespace FE;

int main(int argc, char** argv)
{
    CallLinkerAnchor_CoreTests();

    testing::FLAGS_gtest_print_utf8 = true;

    Env::ApplicationInfo appInfo;
    appInfo.m_name = "FerrumCoreTests";
    Env::Init(appInfo, argc, const_cast<const char**>(argv));

    if (argc >= 2 && strcmp(argv[1], Env::Tests::kProcessChildFlag) == 0)
    {
        const int32_t childExitCode = Env::Tests::RunProcessChild(argc - 2, argv + 2);
        Env::Shutdown();
        return childExitCode;
    }

    if (Platform::IsDebuggerPresent())
    {
        testing::FLAGS_gtest_break_on_failure = true;
        testing::FLAGS_gtest_catch_exceptions = false;
    }

    testing::InitGoogleTest(&argc, argv);

    // Tests write temporary files to the working directory. GoogleTest has already resolved its own relative paths.
    const IO::Path testDirectory = IO::Directory::GetExecutableDirectory() / "TestFiles";
    FE_Verify(IO::Directory::Create(testDirectory) == IO::ResultCode::kSuccess);
    IO::Directory::SetCurrentDirectory(testDirectory);

    int32_t exitCode = 0;
    Jobs::DispatchMainThread([&exitCode] {
        exitCode = RUN_ALL_TESTS();
        Jobs::StopJobSystem();
    });
    Jobs::StartJobSystem();

    Env::Shutdown();
    return exitCode;
}
