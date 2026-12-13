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
#include <Core/Logging/Logger.h>
#include <Core/Strings/Encoding.h>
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
        //! Directory of MCP instance files, relative to the executable, which the editor and `ferrum mcp` share.
        constexpr festd::string_view kMcpInstanceDirectory = ".ferrum/instances";
        constexpr uint32_t kMcpLaunchPollMilliseconds = 250;
        //! Three minutes, for a first launch that compiles shaders.
        constexpr uint32_t kMcpLaunchAttempts = 720;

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


        //! @brief Serves MCP from editors launched with --mcp.
        struct EditorMcpLayer final : public LaunchLayer
        {
            void Attach(GameFramework::Application& application, const LaunchContext& context) override
            {
                const EditorOptions* options = context.m_command.GetExtension<EditorOptions>();
                auto* editor = Rtti::Cast<Editor::Application*>(&application);
                if (options == nullptr || !options->m_mcp || editor == nullptr)
                    return;

                editor->EnableMcp(IO::Directory::GetExecutableDirectory() / kMcpInstanceDirectory,
                                  context.m_project.m_settingsFile);
            }

            void Detach(GameFramework::Application&) override {}
        };


        struct McpInstance final
        {
            festd::string m_pipeName;
            festd::string m_token;
            uint32_t m_processID = 0;
        };


        //! Paths are compared normalized and absolute; Windows paths ignore case.
        [[nodiscard]] bool IsSamePath(const festd::string_view lhs, const festd::string_view rhs)
        {
            if (lhs.size() != rhs.size())
                return false;

            for (uint32_t index = 0; index < lhs.size(); ++index)
            {
                if (ASCII::ToLower(lhs.byte_at(index)) != ASCII::ToLower(rhs.byte_at(index)))
                    return false;
            }

            return true;
        }


        [[nodiscard]] bool IsProcessRunning(const uint32_t processID)
        {
            const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, processID);
            if (process == nullptr)
                return false;

            const bool isRunning = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
            CloseHandle(process);
            return isRunning;
        }


        //! @brief The instance file of a running editor of a project, or of a process; removes the files of exited processes.
        bool FindMcpInstance(const IO::Path& directory, const festd::string_view projectFile, const uint32_t processID,
                             McpInstance& result)
        {
            const IO::Path pattern = directory / "*.json";
            const Str::Utf8ToUtf16 widePattern{ pattern.data(), pattern.size() };
            WIN32_FIND_DATAW entry;
            const HANDLE search = FindFirstFileW(widePattern.ToWideString(), &entry);
            if (search == INVALID_HANDLE_VALUE)
                return false;

            bool isFound = false;
            do
            {
                const Str::Utf16ToUtf8 name{ entry.cFileName };
                const IO::Path file = directory / festd::string_view{ name.data(), name.size() };
                McpInstance instance;
                Commands::McpInstanceInfo info;
                if (!Commands::McpServer::ReadInstanceFile(file, info))
                    continue;

                if (!IsProcessRunning(info.m_processID))
                {
                    IO::File::Delete(file);
                    continue;
                }

                const bool isOtherProcess = processID != 0 && info.m_processID != processID;
                if (isOtherProcess || !IsSamePath(festd::string_view{ info.m_projectFile }, projectFile))
                    continue;

                instance.m_pipeName = std::move(info.m_pipeName);
                instance.m_token = std::move(info.m_token);
                instance.m_processID = info.m_processID;

                result = std::move(instance);
                isFound = true;
            }
            while (!isFound && FindNextFileW(search, &entry));

            FindClose(search);
            return isFound;
        }


        //! @brief Start `ferrum editor --mcp` in a console of its own and wait for its instance file.
        bool LaunchMcpEditor(const IO::Path& instanceDirectory, const IO::Path& projectFile, McpInstance& result)
        {
            wchar_t executable[MAX_PATH];
            if (GetModuleFileNameW(nullptr, executable, MAX_PATH) == 0)
                return false;

            const Str::Utf8ToUtf16 wideProjectFile{ projectFile.data(), projectFile.size() };
            wchar_t commandLine[2 * MAX_PATH + 64];
            const int32_t length = _snwprintf_s(commandLine,
                                                _TRUNCATE,
                                                L"\"%s\" editor --mcp --project \"%s\"",
                                                executable,
                                                wideProjectFile.ToWideString());
            if (length < 0)
            {
                IO::EPrintLn("Error: The path of the project file is too long");
                return false;
            }

            // A console of its own keeps the editor's log out of this process's standard output, which carries the protocol.
            STARTUPINFOW startup = {};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESHOWWINDOW;
            startup.wShowWindow = SW_SHOWMINNOACTIVE;
            PROCESS_INFORMATION process = {};
            const BOOL isCreated = CreateProcessW(nullptr,
                                                  commandLine,
                                                  nullptr,
                                                  nullptr,
                                                  FALSE,
                                                  CREATE_NEW_CONSOLE,
                                                  nullptr,
                                                  nullptr,
                                                  &startup,
                                                  &process);
            if (!isCreated)
            {
                IO::EPrintLn("Error: Cannot start the editor ({})", GetLastError());
                return false;
            }

            CloseHandle(process.hThread);
            const uint32_t processID = process.dwProcessId;
            bool isFound = false;
            for (uint32_t attempt = 0; attempt < kMcpLaunchAttempts && !isFound; ++attempt)
            {
                if (WaitForSingleObject(process.hProcess, kMcpLaunchPollMilliseconds) != WAIT_TIMEOUT)
                {
                    IO::EPrintLn("Error: The editor exited before it served MCP");
                    break;
                }

                isFound = FindMcpInstance(instanceDirectory, projectFile, processID, result);
            }

            CloseHandle(process.hProcess);
            if (!isFound)
                IO::EPrintLn("Error: The editor did not serve MCP in time");

            return isFound;
        }


        bool WritePipe(const HANDLE pipe, const HANDLE event, const void* data, const DWORD size)
        {
            OVERLAPPED write = {};
            write.hEvent = event;
            ResetEvent(event);
            DWORD written = 0;
            const bool isStarted = WriteFile(pipe, data, size, nullptr, &write) || GetLastError() == ERROR_IO_PENDING;
            return isStarted && GetOverlappedResult(pipe, &write, &written, TRUE) && written == size;
        }


        struct McpInputForwarder final
        {
            HANDLE m_pipe = nullptr;
            HANDLE m_doneEvent = nullptr;

            static DWORD WINAPI Run(void* parameter)
            {
                auto& forwarder = *static_cast<McpInputForwarder*>(parameter);
                const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
                const HANDLE writeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                char buffer[4096];
                DWORD byteCount = 0;
                while (ReadFile(input, buffer, sizeof(buffer), &byteCount, nullptr) && byteCount > 0)
                {
                    if (!WritePipe(forwarder.m_pipe, writeEvent, buffer, byteCount))
                        break;
                }

                CloseHandle(writeEvent);
                SetEvent(forwarder.m_doneEvent);
                return 0;
            }
        };


        //! @brief Forward standard input to the pipe and the pipe to standard output until either side closes.
        int32_t BridgeMcp(const McpInstance& instance)
        {
            const Str::Utf8ToUtf16 pipeName{ instance.m_pipeName.data(), instance.m_pipeName.size() };
            const HANDLE pipe = CreateFileW(pipeName.ToWideString(),
                                            GENERIC_READ | GENERIC_WRITE,
                                            0,
                                            nullptr,
                                            OPEN_EXISTING,
                                            FILE_FLAG_OVERLAPPED,
                                            nullptr);
            if (pipe == INVALID_HANDLE_VALUE)
            {
                const bool isBusy = GetLastError() == ERROR_PIPE_BUSY;
                IO::EPrintLn("Error: {}",
                             isBusy ? "Another MCP client is connected to the editor" : "Cannot connect to the editor");
                return 1;
            }

            const HANDLE readEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            const HANDLE writeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            const HANDLE doneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            const festd::string token = Fmt::Format("{}\n", instance.m_token);
            if (!WritePipe(pipe, writeEvent, token.data(), token.size()))
            {
                IO::EPrintLn("Error: Cannot connect to the editor");
                return 1;
            }

            McpInputForwarder forwarder{ pipe, doneEvent };
            const HANDLE inputThread = CreateThread(nullptr, 0, &McpInputForwarder::Run, &forwarder, 0, nullptr);
            const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
            char buffer[4096];
            while (true)
            {
                OVERLAPPED read = {};
                read.hEvent = readEvent;
                ResetEvent(readEvent);
                if (!ReadFile(pipe, buffer, sizeof(buffer), nullptr, &read) && GetLastError() != ERROR_IO_PENDING)
                    break;

                const HANDLE waits[] = { readEvent, doneEvent };
                if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0)
                {
                    CancelIoEx(pipe, &read);
                    break;
                }

                DWORD byteCount = 0;
                if (!GetOverlappedResult(pipe, &read, &byteCount, FALSE) || byteCount == 0)
                    break;

                DWORD written = 0;
                if (!WriteFile(output, buffer, byteCount, &written, nullptr) || written != byteCount)
                    break;
            }

            // The input thread may block reading standard input; the process exits after this returns anyway.
            CancelSynchronousIo(inputThread);
            WaitForSingleObject(inputThread, 1000);
            CloseHandle(inputThread);
            CloseHandle(pipe);
            CloseHandle(readEvent);
            CloseHandle(writeEvent);
            CloseHandle(doneEvent);
            return 0;
        }


        Env::ApplicationInfo GetEditorInfo(const ProjectDescriptor& project)
        {
            // The environment keeps the name until the process exits.
            static festd::fixed_string editorName;
            editorName = "Ferrum Editor";
            if (!project.m_settings.m_name.empty())
                editorName = Fmt::FixedFormat("{} Editor", festd::string_view{ project.m_settings.m_name });

            Env::ApplicationInfo info;
            info.m_name = editorName.c_str();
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


        //! @brief The index of the asset defined by a file in the depots.
        bool FindDepotAsset(const AssetBuilder::AssetDepot& depot, const festd::string_view assetFile, uint32_t& result)
        {
            const IO::Path path = IO::NormalizePath(IO::GetAbsolutePath(assetFile));
            festd::vector<uint32_t> assets;
            if (depot.IsDefinitionPath(festd::string_view{ path.data(), path.size() }))
                depot.FindAffectedAssets(festd::span{ &path, 1 }, assets);

            for (const uint32_t asset : assets)
            {
                const IO::Path& definition = depot.GetAssets()[asset].m_assetFile;
                if (IsSamePath(festd::string_view{ definition.data(), definition.size() },
                               festd::string_view{ path.data(), path.size() }))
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
            const IO::PathView sourcePath(m_asset.Get());
            outputPath = sourcePath.parent_directory();
            IO::Path outputName(sourcePath.stem());
            outputName.append(".asset");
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

        // Editors of other projects can share the instance directory, so the project file identifies the editor.
        const IO::Path projectFile = IO::NormalizePath(IO::GetAbsolutePath(m_project.Get()));
        const IO::Path instanceDirectory = IO::Directory::GetExecutableDirectory() / kMcpInstanceDirectory;
        McpInstance instance;
        if (!FindMcpInstance(instanceDirectory, projectFile, 0, instance))
        {
            if (!m_launch)
            {
                IO::EPrintLn("Error: No editor of this project serves MCP; start `ferrum editor --mcp` or pass --launch");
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


    void LinkTools()
    {
        CallLinkerAnchor_FerrumCliTools();
        CallLinkerAnchor_AssetBuilder();

        static DevClientLayer devClientLayer;
        static EditorMcpLayer mcpLayer;
        AddLaunchLayer(devClientLayer);
        AddLaunchLayer(mcpLayer);
    }
} // namespace FE::FerrumCli
