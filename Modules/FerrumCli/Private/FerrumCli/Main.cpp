#include <FerrumCli/Main.h>
#include <FerrumCli/Reflection.gen.h>

#include <Core/IO/BaseIO.h>
#include <Core/IO/Path.h>
#include <Core/Jobs/Jobs.h>
#include <Core/Logging/Logger.h>
#include <Core/Strings/Encoding.h>
#include <Graphics/Assets/TextureStreamer.h>
#include <Graphics/Renderer.h>
#include <charconv>

namespace FE::FerrumCli
{
    namespace
    {
        //! Ready frames that a smoke run renders unless --frames sets a count.
        constexpr uint32_t kSmokeFrameCount = 8;

        constexpr const char* kEngineName = "Ferrum";

        festd::inline_vector<LaunchLayer*, 4> GLaunchLayers;

        //! Constant-initialized, so that static initializers of other translation units can set it.
        festd::span<const std::byte> GEmbeddedProjectFile;


        [[nodiscard]] std::pmr::memory_resource* GetAllocator()
        {
            return Env::GetStaticAllocator(Memory::StaticAllocatorType::kLinear);
        }


        [[nodiscard]] bool NeedsDefaultCommand(const festd::span<const festd::string_view> arguments)
        {
            if (arguments.empty())
                return true;

            const festd::string_view first = arguments[0];
            return first.starts_with("--") && first != "--help" && first != "--version";
        }


        [[nodiscard]] bool ParseUInt(const festd::string_view text, uint32_t& result)
        {
            const char* end = text.data() + text.size();
            const auto [next, error] = std::from_chars(text.data(), end, result);
            return error == std::errc{} && next == end;
        }


        //! Accepts "1920x1080".
        [[nodiscard]] bool ParseWindowSize(const festd::string_view text, Vector2Int& result)
        {
            const char* end = text.data() + text.size();
            int32_t width = 0;
            const auto [separator, widthError] = std::from_chars(text.data(), end, width);
            if (widthError != std::errc{} || separator == end || *separator != 'x')
                return false;

            int32_t height = 0;
            const auto [next, heightError] = std::from_chars(separator + 1, end, height);
            if (heightError != std::errc{} || next != end || width <= 0 || height <= 0)
                return false;

            result = Vector2Int(width, height);
            return true;
        }


        [[nodiscard]] bool ParseAssetID(const festd::string_view text, IO::AssetID& result)
        {
            constexpr uint32_t kUuidLength = 36;
            if (text.size() != kUuidLength)
                return false;

            for (uint32_t index = 0; index < kUuidLength; ++index)
            {
                const char character = text.data()[index];
                const bool isSeparator = index == 8 || index == 13 || index == 18 || index == 23;
                if (isSeparator ? character != '-' : !ASCII::IsHexDigit(character))
                    return false;
            }

            result = IO::AssetID::Parse(festd::ascii_view{ text.data(), text.size() });
            return result.IsValid();
        }


        [[nodiscard]] bool ReadSettings(const LaunchOptions& options, const ProjectDescriptor& project,
                                        GameFramework::ApplicationSettings& settings)
        {
            settings.m_assetDirectory =
                Framework::ResolveProjectPath(project.m_settingsFile, project.m_settings.m_assetDirectory);
            if (!project.m_settings.m_shaderDirectory.empty())
            {
                settings.m_shaderDirectory =
                    Framework::ResolveProjectPath(project.m_settingsFile, project.m_settings.m_shaderDirectory);
            }

            settings.m_world = project.m_world;
            settings.m_startPaused = static_cast<bool>(options.m_paused);
            if (options.m_world && !ParseAssetID(options.m_world.Get(), settings.m_world))
            {
                IO::EPrintLn("Error: Option '--world' expects an asset UUID");
                return false;
            }

            if (options.m_window && !ParseWindowSize(options.m_window.Get(), settings.m_windowSize))
            {
                IO::EPrintLn("Error: Option '--window' expects a size such as 1920x1080");
                return false;
            }

            return true;
        }


        void ReportSmoke(GameFramework::Application& application, const ProjectDescriptor& project)
        {
            const Framework::ScheduleDiagnostics diagnostics = application.GetWorld().GetScheduleDiagnostics();
            Logger::LogInfo("{} rendered its world successfully: {} scheduler jobs, {} cascade batches, {} callbacks",
                            Env::GetApplicationInfo().m_name,
                            diagnostics.m_jobs,
                            diagnostics.m_treeBatches,
                            diagnostics.m_callbacks);

            if (project.m_reportSmoke != nullptr)
                project.m_reportSmoke(application);

            const Graphics::TextureStreamer* textures = Graphics::Renderer::Get().GetTextureStreamer();
            if (textures == nullptr)
                return;

            const Graphics::TextureStreamer::Statistics statistics = textures->GetStatistics();
            Logger::LogInfo(
                "Texture streaming: {} budgeted bytes, {} reserved heap bytes, {} reserved textures, {} tiles mapped, {} "
                "tiles unmapped",
                textures->GetBudgetedBytes(),
                textures->GetMappedHeapBytes(),
                statistics.m_reservedTextureCount,
                statistics.m_mappedTileCount,
                statistics.m_unmappedTileCount);
        }


