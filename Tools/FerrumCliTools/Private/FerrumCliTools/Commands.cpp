#include <FerrumCli/Main.h>
#include <FerrumCliTools/Commands.h>
#include <FerrumCliTools/Reflection.gen.h>

#include <AssetBuilder/AssetDepot.h>
#include <AssetBuilder/AssetPipeline.h>
#include <AssetBuilder/AssetServer.h>
#include <AssetBuilder/Reflection.gen.h>
#include <AssetBuilder/ShaderProcessor.h>
#include <Core/Env/Interrupt.h>
#include <Core/Env/Process.h>
#include <Core/IO/BaseIO.h>
#include <Core/IO/FileStream.h>
#include <Core/IO/Pipe.h>
#include <Core/Logging/Logger.h>
#include <Core/Threading/Thread.h>
#include <DevTools/DevClient.h>
#include <DevTools/McpServer.h>
#include <Editor/Application.h>

namespace FE::FerrumCli
{
    namespace
    {
        //! Interval between polls of a running asset server.
        constexpr uint32_t kServerPollMilliseconds = 50;
        //! A serving asset server accepts status clients when it polls.
        constexpr uint32_t kStatusConnectMilliseconds = 1000;
        //! Directory of MCP instance files, relative to the executable, which games, editors and `ferrum mcp` share.
        constexpr festd::string_view kMcpInstanceDirectory = ".ferrum/instances";
        constexpr uint32_t kMcpLaunchPollMilliseconds = 250;
        //! Three minutes, for a first launch that compiles shaders.
        constexpr uint32_t kMcpLaunchAttempts = 720;


        void ParseDepotList(const festd::string_view list, festd::vector<IO::Path>& directories)
        {
            uint32_t start = 0;
            for (uint32_t index = 0; index <= list.size(); ++index)
            {
                if (index < list.size() && list.byte_at(index) != ';')
                    continue;

                if (index > start)
                    directories.push_back(IO::Path{ list.substr_ascii(start, index - start) });

                start = index + 1;
            }
        }


        [[nodiscard]] bool HasValue(const Cli::Option& option)
        {
            return option && !option.Get().empty();
        }


        bool ScanDepot(const Command& command, const Cli::Option& depot, const Cli::Option& output,
                       AssetBuilder::AssetDepot& result)
        {
            if (!HasValue(depot))
            {
                IO::EPrintLn("Error: Option '--depot' is required");
                PrintHelp(command);
                return false;
            }

            if (!HasValue(output))
            {
                IO::EPrintLn("Error: Option '--output' is required");
                PrintHelp(command);
                return false;
            }

            AssetBuilder::DepotSettings settings;
            ParseDepotList(depot.Get(), settings.m_depotDirectories);
            settings.m_outputDirectory = output.Get();
            return result.Scan(settings);
        }


        [[nodiscard]] IO::Path GetMcpInstanceDirectory()
        {
            return IO::Directory::GetExecutableDirectory() / kMcpInstanceDirectory;
        }


        //! @brief Console, scripts, the Rendering window and MCP of development game clients; the editor has its own.
        struct DevClientLayer final : public LaunchLayer
        {
            void Attach(GameFramework::Application& application, const LaunchContext& context) override
            {
                if (context.m_command.RTTI_GetDynamicType().m_id != Rtti::GetTypeID<RunCommand>())
                    return;

                const IO::Path assets = IO::GetAbsolutePath(context.m_settings.m_assetDirectory);
                const Scripting::ModuleAlias aliases[] = { { "project", assets } };
                Commands::ScriptHostDesc desc;
                desc.m_aliases = aliases;
                m_client = festd::make_unique<Commands::DevClientExtension>(desc);
                application.AddExtension(*m_client);

                if (!context.m_command.GetExtension<DevLaunchOptions>()->m_mcp)
                    return;

                Commands::McpServerDesc mcpDesc;
                mcpDesc.m_instanceDirectory = GetMcpInstanceDirectory();
                mcpDesc.m_projectFile = context.m_project.m_settingsFile;
                festd::string error;
                if (!m_client->StartMcp(mcpDesc, error))
                    Logger::LogError("MCP: {}", error);
            }

            void Detach(GameFramework::Application& application) override
            {
                if (!m_client)
                    return;

                application.RemoveExtension(*m_client);
                m_client.reset();
            }

