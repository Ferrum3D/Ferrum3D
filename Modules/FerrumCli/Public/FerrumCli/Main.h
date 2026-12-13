#pragma once
#include <FerrumCli/CommandLine.h>
#include <Framework/Application/Project.h>
#include <GameFramework/Application.h>

namespace FE::FerrumCli
{
    struct ProjectDescriptor;


    //! @brief What an application factory reads and may change before the application initializes.
    struct LaunchContext final
    {
        //! The launch command; project options are its extensions.
        const Launch& m_command;
        const ProjectDescriptor& m_project;
        GameFramework::ApplicationSettings& m_settings;
    };


    //! @brief Optional layer attached to every launched application, e.g. the console of development game clients.
    //!
    //! Shipping executables register none; development tools register theirs from the entry point.
    struct LaunchLayer
    {
        virtual ~LaunchLayer() = default;

        //! @brief Add extensions before the application initializes.
        virtual void Attach(GameFramework::Application& application, const LaunchContext& context) = 0;
        //! @brief Remove them after it shut down.
        virtual void Detach(GameFramework::Application& application) = 0;
    };


    //! @brief Borrow a layer for every later launch; layers attach in the order they were added.
    void AddLaunchLayer(LaunchLayer& layer);


    using CreateApplicationFunc = GameFramework::Application* (*)(LaunchContext&);


    //! @brief The project an executable runs; an empty descriptor leaves only the engine commands.
    struct ProjectDescriptor final
    {
        //! Main loads the project file into m_settings before it launches an application; main.cpp leaves both empty. A shipping
        //! executable reads the file it embeds, whose paths are relative to the executable, as if it were next to it.
        IO::Path m_settingsFile;
        Framework::Project m_settings;

        IO::AssetID m_world = IO::AssetID::kNull;
        CreateApplicationFunc m_createGame = nullptr;
        //! Null in shipping builds, which do not have the editor.
        CreateApplicationFunc m_createEditor = nullptr;
        //! Logs project statistics at the end of a successful smoke run.
        void (*m_reportSmoke)(GameFramework::Application& application) = nullptr;
    };


    //! @brief Parse a command line without the executable path.
    //!
    //! With a default command, an empty command line or one that starts with an option other than --help and --version runs it.
    CommandLine ParseCommandLine(std::pmr::memory_resource* allocator, festd::span<const festd::string_view> arguments,
                                 bool hasDefaultCommand);

    void PrintHelp(const Cli::Command& command);

    //! @brief Create, run and shut down an application with the options of a launch command.
    int32_t RunApplication(const Launch& command, const ProjectDescriptor& project, CreateApplicationFunc create);

    //! @brief Parse the command line, initialize the environment and execute a command; a project runs its game by default.
    int32_t Main(int32_t argc, const char** argv, const ProjectDescriptor& project);

    //! @brief Embed the project file that a shipping executable runs.
    //!
    //! fe_add_game_project generates a source for shipping executables that calls it during static initialization, before main.
    void SetEmbeddedProjectFile(festd::span<const std::byte> contents);
} // namespace FE::FerrumCli
