#include <FerrumCli/Main.h>
#include <gtest/gtest.h>

using namespace FE;
using namespace FE::FerrumCli;

namespace
{
    struct CommandLineFixture : testing::Test
    {
        std::byte m_storage[8192];
        std::pmr::monotonic_buffer_resource m_allocator{ m_storage, sizeof(m_storage) };

        template<uint32_t TSize>
        CommandLine Parse(const festd::string_view (&arguments)[TSize], const bool hasDefaultCommand = true)
        {
            return ParseCommandLine(&m_allocator, festd::span<const festd::string_view>{ arguments }, hasDefaultCommand);
        }

        CommandLine ParseEmpty(const bool hasDefaultCommand)
        {
            return ParseCommandLine(&m_allocator, {}, hasDefaultCommand);
        }
    };
} // namespace


TEST_F(CommandLineFixture, EmptyCommandLineRunsTheGame)
{
    const CommandLine commandLine = ParseEmpty(true);
    ASSERT_TRUE(commandLine.IsValid()) << commandLine.GetError().data();

    const auto* run = commandLine.GetSubcommand<RunCommand>();
    ASSERT_NE(run, nullptr);
    ASSERT_NE(run->GetExtension<LaunchOptions>(), nullptr);
    EXPECT_FALSE(run->GetExtension<LaunchOptions>()->m_paused);
}


TEST_F(CommandLineFixture, LeadingOptionsGoToTheDefaultCommand)
{
    const festd::string_view arguments[] = { "--paused", "--frames", "3", "--window=640x480" };
    const CommandLine commandLine = Parse(arguments);
    ASSERT_TRUE(commandLine.IsValid()) << commandLine.GetError().data();

    const auto* run = commandLine.GetSubcommand<RunCommand>();
    ASSERT_NE(run, nullptr);
    const LaunchOptions& options = *run->GetExtension<LaunchOptions>();
    EXPECT_TRUE(options.m_paused);
    EXPECT_EQ(options.m_frames.Get(), "3");
    EXPECT_EQ(options.m_window.Get(), "640x480");
}


TEST_F(CommandLineFixture, RootOptionsAndCommandsAreKept)
{
    const festd::string_view help[] = { "--help" };
    const CommandLine helpLine = Parse(help);
    ASSERT_TRUE(helpLine.IsValid());
    EXPECT_TRUE(helpLine.m_help);
    EXPECT_EQ(helpLine.m_subcommand, nullptr);

    const festd::string_view runHelp[] = { "run", "--help" };
    const CommandLine runHelpLine = Parse(runHelp);
    ASSERT_TRUE(runHelpLine.IsValid());
    ASSERT_NE(runHelpLine.GetSubcommand<RunCommand>(), nullptr);
    EXPECT_TRUE(runHelpLine.GetSubcommand<RunCommand>()->GetExtension<HelpOption>()->m_help);
    EXPECT_FALSE(runHelpLine.m_help);
}


TEST_F(CommandLineFixture, ExecutablesWithoutAGameHaveNoDefaultCommand)
{
    const CommandLine commandLine = ParseEmpty(false);
    ASSERT_TRUE(commandLine.IsValid());
    EXPECT_EQ(commandLine.m_subcommand, nullptr);

    const festd::string_view options[] = { "--paused" };
    EXPECT_FALSE(Parse(options, false).IsValid());
}


TEST_F(CommandLineFixture, RejectsUnknownLaunchOptions)
{
    const festd::string_view arguments[] = { "run", "--no-such-option" };
    EXPECT_FALSE(Parse(arguments).IsValid());
}


TEST_F(CommandLineFixture, RunHelpListsLaunchOptions)
{
    const festd::string_view arguments[] = { "run" };
    const CommandLine commandLine = Parse(arguments);
    ASSERT_NE(commandLine.GetSubcommand<RunCommand>(), nullptr);

    const festd::pmr::string help = Cli::BuildHelp(&m_allocator, "ferrum", *commandLine.GetSubcommand<RunCommand>());
    EXPECT_NE(help.find("Usage: ferrum run [options]"), help.end());
    EXPECT_NE(help.find("--help"), help.end());
    EXPECT_NE(help.find("--gpu-validation"), help.end());
    EXPECT_NE(help.find("--world <UUID>"), help.end());
}