        //! The most nested command on the command line, if it is a ferrum command.
        [[nodiscard]] const Command* FindCommand(const CommandLine& commandLine)
        {
            const Cli::Command* command = &commandLine;
            while (command->m_subcommand != nullptr)
                command = command->m_subcommand;

            return Rtti::Cast<const Command*>(command);
        }


        //! @brief The launch command that loads the project file; executables without applications and --help need none.
        [[nodiscard]] const Launch* FindProjectLaunch(const CommandLine& commandLine, const ProjectDescriptor& project)
        {
            if (!commandLine.IsValid() || commandLine.m_help || commandLine.m_version)
                return nullptr;

            const bool hasApplications = project.m_createGame != nullptr || project.m_createEditor != nullptr;
            if (!hasApplications)
                return nullptr;

            const auto* launch = Rtti::Cast<const Launch*>(FindCommand(commandLine));
            if (launch == nullptr || launch->GetExtension<HelpOption>()->m_help)
                return nullptr;

            return launch;
        }


        [[nodiscard]] festd::expected<Framework::Project, festd::fixed_string> ReadProjectFile(const LaunchOptions& options,
                                                                                               IO::Path& settingsFile)
        {
#if FE_DEVELOPMENT
            if (!options.m_project || options.m_project.Get().empty())
                return festd::unexpected(festd::fixed_string{ "Option '--project' is required" });

            settingsFile = IO::NormalizePath(IO::GetAbsolutePath(options.m_project.Get()));
            auto project = Framework::LoadProject(settingsFile);
            if (!project)
                return festd::unexpected(Fmt::FixedFormat("{}: {}", settingsFile, festd::string_view{ project.error() }));

            return project;
#else
            if (options.m_project)
                return festd::unexpected(festd::fixed_string{ "Shipping executables run the project file they embed" });

            if (GEmbeddedProjectFile.empty())
                return festd::unexpected(festd::fixed_string{ "This executable embeds no project file" });

            settingsFile = IO::Directory::GetExecutableDirectory() / "project.json";
            return Framework::ParseProject(GEmbeddedProjectFile);
#endif
        }


        [[nodiscard]] bool LoadProjectFile(const Launch& command, ProjectDescriptor& project)
        {
            const LaunchOptions& options = *command.GetExtension<LaunchOptions>();
            auto settings = ReadProjectFile(options, project.m_settingsFile);
            if (!settings)
            {
                IO::EPrintLn("Error: Cannot load the project: {}", festd::string_view{ settings.error() });
                return false;
            }

            project.m_settings = std::move(*settings);
            return true;
        }


        [[nodiscard]] int32_t Execute(const CommandLine& commandLine, const ProjectDescriptor& project)
        {
            if (!commandLine.IsValid())
            {
                IO::EPrintLn("Error: {}", commandLine.GetError());
                IO::Flush(IO::StandardDescriptor::kStderr);
                PrintHelp(commandLine);
                return 1;
            }

            if (commandLine.m_help)
            {
                PrintHelp(commandLine);
                return 0;
            }

            if (commandLine.m_version)
            {
                IO::PrintLn("Ferrum {}", FE_FERRUM_VERSION);
                return 0;
            }

            const Command* command = FindCommand(commandLine);
            if (command == nullptr)
            {
                PrintHelp(commandLine);
                return 0;
            }

            if (command->GetExtension<HelpOption>()->m_help)
            {
                PrintHelp(*command);
                return 0;
            }

            return command->Execute(project);
        }
    } // namespace


    Env::ApplicationInfo Command::GetApplicationInfo(const ProjectDescriptor&) const
    {
        Env::ApplicationInfo info;
        info.m_name = kEngineName;
        return info;
    }


    int32_t Command::Execute(const ProjectDescriptor&) const
    {
        PrintHelp(*this);
        return 0;
    }


    Env::ApplicationInfo RunCommand::GetApplicationInfo(const ProjectDescriptor& project) const
    {
        Env::ApplicationInfo info;
        info.m_name = project.m_settings.m_name.empty() ? kEngineName : project.m_settings.m_name.c_str();
        return info;
    }


