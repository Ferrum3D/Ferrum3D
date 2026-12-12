#pragma once
#include <Core/CLI/CommandLine.h>
#include <Core/Env/Environment.h>

namespace FE::FerrumCli
{
    struct ProjectDescriptor;


    //! @brief The root of ferrum's command line; ferrum subcommands name it as their Cli::Parent.
    struct CommandLine final : public Cli::Parser
    {
        FE_RTTI("12E492BE-6788-4859-B549-E76E81D90DD4");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Print this help message"))
        Cli::Flag m_help;
        FE_META(Cli::Description("Print version"))
        Cli::Flag m_version;
    };


    //! @brief A ferrum subcommand; Main executes the most nested one on the command line.
    struct Command : public Cli::Subcommand
    {
        FE_RTTI("E2F36093-0CBB-44FF-AB78-FA80B2B5C77B");
        FE_RTTI_Reflect();

        //! @brief Name and domains of the environment the command runs in.
        [[nodiscard]] virtual Env::ApplicationInfo GetApplicationInfo(const ProjectDescriptor& project) const;

        [[nodiscard]] virtual int32_t Execute(const ProjectDescriptor& project) const;
    };


    //! @brief Adds --help to every ferrum subcommand.
    struct FE_META(Cli::Extends::Of<FerrumCli::Command>()) HelpOption final : public Cli::Extension
    {
        FE_RTTI("34849017-60C5-4AF9-8BF6-33C2B8B71284");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Print this help message"))
        Cli::Flag m_help;
    };


    //! @brief Base of the commands that start an application; extensions of it add options to all of them.
    struct Launch : public Command
    {
        FE_RTTI("7FDAD656-F0C5-4522-A528-A643B73E0509");
        FE_RTTI_Reflect();
    };


    struct FE_META(Cli::Parent::Of<FerrumCli::CommandLine>() + Cli::Name("run")
                   + Cli::Description("Run the game; the default command of a project")) RunCommand final : public Launch
    {
        FE_RTTI("289906D3-565A-47B0-9D6E-8BE8EFF8830A");
        FE_RTTI_Reflect();

        [[nodiscard]] Env::ApplicationInfo GetApplicationInfo(const ProjectDescriptor& project) const override;
        [[nodiscard]] int32_t Execute(const ProjectDescriptor& project) const override;
    };


    //! @brief Options of every application that ferrum starts, including the engine flags that modules read.
    struct FE_META(Cli::Extends::Of<FerrumCli::Launch>() + Cli::Description("Launch options")) LaunchOptions final
        : public Cli::Extension
    {
        FE_RTTI("48E1D198-F53C-41F9-8072-7DFC5A39098B");
        FE_RTTI_Reflect();

        FE_META(Cli::Description("Project file, project.json next to the executable by default") + Cli::ValueName("path"))
        Cli::Option m_project;
        FE_META(Cli::Description("Initial world asset instead of the project's") + Cli::ValueName("UUID"))
        Cli::Option m_world;
        FE_META(Cli::Description("Start with the world paused"))
        Cli::Flag m_paused;
        FE_META(Cli::Description("Initial window client size, e.g. 1920x1080") + Cli::ValueName("size"))
        Cli::Option m_window;
        FE_META(Cli::Description("Exit after this many frames once the world is ready") + Cli::ValueName("count"))
        Cli::Option m_frames;
        FE_META(Cli::Description("Render a few ready frames, log statistics and exit"))
        Cli::Flag m_smoke;
        FE_META(Cli::Description("Check ECS schedules before callbacks"))
        Cli::Flag m_ecsValidation;
        FE_META(Cli::Description("Enable Vulkan API validation"))
        Cli::Flag m_apiValidation;
        FE_META(Cli::Description("Enable GPU-assisted Vulkan validation, which includes API validation"))
        Cli::Flag m_gpuValidation;
        FE_META(Cli::Description("Log the times of GPU profiler zones"))
        Cli::Flag m_gpuTimings;
        FE_META(Cli::Description("Frames averaged by each GPU timing log, 120 by default") + Cli::ValueName("count"))
        Cli::Option m_gpuTimingFrames;
        FE_META(Cli::Description("Compile shaders with optimizations in debug builds"))
        Cli::Flag m_optimizedShaders;
        FE_META(Cli::Description("Read shader sources only from the packages in the asset catalog"))
        Cli::Flag m_shaderPackages;
        FE_META(Cli::Description("Engine source tree whose shader sources development builds read, found from the executable "
                                 "by default")
                + Cli::ValueName("path"))
        Cli::Option m_engineRoot;
    };
} // namespace FE::FerrumCli