            festd::unique_ptr<Commands::DevClientExtension> m_client;
        };


        //! @brief Serves MCP from editors launched with --mcp.
        struct EditorMcpLayer final : public LaunchLayer
        {
            void Attach(GameFramework::Application& application, const LaunchContext& context) override
            {
                auto* editor = Rtti::Cast<Editor::Application*>(&application);
                if (editor == nullptr || !context.m_command.GetExtension<DevLaunchOptions>()->m_mcp)
                    return;

                editor->EnableMcp(GetMcpInstanceDirectory(), context.m_project.m_settingsFile);
            }

            void Detach(GameFramework::Application&) override {}
        };


        struct McpInstance final
        {
            festd::string m_pipeName;
            festd::string m_token;
            Env::ProcessID m_processID = 0;
        };


        struct McpInstanceSearch final
        {
            festd::string_view m_projectFile;
            Env::ProcessID m_processID = 0;
            McpInstance& m_result;
            bool m_isFound = false;
        };


        //! @brief Take the instance file if it belongs to the search; returns false to stop at a match.
        bool CheckMcpInstanceFile(const IO::DirectoryEntry& entry, McpInstanceSearch& search)
        {
            if (Bit::AnySet(entry.m_attributes, IO::FileAttributeFlags::kDirectory))
                return true;

            const IO::Path file{ entry.m_path };
            Commands::McpInstanceInfo info;
            if (!Commands::McpServer::ReadInstanceFile(file, info))
                return true;

            if (!Env::IsProcessRunning(info.m_processID))
            {
                IO::File::Delete(file);
                return true;
            }

            const bool isOtherProcess = search.m_processID != 0 && info.m_processID != search.m_processID;
            if (isOtherProcess || !IO::IsSamePath(festd::string_view{ info.m_projectFile }, search.m_projectFile))
                return true;

            search.m_result.m_pipeName = std::move(info.m_pipeName);
            search.m_result.m_token = std::move(info.m_token);
            search.m_result.m_processID = info.m_processID;
            search.m_isFound = true;
            return false;
        }


        //! @brief The instance file of a running game or editor of a project, or of a process; removes the files of exited
        //! processes.
        bool FindMcpInstance(const IO::Path& directory, const festd::string_view projectFile, const Env::ProcessID processID,
                             McpInstance& result)
        {
            McpInstanceSearch search{ projectFile, processID, result };
            IO::Directory::Traverse(directory, "*.json", [&search](const IO::DirectoryEntry& entry) {
                return CheckMcpInstanceFile(entry, search);
            });

            return search.m_isFound;
        }


        //! @brief Start `ferrum editor --mcp` in a console of its own and wait for its instance file.
        bool LaunchMcpEditor(const IO::Path& instanceDirectory, const IO::Path& projectFile, McpInstance& result)
        {
            const IO::Path executable = Env::GetExecutablePath();
            const festd::string_view arguments[] = { "editor", "--mcp", "--project", projectFile };

            // A console of its own keeps the editor's log out of this process's standard output, which carries the protocol.
            Env::ProcessDesc desc;
            desc.m_executable = executable;
            desc.m_arguments = arguments;
            desc.m_streams = Env::ProcessStreams::kNewConsole;

            Env::Process process;
            const IO::ResultCode spawnResult = Env::Process::Spawn(desc, process);
            if (spawnResult != IO::ResultCode::kSuccess)
            {
                IO::EPrintLn("Error: Cannot start the editor ({})", IO::GetResultDesc(spawnResult));
                return false;
            }

            bool isFound = false;
            for (uint32_t attempt = 0; attempt < kMcpLaunchAttempts && !isFound; ++attempt)
            {
                if (process.Wait(kMcpLaunchPollMilliseconds))
                {
                    IO::EPrintLn("Error: The editor exited before it served MCP");
                    break;
                }

                isFound = FindMcpInstance(instanceDirectory, projectFile, process.GetID(), result);
            }

            if (!isFound)
                IO::EPrintLn("Error: The editor did not serve MCP in time");

            return isFound;
        }