    int32_t RunCommand::Execute(const ProjectDescriptor& project) const
    {
        if (project.m_createGame == nullptr)
        {
            IO::EPrintLn("Error: This executable has no game; run the ferrum executable of a project");
            return 1;
        }

        return RunApplication(*this, project, project.m_createGame);
    }


    CommandLine ParseCommandLine(std::pmr::memory_resource* allocator, const festd::span<const festd::string_view> arguments,
                                 const bool hasDefaultCommand)
    {
        if (!hasDefaultCommand || !NeedsDefaultCommand(arguments))
            return Cli::Parse<CommandLine>(allocator, arguments);

        auto* withCommand = Memory::AllocateArray<festd::string_view>(allocator, arguments.size() + 1);
        withCommand[0] = "run";
        for (uint32_t index = 0; index < arguments.size(); ++index)
            withCommand[index + 1] = arguments[index];

        return Cli::Parse<CommandLine>(allocator, festd::span<const festd::string_view>(withCommand, arguments.size() + 1));
    }


    void PrintHelp(const Cli::Command& command)
    {
        const festd::pmr::string help = Cli::BuildHelp(GetAllocator(), "ferrum", command);
        IO::Print("{}", help);
    }


    int32_t RunApplication(const Launch& command, const ProjectDescriptor& project, const CreateApplicationFunc create)
    {
        const LaunchOptions& options = *command.GetExtension<LaunchOptions>();
        GameFramework::ApplicationSettings settings;
        if (!ReadSettings(options, project, settings))
            return 1;

        uint32_t frameLimit = 0;
        if (options.m_frames && !ParseUInt(options.m_frames.Get(), frameLimit))
        {
            IO::EPrintLn("Error: Option '--frames' expects a frame count");
            return 1;
        }

        LaunchContext context{ command, project, settings };
        GameFramework::Application* application = create(context);
        if (application == nullptr)
            return 1;

        for (LaunchLayer* layer : GLaunchLayers)
            layer->Attach(*application, context);

        int32_t exitCode = 1;
        if (application->Initialize(settings))
        {
            // Smoke runs default to a few frames; --frames lets them settle, e.g. for the shadow statistics.
            const bool isSmoke = static_cast<bool>(options.m_smoke);
            exitCode = application->Run(isSmoke && frameLimit == 0 ? kSmokeFrameCount : frameLimit);
            if (isSmoke && exitCode == 0)
                ReportSmoke(*application, project);
        }

        application->Shutdown();
        for (LaunchLayer* layer : GLaunchLayers)
            layer->Detach(*application);

        Memory::DefaultDelete(application);
        return exitCode;
    }


    void AddLaunchLayer(LaunchLayer& layer)
    {
        GLaunchLayers.push_back(&layer);
    }


    void SetEmbeddedProjectFile(const festd::span<const std::byte> contents)
    {
        GEmbeddedProjectFile = contents;
    }


    int32_t Main(const int32_t argc, const char** argv, const ProjectDescriptor& descriptor)
    {
        CallLinkerAnchor_FerrumCli();

        // The environment exists before Env::Init, which takes the name and domains of the parsed command.
        const uint32_t argumentCount = argc > 1 ? static_cast<uint32_t>(argc - 1) : 0;
        auto* arguments = Memory::AllocateArray<festd::string_view>(GetAllocator(), argumentCount);
        for (uint32_t index = 0; index < argumentCount; ++index)
            arguments[index] = argv[index + 1];

        const festd::span<const festd::string_view> argumentSpan(arguments, argumentCount);
        const CommandLine commandLine = ParseCommandLine(GetAllocator(), argumentSpan, descriptor.m_createGame != nullptr);
        const Command* command = commandLine.IsValid() ? FindCommand(commandLine) : nullptr;

        // Applications are named in the project file, so it loads first.
        ProjectDescriptor project = descriptor;
        const Launch* launch = FindProjectLaunch(commandLine, project);
        if (launch != nullptr && !LoadProjectFile(*launch, project))
        {
            IO::Flush(IO::StandardDescriptor::kStderr);
            return 1;
        }

        Env::ApplicationInfo info;
        info.m_name = kEngineName;
        if (command != nullptr)
            info = command->GetApplicationInfo(project);

        Env::Init(info, argc, argv);

        int32_t exitCode = 0;
        Jobs::DispatchMainThread([&exitCode, &commandLine, &project] {
            exitCode = Execute(commandLine, project);
            IO::Flush(IO::StandardDescriptor::kStdout);
            IO::Flush(IO::StandardDescriptor::kStderr);
            Jobs::StopJobSystem();
        });

        Jobs::StartJobSystem();
        Env::Shutdown();
        return exitCode;
    }
} // namespace FE::FerrumCli
