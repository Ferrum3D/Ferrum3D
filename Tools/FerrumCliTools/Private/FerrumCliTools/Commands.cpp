#include <FerrumCli/Main.h>
#include <FerrumCliTools/Commands.h>
#include <FerrumCliTools/Reflection.gen.h>

#include <AssetBuilder/AssetDepot.h>
#include <AssetBuilder/AssetPipeline.h>
#include <AssetBuilder/AssetServer.h>
#include <AssetBuilder/Reflection.gen.h>
#include <AssetBuilder/ShaderProcessor.h>
#include <Core/Base/PlatformInclude.h>
#include <Core/IO/BaseIO.h>
#include <Core/IO/FileStream.h>
#include <Core/Strings/Encoding.h>
#include <Core/Threading/Thread.h>
#include <DevTools/DevClient.h>
#include <Editor/Application.h>

namespace FE::FerrumCli
{
    namespace
    {
        //! Interval between polls of a running asset server.
        constexpr uint32_t kServerPollMilliseconds = 50;

        std::atomic<bool> GStopRequested = false;


        BOOL WINAPI HandleConsoleControl(const DWORD controlType)
        {
            if (controlType != CTRL_C_EVENT && controlType != CTRL_BREAK_EVENT && controlType != CTRL_CLOSE_EVENT)
                return FALSE;

            GStopRequested.store(true);
            return TRUE;
        }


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


        bool ScanDepot(const Command& command, const Cli::Option& depot, const Cli::Option& sourceRoot, const Cli::Option& output,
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
            if (sourceRoot)
            {
                if (settings.m_depotDirectories.size() > 1)
                {
                    IO::EPrintLn("Error: Option '--source-root' cannot be used with several depots");
                    return false;
                }

                settings.m_sourceRoot = sourceRoot.Get();
            }

            return result.Scan(settings);
        }


        //! @brief Console and scripts of development game clients; the editor has its own.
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


        Env::ApplicationInfo GetEditorInfo(const ProjectDescriptor& project)
        {
            Env::ApplicationInfo info;
            info.m_name = project.m_editorName != nullptr ? project.m_editorName : "Ferrum Editor";
            info.m_domains = Env::DomainFlags::kRuntime | Env::DomainFlags::kEditor;
            return info;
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


        int32_t BuildAll(const Build& command)
        {
            if (command.m_asset)
            {
                IO::EPrintLn("Error: Options '--all' and '--asset' cannot be combined");
                return 1;
            }

            AssetBuilder::AssetDepot depot;
            if (!ScanDepot(command, command.m_depot, command.m_sourceRoot, command.m_output, depot))
                return 1;

            festd::vector<uint32_t> assets;
            depot.GetAllAssets(assets);
            const AssetBuilder::DepotBuildResult result =
                AssetBuilder::BuildDepotAssets(depot, festd::span{ assets.data(), assets.size() });

            IO::PrintLn("{} assets up to date or built, {} failed, {} skipped, {} products published",
                        result.m_succeededCount,
                        result.m_failedCount,
                        result.m_skippedCount,
                        result.m_publishedProducts.size());
            return result.IsSuccessful() ? 0 : 1;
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
            const IO::PathView sourcePath(m_asset.Get());
            outputPath = sourcePath.parent_directory();
            IO::Path outputName(sourcePath.stem());
            outputName.AsBaseString() += ".asset";
            outputPath /= outputName;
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
        if (m_all)
            return BuildAll(*this);

        if (!HasValue(m_asset))
        {
            IO::EPrintLn("Error: Option '--asset' is required");
            PrintHelp(*this);
            return 1;
        }

        if (!HasValue(m_output))
        {
            IO::EPrintLn("Error: Option '--output' is required");
            PrintHelp(*this);
            return 1;
        }

        AssetBuilder::BuildAssetSettings settings;
        settings.m_assetFile = IO::PathView(m_asset.Get());
        if (m_sourceRoot)
            settings.m_sourceRoot = m_sourceRoot.Get();

        settings.m_outputDirectory = m_output.Get();
        return AssetBuilder::BuildAsset(settings) ? 0 : 1;
    }


    int32_t Serve::Execute(const ProjectDescriptor&) const
    {
        AssetBuilder::AssetDepot depot;
        if (!ScanDepot(*this, m_depot, m_sourceRoot, m_output, depot))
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

        SetConsoleCtrlHandler(HandleConsoleControl, TRUE);
        while (!GStopRequested.load())
        {
            server.Poll();
            Threading::Sleep(kServerPollMilliseconds);
        }

        SetConsoleCtrlHandler(HandleConsoleControl, FALSE);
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
        const Str::Utf8ToUtf16 widePipeName{ pipeName.data(), pipeName.size() };
        const HANDLE pipe = CreateFileW(widePipeName.ToWideString(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE)
        {
            IO::EPrintLn("Error: No asset server is building into '{}'", m_output.Get());
            return 1;
        }

        // The server closes the pipe when it stops.
        char buffer[4096];
        DWORD bytesRead = 0;
        while (ReadFile(pipe, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0)
        {
            IO::Print("{}", festd::string_view{ buffer, bytesRead });
            IO::Flush(IO::StandardDescriptor::kStdout);
        }

        CloseHandle(pipe);
        return 0;
    }


    int32_t BuildShaderCache::Execute(const ProjectDescriptor&) const
    {
        AssetBuilder::AssetDepot depot;
        if (!ScanDepot(*this, m_depot, m_sourceRoot, m_output, depot))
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


    void LinkTools()
    {
        CallLinkerAnchor_FerrumCliTools();
        CallLinkerAnchor_AssetBuilder();

        static DevClientLayer layer;
        AddLaunchLayer(layer);
    }
} // namespace FE::FerrumCli