        //! @brief Copy a stream until it ends, either side fails or a pipe shuts down.
        void CopyPipe(IO::Pipe& source, IO::Pipe& destination)
        {
            char buffer[4096];
            while (true)
            {
                size_t byteCount = 0;
                if (source.Read(buffer, sizeof(buffer), byteCount) != IO::ResultCode::kSuccess || byteCount == 0)
                    return;

                if (destination.Write(buffer, byteCount) != IO::ResultCode::kSuccess)
                    return;
            }
        }


        //! @brief Forward standard input to the pipe and the pipe to standard output until either side closes.
        int32_t BridgeMcp(const McpInstance& instance)
        {
            IO::Pipe pipe;
            const IO::ResultCode connectResult = IO::Pipe::Connect(instance.m_pipeName, IO::OpenMode::kReadWrite, pipe);
            if (connectResult != IO::ResultCode::kSuccess)
            {
                const bool isBusy = connectResult == IO::ResultCode::kBusy;
                IO::EPrintLn("Error: {}",
                             isBusy ? "Another MCP client is connected to the editor" : "Cannot connect to the editor");
                return 1;
            }

            const festd::string token = Fmt::Format("{}\n", instance.m_token);
            if (pipe.Write(token.data(), token.size()) != IO::ResultCode::kSuccess)
            {
                IO::EPrintLn("Error: Cannot connect to the editor");
                return 1;
            }

            IO::Pipe input = IO::Pipe::OpenStandard(IO::StandardDescriptor::kStdin);
            IO::Pipe output = IO::Pipe::OpenStandard(IO::StandardDescriptor::kStdout);
            if (!input.IsOpen() || !output.IsOpen())
            {
                IO::EPrintLn("Error: The standard streams are not available");
                return 1;
            }

            // Whichever side ends first shuts the other down; the thread joins when it goes out of scope.
            Threading::Thread inputThread{ "MCP input", [&input, &pipe] {
                                              CopyPipe(input, pipe);
                                              pipe.Shutdown();
                                          } };

            CopyPipe(pipe, output);
            input.Shutdown();
            pipe.Shutdown();
            return 0;
        }


        Env::ApplicationInfo GetEditorInfo(const ProjectDescriptor& project)
        {
            // The environment keeps the name until the process exits.
            static festd::fixed_string editorName;
            editorName = "Ferrum Editor";
            if (!project.m_settings.m_name.empty())
                editorName = Fmt::FixedFormat("{} Editor", project.m_settings.m_name);

            Env::ApplicationInfo info;
            info.m_name = editorName.c_str();
            info.m_domains = Env::DomainFlags::kRuntime | Env::DomainFlags::kEditor;
            return info;
        }


        GameFramework::Application* CreateDefaultEditor(LaunchContext&)
        {
            return Memory::DefaultNew<Editor::Application>();
        }


        GameFramework::Application* CreateScriptEditor(LaunchContext& context)
        {
            GameFramework::Application* application = context.m_project.m_createEditor(context);
            if (application == nullptr)
                return nullptr;

            const auto& command = static_cast<const ScriptRunCommand&>(context.m_command);
            Rtti::AssertCast<Editor::Application*>(application)->SetStartupScript(command.m_file.Get(), !command.m_keepOpen);
            return application;
        }


        //! @brief The index of the asset defined by a file in the depots.
        bool FindDepotAsset(const AssetBuilder::AssetDepot& depot, const festd::string_view assetFile, uint32_t& result)
        {
            const IO::Path path = IO::GetAbsolutePath(assetFile);
            festd::vector<uint32_t> assets;
            if (depot.IsDefinitionPath(path))
                depot.FindAffectedAssets(festd::span{ &path, 1 }, assets);

            for (const uint32_t asset : assets)
            {
                const IO::Path& definition = depot.GetAssets()[asset].m_assetFile;
                if (IO::IsSamePath(definition, path))
                {
                    result = asset;
                    return true;
                }
            }

            IO::EPrintLn("Error: '{}' is not an asset file of the depots", assetFile);
            return false;
        }
    } // namespace


    Env::ApplicationInfo EditorCommand::GetApplicationInfo(const ProjectDescriptor& project) const
    {
        return GetEditorInfo(project);
    }


    int32_t EditorCommand::Execute(const ProjectDescriptor& project) const
    {
        if (project.m_createEditor == nullptr)
        {
            IO::EPrintLn("Error: This executable has no editor; run the ferrum executable of a project");
            return 1;
        }

        return RunApplication(*this, project, project.m_createEditor);
    }


