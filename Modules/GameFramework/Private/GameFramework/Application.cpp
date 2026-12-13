#include <Core/Env/EngineRoot.h>
#include <Core/IO/Artifact.h>
#include <Core/IO/AssetManager.h>
#include <Core/Reflection.gen.h>
#include <Core/Threading/Thread.h>
#include <Core/Time/BaseTime.h>
#include <Framework/Entities/WorldTimeService.h>
#include <Framework/Input/WorldInputService.h>
#include <Framework/Reflection.gen.h>
#include <Framework/UI/FontAsset.h>
#include <Framework/UI/Theme.h>
#include <GameFramework/Application.h>
#include <GameFramework/Reflection.gen.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <GameFramework/Services/WorldPhysicsService.h>
#include <GameFramework/Services/WorldStreamingService.h>
#include <GameFramework/Systems/CameraSystem.h>
#include <GameFramework/Systems/MeshSystem.h>
#include <GameFramework/Systems/TransformationSystem.h>
#include <Graphics/Assets/MaterialAssets.h>
#include <Graphics/Assets/ShaderAssets.h>
#include <Graphics/Assets/Streamers.h>
#include <Graphics/Core/Device.h>
#include <Graphics/Core/DeviceFactory.h>
#include <Graphics/Core/PipelineFactory.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Core/Reflection.gen.h>
#include <Graphics/Core/ResourcePool.h>
#include <Graphics/Core/ShaderSourceDirectory.h>
#include <Graphics/Core/Viewport.h>
#include <Graphics/Features/ImGui/ImGuiRenderer.h>
#include <Graphics/Materials/MaterialInstance.h>
#include <Graphics/Reflection.gen.h>
#include <Graphics/Renderer.h>
#include <Graphics/Scene/View.h>

namespace FE::GameFramework
{
    using namespace Graphics;

    namespace
    {
        //! Shader package of the GameFramework module.
        const IO::AssetID kGameFrameworkShaderPackageId{ "54E07397-A31B-4CE7-8CA5-B41778F14817" };

        //! UI fonts of the GameFramework depot, indexed by UI::Font, followed by the icons merged into every font.
        const IO::AssetID kFontAssetIds[] = {
            IO::AssetID{ "2170D6B7-A8C3-41E6-A386-F7B6E0DE3107" }, // Inter Regular
            IO::AssetID{ "DCA5A732-1208-4B18-83FC-6333B766877C" }, // Inter SemiBold
            IO::AssetID{ "D3B141F5-49C0-4923-B1E6-009BAFB4083D" }, // JetBrains Mono Regular
            IO::AssetID{ "5A76C0A7-A914-4079-8C39-7B13168E841A" }, // Symbols Nerd Font Mono
        };

        constexpr uint32_t kIconFontIndex = festd::to_underlying(UI::Font::kCount);
        static_assert(std::size(kFontAssetIds) == kIconFontIndex + 1);


        [[nodiscard]] bool IsLoading(const festd::span<const IO::AssetRequest> requests)
        {
            for (const IO::AssetRequest& request : requests)
            {
                if (request.IsValid() && !request.IsCompleted())
                    return true;
            }

            return false;
        }
    } // namespace


    Application::Application()
    {
        // Retain the generated reflection needed to construct asset-selected systems and services.
        CallLinkerAnchor_Core();
        CallLinkerAnchor_Framework();
        CallLinkerAnchor_GraphicsCore();
        CallLinkerAnchor_Graphics();
        CallLinkerAnchor_GameFramework();

        Framework::Core::PlatformApplication::Init();
    }


    Application::~Application()
    {
        FE_Assert(!m_device, "Call Shutdown while the job system is running");

        m_imgui.reset();
        m_mainWindow.Reset();
        m_platformApplication.Reset();
        Framework::Core::PlatformApplication::Shutdown();
    }