    int32_t Import::Execute(const ProjectDescriptor&) const
    {
        const bool hasSourceAsset = HasValue(m_asset);
        const bool hasAssetType = HasValue(m_assetType);
        if (hasSourceAsset == hasAssetType)
        {
            IO::EPrintLn("Error: Specify exactly one of '--asset' or '--asset-type'");
            PrintHelp(*this);
            return 1;
        }

        IO::Path outputPath;
        if (m_output)
        {
            outputPath = m_output.Get();
        }
        else if (hasSourceAsset)
        {
            outputPath = m_asset.Get();
            outputPath.replace_extension(".asset");
        }
        else
        {
            IO::EPrintLn("Error: Option '--output' is required with '--asset-type'");
            PrintHelp(*this);
            return 1;
        }

        AssetBuilder::ImportAssetSettings settings;
        if (hasSourceAsset)
        {
            settings.m_inputFile = m_asset.Get();
        }
        else
        {
            const festd::string_view assetType = m_assetType.Get();
            settings.m_assetTypeId = Rtti::TypeID(festd::ascii_view{ assetType.data(), assetType.size() });
            if (!settings.m_assetTypeId.IsValid())
            {
                IO::EPrintLn("Error: Option '--asset-type' must be a valid, nonzero UUID");
                return 1;
            }
        }

        settings.m_outputFile = outputPath;
        return AssetBuilder::ImportAsset(settings) ? 0 : 1;
    }


    int32_t Build::Execute(const ProjectDescriptor&) const
    {
        if (static_cast<bool>(m_all) == HasValue(m_asset))
        {
            IO::EPrintLn("Error: Specify exactly one of '--all' or '--asset'");
            PrintHelp(*this);
            return 1;
        }

        AssetBuilder::AssetDepot depot;
        if (!ScanDepot(*this, m_depot, m_output, depot))
            return 1;

        festd::vector<uint32_t> assets;
        if (m_all)
        {
            depot.GetAllAssets(assets);
        }
        else
        {
            uint32_t asset = 0;
            if (!FindDepotAsset(depot, m_asset.Get(), asset))
                return 1;

            assets.push_back(asset);
        }

        const AssetBuilder::DepotBuildResult result =
            AssetBuilder::BuildDepotAssets(depot, festd::span{ assets.data(), assets.size() });

        IO::PrintLn("{} assets up to date or built, {} failed, {} skipped, {} products published",
                    result.m_succeededCount,
                    result.m_failedCount,
                    result.m_skippedCount,
                    result.m_publishedProducts.size());
        return result.IsSuccessful() ? 0 : 1;
    }


    int32_t Serve::Execute(const ProjectDescriptor&) const
    {
        AssetBuilder::AssetDepot depot;
        if (!ScanDepot(*this, m_depot, m_output, depot))
            return 1;

        AssetBuilder::AssetServerSettings settings;
        settings.m_depot = depot.GetSettings();
        settings.m_fullScan = static_cast<bool>(m_fullScan);
        settings.m_useChangeJournal = !m_noJournal;

        AssetBuilder::AssetServer server{ settings };
        if (!server.Start())
            return 1;

        IO::PrintLn("Serving {} assets ({}); press Ctrl+C to stop",
                    server.GetDepot().GetAssets().size(),
                    server.IsUsingChangeJournal() ? "change journal" : "directory watchers");
        IO::Flush(IO::StandardDescriptor::kStdout);

        const Env::InterruptScope interruptScope;
        while (!Env::InterruptScope::IsRequested())
        {
            server.Poll();
            Threading::Sleep(kServerPollMilliseconds);
        }

        return 0;
    }


    int32_t Status::Execute(const ProjectDescriptor&) const
    {
        if (!HasValue(m_output))
        {
            IO::EPrintLn("Error: Option '--output' is required");
            PrintHelp(*this);
            return 1;
        }

        const festd::string pipeName = AssetBuilder::GetAssetServerPipeName(IO::Path{ m_output.Get() });
        IO::Pipe pipe;
        if (IO::Pipe::Connect(pipeName, IO::OpenMode::kReadOnly, pipe, kStatusConnectMilliseconds) != IO::ResultCode::kSuccess)
        {
            IO::EPrintLn("Error: No asset server is building into '{}'", m_output.Get());
            return 1;
        }

        // The server closes the pipe when it stops.
        char buffer[4096];
        size_t bytesRead = 0;
        while (pipe.Read(buffer, sizeof(buffer), bytesRead) == IO::ResultCode::kSuccess && bytesRead > 0)
        {
            IO::Print("{}", festd::string_view{ buffer, static_cast<uint32_t>(bytesRead) });
            IO::Flush(IO::StandardDescriptor::kStdout);
        }

        return 0;
    }