    bool Application::Initialize(const ApplicationSettings& settings)
    {
        FE_PROFILER_ZONE();
        m_startPaused = settings.m_startPaused;
        FE_Assert(Threading::IsMainThread() && !m_device);

        CreateMainWindow(settings.m_windowSize);
        m_imgui = festd::make_unique<Framework::ImGuiPlatform>(m_platformApplication.Get(), m_mainWindow.Get());

        Core::DeviceFactory::Init(settings.m_graphicsApi);
        auto& factory = Core::DeviceFactory::Get();
        const auto adapters = factory.EnumerateAdapters();
        FE_Assert(!adapters.empty());
        m_device = factory.CreateDevice(adapters.front().m_name);
        Renderer::Init(m_device.Get());
        AddShaderSources(settings);
        auto& renderer = Renderer::Get();
        auto* pool = renderer.GetResourcePool();
        auto* graphicsQueue = renderer.GetGraphicsQueue();

        IO::ArtifactStore::SetCatalogSource(settings.m_assetDirectory);
        IO::AssetManager::Init();
        m_meshStreamer = Memory::DefaultNew<MeshStreamer>(m_device.Get(), pool, renderer.GetAsyncCopyQueue(), graphicsQueue);
        m_textureStreamer = Memory::DefaultNew<TextureStreamer>(m_device.Get(),
                                                                pool,
                                                                renderer.GetAsyncCopyQueue(),
                                                                graphicsQueue,
                                                                renderer.GetDescriptorManager());
        IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<MeshAsset>(), m_meshStreamer);
        IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<TextureAsset>(), m_textureStreamer);
        renderer.SetTextureStreamer(m_textureStreamer);
        LoadShaderAssets();
        LoadFonts();

        m_viewport = m_device->CreateViewport(pool, graphicsQueue);
        m_viewport->Init(Core::ViewportDesc::Create(m_mainWindow->GetClientRect(), m_mainWindow->GetNativeHandle().m_value));
        m_pipelineFactory = m_device->CreatePipelineFactory(renderer.GetDescriptorManager());
        m_imguiRenderer = festd::make_unique<ImGuiRenderer>(m_device.Get(), m_viewport.Get());

        m_materialStreamer =
            Memory::DefaultNew<MaterialStreamer>(renderer.GetMaterialParameterAllocator(), m_pipelineFactory.Get());
        IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<MaterialInstanceAsset>(), m_materialStreamer);

        m_world.reset(Memory::DefaultNew<Framework::EntityWorldInstance>());
        m_previousUpdateTicks = Platform::GetTicks();
        if (!settings.m_world.IsValid())
        {
            // An empty application world still has its engine services for explicit system/entity registration.
            Framework::EntityWorldAsset definition;
            definition.m_services = { Rtti::GetTypeID<Framework::WorldTimeService>(),
                                      Rtti::GetTypeID<Input::WorldInputService>(),
                                      Rtti::GetTypeID<WorldGraphicsSceneService>(),
                                      Rtti::GetTypeID<WorldPhysicsService>(),
                                      Rtti::GetTypeID<WorldStreamingService>() };
            PrepareWorldDefinition(definition);
            m_worldDefinitionLoaded = m_world->Load(definition);
            if (m_worldDefinitionLoaded)
            {
                if (auto* time = GetWorld().FindService<Framework::WorldTimeService>())
                    time->SetPaused(m_startPaused);

                NotifyWorldLoaded();
            }

            return m_worldDefinitionLoaded;
        }

        return OpenWorld(settings.m_world);
    }


    bool Application::OpenWorld(const IO::AssetID world)
    {
        if (!world.IsValid())
            return false;

        m_requestedWorld = world;
        m_worldLoadError.clear();
        m_worldLoadPending = true;

        // Materials of the world compile their pipelines while it loads, so they wait for the shader assets.
        if (m_startupStage == StartupStage::kLoadingAssets)
            m_worldRequest.Reset();
        else
            m_worldRequest = IO::AssetManager::LoadAsset(IO::Link<Framework::EntityWorldAsset>(world));

        return true;
    }


    bool Application::UpdateWorldLoading()
    {
        FE_PROFILER_ZONE();

        if (!m_worldLoadPending || !m_worldRequest.IsCompleted())
            return true;

        m_worldLoadPending = false;

        if (m_worldRequest.GetResult() != IO::AssetLoadResult::kSucceeded)
        {
            m_worldLoadError = Fmt::Format("World asset is unavailable: {}", m_worldRequest.GetError());
            Logger::LogError("World asset is unavailable: {}", m_worldRequest.GetError());
            m_worldRequest.Reset();
            return m_worldDefinitionLoaded;
        }

        const auto definition = IO::AssetHandle<Framework::EntityWorldAsset>(m_worldRequest.GetAssetSlot()).Read();
        if (!definition)
        {
            m_worldLoadError = "World asset is unavailable";
            Logger::LogError("World asset is unavailable");
            return m_worldDefinitionLoaded;
        }

        Framework::EntityWorldAsset prepared = *definition.Get();
        PrepareWorldDefinition(prepared);
        auto replacement = festd::make_unique<Framework::EntityWorldInstance>();
        if (!replacement->Load(prepared))
        {
            m_worldLoadError = "World asset is invalid";
            Logger::LogError("World asset is invalid");
            return m_worldDefinitionLoaded;
        }

        Renderer::Get().WaitForRender();
        NotifyWorldUnloading();
        m_world = std::move(replacement);
        m_worldDefinitionLoaded = true;
        m_worldAsset = m_requestedWorld;
        if (auto* time = GetWorld().FindService<Framework::WorldTimeService>())
            time->SetPaused(m_startPaused);

        NotifyWorldLoaded();
        return true;
    }


    int32_t Application::Run(const uint32_t maxFrames)
    {
        FE_Assert(Threading::IsMainThread() && m_world);

        const auto joinRender = festd::defer([] {
            Renderer::Get().WaitForRender();
        });

        uint32_t frames = 0;
        while (!m_platformApplication->IsCloseRequested())
        {
            FE_PROFILER_ZONE_NAMED("Frame");

            m_platformApplication->PollEvents();
            if (m_platformApplication->IsCloseRequested())
                break;

            FrameMark;
            if (m_startupStage != StartupStage::kCompleted)
            {
                // Time without a world to update is not simulated.
                m_previousUpdateTicks = Platform::GetTicks();
                UpdateStartup();
                PresentStartupFrame();
                if (m_isExitRequested)
                    return m_exitCode;

                continue;
            }

            GetWorld().BeginFrame();

            // Streamers mutate live residency and material runtimes read during pass setup.
            Renderer::Get().WaitForScene();
            IO::AssetManager::Tick();
            if (!UpdateWorldLoading())
                return 1;

            if (m_worldDefinitionLoaded)
            {
                BeforeWorldUpdate();
                for (ApplicationExtension* extension : m_extensions)
                    extension->BeforeWorldUpdate(GetWorld());

                UpdateWorld();
            }
            else
            {
                m_previousUpdateTicks = Platform::GetTicks();
            }

            const auto status = m_world->GetStatus();
            const bool loadFailed = status.m_state == Framework::MaterializationState::kFailed
                || status.m_state == Framework::MaterializationState::kCanceled;
            if (loadFailed)
            {
                Logger::LogError("World asset is invalid: {}", status.m_error);
                return 1;
            }

            const bool worldReady = m_worldDefinitionLoaded && status.m_state == Framework::MaterializationState::kReady;
            if (worldReady && !m_worldLoadPending)
                m_worldRequest.Reset();

            // UI reads and writes scene state, so the frame runs after the renderer released the previous frame's scene.
            DrawFrameImGui();
            m_imguiRenderer->Submit();

            RenderRequest request;
            BuildRenderRequest(request);
            for (ApplicationExtension* extension : m_extensions)
                extension->BuildRenderRequest(request);

            Renderer::Get().RenderAsync(std::move(request));

            if (maxFrames && worldReady && ++frames == maxFrames)
                break;

            if (m_isExitRequested)
                return m_exitCode;
        }

        return 0;
    }


    bool Application::IsWorldReady() const
    {
        if (m_startupStage != StartupStage::kCompleted)
            return false;

        if (!m_world || !m_worldDefinitionLoaded || m_worldLoadPending)
            return false;

        return m_world->GetStatus().m_state == Framework::MaterializationState::kReady;
    }


    void Application::RequestExit(const int32_t exitCode)
    {
        m_isExitRequested = true;
        m_exitCode = exitCode;
    }


    void Application::Shutdown()
    {
        FE_PROFILER_ZONE();

        FE_Assert(Threading::IsMainThread());
        if (!m_device)
            return;

        Renderer::Get().WaitForRender();

        // Pipelines compile on worker fibers, which must finish before the factory goes away.
        if (m_startupStage == StartupStage::kCompilingPipelines)
            Core::WaitForGlobalPipelineSets();

        m_imguiRenderer.reset();
        m_imgui.reset();
        m_device->WaitIdle();
        NotifyWorldUnloading();
        m_world.reset();
        m_worldRequest.Reset();
        m_worldDefinitionLoaded = false;
        m_worldLoadPending = false;
        m_viewport.Reset();

        m_shaderAssetRequests.clear();
        m_fontRequests.clear();
        IO::AssetManager::Shutdown();
        Memory::DefaultDelete(m_materialStreamer);
        Renderer::Get().SetTextureStreamer(nullptr);
        Memory::DefaultDelete(m_textureStreamer);
        Memory::DefaultDelete(m_meshStreamer);
        Memory::DefaultDelete(m_shaderPackageStreamer);
        Memory::DefaultDelete(m_shaderCacheStreamer);

        m_pipelineFactory.Reset();
        Renderer::Shutdown();
        m_device.Reset();
        Core::DeviceFactory::Shutdown();

        m_materialStreamer = nullptr;
        m_textureStreamer = nullptr;
        m_meshStreamer = nullptr;
        m_shaderPackageStreamer = nullptr;
        m_shaderCacheStreamer = nullptr;
    }


    void Application::CreateMainWindow(const Vector2Int clientSize)
    {
        m_platformApplication = &Framework::Core::PlatformApplication::Get();

        Framework::Core::PlatformWindowDesc windowDesc;
        windowDesc.m_rect = { 100, 100, 100 + clientSize.x, 100 + clientSize.y };
        windowDesc.m_title = Env::GetApplicationInfo().m_name;
        m_mainWindow = m_platformApplication->CreateWindow(windowDesc);
        m_mainWindow->SetSize(clientSize);
        m_mainWindow->Show(Framework::Core::PlatformWindowShowMode::kNormal);
    }


    void Application::UpdateStartup()
    {
        FE_PROFILER_ZONE();

        Renderer::Get().WaitForScene();
        IO::AssetManager::Tick();

        if (m_startupStage == StartupStage::kLoadingAssets)
        {
            if (IsLoading(m_shaderAssetRequests) || IsLoading(m_fontRequests))
                return;

            FinishLoadingStartupAssets();
        }

        if (m_startupStage != StartupStage::kCompilingPipelines)
            return;

        const Core::GlobalPipelineSetStatus pipelines = Core::GetGlobalPipelineSetStatus();
        if (pipelines.m_compilingCount > 0)
            return;

        // Passes require their pipelines, so the application cannot run without every one of them.
        if (pipelines.m_failedCount > 0)
        {
            Logger::LogError("{} engine pipelines failed to compile; the errors above name their shaders",
                             pipelines.m_failedCount);
            RequestExit(1);
            return;
        }

        m_startupStage = StartupStage::kCompleted;
    }


    void Application::FinishLoadingStartupAssets()
    {
        ReportShaderAssetFailures(m_shaderAssetRequests);
        ApplyFonts();

        // Pipelines read the mounted sources and precompiled shaders. They compile on worker fibers while the world loads.
        Core::CompileGlobalPipelineSets(m_pipelineFactory.Get());
        m_startupStage = StartupStage::kCompilingPipelines;
        if (m_worldLoadPending)
            m_worldRequest = IO::AssetManager::LoadAsset(IO::Link<Framework::EntityWorldAsset>(m_requestedWorld));
    }


    void Application::PresentStartupFrame()
    {
        // The window stays responsive and presentation paces the loop; nothing is drawn before the pipelines are ready.
        RenderRequest request;
        request.AddViewport(m_viewport.Get());
        Renderer::Get().RenderAsync(std::move(request));
    }


    void Application::AddShaderSources([[maybe_unused]] const ApplicationSettings& settings)
    {
#if FE_DEVELOPMENT
        // Renderer::Init chose between the source directories and the packages.
        if (Core::AreShaderSourceDirectoriesEnabled())
        {
            if (const IO::Path& engineRoot = Env::GetEngineRoot(); !engineRoot.empty())
                Core::AddShaderSourceDirectory(engineRoot / "Modules/GameFramework/Shaders");

            if (!settings.m_shaderDirectory.empty())
                Core::AddShaderSourceDirectory(settings.m_shaderDirectory);
        }
#endif

        Core::AddShaderPackage(kGameFrameworkShaderPackageId);
    }


    void Application::LoadShaderAssets()
    {
        FE_PROFILER_ZONE();

        m_shaderPackageStreamer = Memory::DefaultNew<ShaderPackageStreamer>();
        m_shaderCacheStreamer = Memory::DefaultNew<ShaderCacheStreamer>();
        IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<ShaderPackageAsset>(), m_shaderPackageStreamer);
        IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<ShaderCacheAsset>(), m_shaderCacheStreamer);

        Graphics::LoadShaderAssets(m_shaderAssetRequests);
    }


    void Application::LoadFonts()
    {
        FE_PROFILER_ZONE();

        for (const IO::AssetID assetId : kFontAssetIds)
        {
            if (IO::ArtifactStore::IsCataloged(assetId))
            {
                m_fontRequests.push_back(IO::AssetManager::LoadAsset(assetId, Rtti::GetTypeID<UI::FontAsset>()));
                continue;
            }

            Logger::LogWarning("UI font {} is not in the catalog; the default font is used instead", assetId);
            m_fontRequests.push_back({});
        }
    }


    void Application::ApplyFonts()
    {
        FE_PROFILER_ZONE();

        IO::AssetRead<UI::FontAsset> fonts[std::size(kFontAssetIds)];
        for (uint32_t index = 0; index < std::size(kFontAssetIds); ++index)
        {
            const IO::AssetRequest& request = m_fontRequests[index];
            if (!request.IsValid())
                continue;

            if (request.GetResult() != IO::AssetLoadResult::kSucceeded)
            {
                Logger::LogError("Failed to load UI font {}: {}", kFontAssetIds[index], request.GetError());
                continue;
            }

            fonts[index] = IO::AssetHandle<UI::FontAsset>(request.GetAssetSlot()).Read();
        }

        UI::FontSources sources;
        for (uint32_t index = 0; index < std::size(kFontAssetIds); ++index)
        {
            if (!fonts[index])
                continue;

            const festd::span<const std::byte> data{ fonts[index]->m_data.data(), fonts[index]->m_data.size() };
            if (index == kIconFontIndex)
                sources.m_icons = data;
            else
                sources.m_fonts[index] = data;
        }

        // The atlas copies the fonts, so the assets are released once it has them.
        UI::LoadFonts(sources);
        m_fontRequests.clear();
    }


    void Application::AddExtension(ApplicationExtension& extension)
    {
        FE_Assert(Threading::IsMainThread());
        FE_Assert(festd::find(m_extensions, &extension) == m_extensions.end());
        m_extensions.push_back(&extension);
        if (m_worldDefinitionLoaded)
            extension.OnWorldLoaded(GetWorld());
    }


    void Application::RemoveExtension(ApplicationExtension& extension)
    {
        FE_Assert(Threading::IsMainThread());
        const auto it = festd::find(m_extensions, &extension);
        if (it == m_extensions.end())
            return;

        if (m_worldDefinitionLoaded && m_world)
            extension.OnWorldUnloading(GetWorld());

        m_extensions.erase(it);
    }


    void Application::NotifyWorldLoaded()
    {
        OnWorldLoaded();
        for (ApplicationExtension* extension : m_extensions)
            extension->OnWorldLoaded(GetWorld());
    }


    void Application::NotifyWorldUnloading()
    {
        if (m_world && m_worldDefinitionLoaded)
        {
            for (uint32_t index = m_extensions.size(); index > 0; --index)
                m_extensions[index - 1]->OnWorldUnloading(GetWorld());
        }

        OnWorldUnloading();
    }


    void Application::DrawFrameImGui()
    {
        if (!m_imgui)
            return;

        m_imgui->NewFrame();
        DrawImGuiWindows();
        for (ApplicationExtension* extension : m_extensions)
            extension->DrawImGui();

        m_imgui->EndFrame();
    }


    Framework::EntityWorld& Application::GetWorld()
    {
        FE_Assert(m_world);
        return m_world->GetWorld();
    }


    void Application::BuildRenderRequest(RenderRequest& request)
    {
        request.AddViewport(m_viewport.Get());

        // Cameras render first; UI composites over them without scene targets.
        if (const auto* graphics = GetWorld().FindService<WorldGraphicsSceneService>())
        {
            const Scene& scene = graphics->GetScene();
            for (uint32_t viewIndex = 0; viewIndex < scene.GetViewCount(); ++viewIndex)
                request.AddView(scene.GetView(viewIndex), m_viewport.Get());
        }

        AddImGuiViews(request);
    }


    void Application::AddImGuiViews(RenderRequest& request)
    {
        m_imguiRenderer->AddViews(request);
    }


    void Application::ScheduleWorldUpdate(Framework::EntityWorld& world)
    {
        world.SchedulePhase(Phases::Input);
        world.SchedulePhase(Phases::Transformation);
        world.SchedulePhase(Phases::GraphicsExtraction);
    }


    void Application::ScheduleWorldFixedUpdate(Framework::EntityWorld& world)
    {
        world.SchedulePhase(Framework::Phases::PreUpdate);
        world.SchedulePhase(Framework::Phases::Update);
        world.SchedulePhase(Framework::Phases::PostUpdate);
    }


    void Application::UpdateWorld()
    {
        FE_PROFILER_ZONE();

        auto& world = GetWorld();
        const uint64_t ticks = Platform::GetTicks();
        const double elapsed = static_cast<double>(ticks - m_previousUpdateTicks) * Platform::GetSecondsPerTick();
        m_previousUpdateTicks = ticks;

        const auto* time = world.FindService<Framework::WorldTimeService>();
        if (!time || !time->IsPaused())
        {
            [[maybe_unused]] const bool fixedUpdated = world.RunFixedUpdates(elapsed, [this](Framework::EntityWorld& fixedWorld) {
                ScheduleWorldFixedUpdate(fixedWorld);
            });
            FE_AssertDebug(fixedUpdated);
        }

        world.BeginUpdate();
        ScheduleWorldUpdate(world);

        [[maybe_unused]] const bool executed = world.ExecuteSchedule();
        FE_AssertDebug(executed);

        [[maybe_unused]] const bool ended = world.EndUpdate();
        FE_AssertDebug(ended);
    }
} // namespace FE::GameFramework