    int32_t BuildShaderCache::Execute(const ProjectDescriptor&) const
    {
        AssetBuilder::AssetDepot depot;
        if (!ScanDepot(*this, m_depot, m_output, depot))
            return 1;

        const auto config =
            m_debug ? Graphics::Core::ShaderCompilerConfig::kDebug : Graphics::Core::ShaderCompilerConfig::kOptimized;
        return AssetBuilder::BuildShaderCache(depot, config) ? 0 : 1;
    }


    Env::ApplicationInfo ScriptRunCommand::GetApplicationInfo(const ProjectDescriptor& project) const
    {
        return GetEditorInfo(project);
    }


    int32_t ScriptRunCommand::Execute(const ProjectDescriptor& project) const
    {
        if (!HasValue(m_file))
        {
            IO::EPrintLn("Error: Option '--file' is required");
            PrintHelp(*this);
            return 1;
        }

        if (project.m_createEditor == nullptr)
        {
            IO::EPrintLn("Error: Scripts run in the editor; run the ferrum executable of a project");
            return 1;
        }

        return RunApplication(*this, project, &CreateScriptEditor);
    }


    int32_t ScriptApiCommand::Execute(const ProjectDescriptor&) const
    {
        if (!HasValue(m_output))
        {
            IO::EPrintLn("Error: Option '--output' is required");
            PrintHelp(*this);
            return 1;
        }

        // The registry holds the commands of every module whose reflection anchor the entry point called.
        Commands::CommandHost host;
        festd::string declarations;
        Commands::ScriptHost::WriteDeclarations(host.GetRegistry(), declarations);

        const IO::Path directory{ m_output.Get() };
        IO::Directory::Create(directory);
        const IO::Path path = directory / "ferrum.d.luau";
        auto file = IO::FileStream::Open(path, IO::OpenMode::kCreate);
        if (!file || (*file)->WriteFromBuffer(declarations.data(), declarations.size()) != declarations.size())
        {
            IO::EPrintLn("Error: Cannot write '{}'", Fmt::Format("{}", path));
            return 1;
        }

        IO::PrintLn("Wrote {}", Fmt::Format("{}", path));
        return 0;
    }


    int32_t McpCommand::Execute(const ProjectDescriptor& project) const
    {
        // Standard output carries the protocol.
        Logger::SetConsoleStream(IO::StandardDescriptor::kStderr);

        if (!HasValue(m_project))
        {
            IO::EPrintLn("Error: Option '--project' is required");
            PrintHelp(*this);
            return 1;
        }

        // Applications of other projects can share the instance directory, so the project file identifies the application.
        const IO::Path projectFile = IO::GetAbsolutePath(m_project.Get());
        const IO::Path instanceDirectory = GetMcpInstanceDirectory();
        McpInstance instance;
        if (!FindMcpInstance(instanceDirectory, projectFile, 0, instance))
        {
            if (!m_launch)
            {
                IO::EPrintLn("Error: Nothing of this project serves MCP; start `ferrum --mcp` or `ferrum editor --mcp`, or pass "
                             "--launch");
                return 1;
            }

            if (project.m_createEditor == nullptr)
            {
                IO::EPrintLn("Error: This executable has no editor; run the ferrum executable of a project");
                return 1;
            }

            if (!LaunchMcpEditor(instanceDirectory, projectFile, instance))
                return 1;
        }

        return BridgeMcp(instance);
    }


    void LinkTools(ProjectDescriptor& project)
    {
        CallLinkerAnchor_FerrumCliTools();
        CallLinkerAnchor_AssetBuilder();

        if (project.m_createEditor == nullptr)
            project.m_createEditor = &CreateDefaultEditor;

        static DevClientLayer devClientLayer;
        static EditorMcpLayer mcpLayer;
        AddLaunchLayer(devClientLayer);
        AddLaunchLayer(mcpLayer);
    }
} // namespace FE::FerrumCli
