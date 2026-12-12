#pragma once
#include <Core/IO/Assets.h>
#include <Core/IO/Path.h>
#include <Framework/Application/Application.h>
#include <Framework/Entities/EntityWorldInstance.h>
#include <GameFramework/ApplicationExtension.h>
#include <Graphics/Core/DeviceFactory.h>

namespace FE::Graphics
{
    struct ImGuiRenderer;
    struct MaterialStreamer;
    struct MeshStreamer;
    struct RenderRequest;
    struct ShaderCacheStreamer;
    struct ShaderPackageStreamer;
    struct TextureStreamer;

    namespace Core
    {
        struct Device;
        struct PipelineFactory;
        struct Viewport;
    } // namespace Core
} // namespace FE::Graphics

namespace FE::GameFramework
{
    //! @brief Startup content and window settings for the shared engine application.
    struct ApplicationSettings final
    {
        //! @brief Cooked artifact catalog directory.
        IO::Path m_assetDirectory;
        //! @brief Optional shader sources of the project's code, registered by development builds.
        IO::Path m_shaderDirectory;
        //! @brief Optional initial world; a null ID starts with an empty world.
        IO::AssetID m_world = IO::AssetID::kNull;
        //! @brief Initial client size in pixels.
        Vector2Int m_windowSize{ 1280, 720 };
        //! @brief Graphics backend used to create the device.
        Graphics::Core::GraphicsApi m_graphicsApi = Graphics::Core::GraphicsApi::kVulkan;
        bool m_startPaused = false;
    };


    //! @brief Shared engine application; own one at a time and shut down before stopping the job system.
    struct Application : Framework::Application
    {
        FE_RTTI("2F63D347-123D-4124-A0CB-2AACEE290DC3");

        Application();
        ~Application() override;

        //! @brief Create the window and graphics services and start loading the startup assets; nothing waits for them.
        virtual bool Initialize(const ApplicationSettings& settings);
        void Shutdown();

        //! @brief Run until the window closes, or for a bounded frame count after world readiness; loading frames still render.
        //!
        //! The first frames finish the startup: they mount the shader assets, load the fonts and compile the global pipelines,
        //! presenting cleared frames until the world can update and render.
        int32_t Run(uint32_t maxFrames = 0);

        [[nodiscard]] Framework::EntityWorld& GetWorld();

        //! Request a replacement world; the current world remains alive while its definition loads. A world requested during
        //! startup loads once the shader assets are mounted, because its materials compile pipelines.
        bool OpenWorld(IO::AssetID world);

        [[nodiscard]] festd::string_view GetWorldLoadError() const
        {
            return m_worldLoadError;
        }

        [[nodiscard]] bool IsWorldLoading() const
        {
            return m_worldLoadPending;
        }

        //! @brief Whether the current world finished loading and no replacement is pending.
        [[nodiscard]] bool IsWorldReady() const;

        //! @brief Stop Run after the current frame; Run returns the exit code.
        void RequestExit(int32_t exitCode);

        //! @brief Asset of the current world; null for the empty world created without one.
        [[nodiscard]] IO::AssetID GetWorldAsset() const
        {
            return m_worldAsset;
        }

        //! @brief Borrow an extension until it is removed; extensions attach before Run and detach after Shutdown.
        void AddExtension(ApplicationExtension& extension);
        void RemoveExtension(ApplicationExtension& extension);

    protected:
        virtual void PrepareWorldDefinition(Framework::EntityWorldAsset&) {}
        virtual void OnWorldLoaded() {}
        virtual void OnWorldUnloading() {}
        virtual void BeforeWorldUpdate() {}

        void AddImGuiViews(Graphics::RenderRequest& request);

        [[nodiscard]] Graphics::Core::Device* GetDevice() const
        {
            return m_device.Get();
        }

        [[nodiscard]] Graphics::Core::PipelineFactory* GetPipelineFactory() const
        {
            return m_pipelineFactory.Get();
        }

        //! @brief Order default transform/extraction phases; override to insert application phases or stages.
        virtual void ScheduleWorldUpdate(Framework::EntityWorld& world);
        //! @brief Order phases for each fixed step, independently of the per-frame schedule.
        virtual void ScheduleWorldFixedUpdate(Framework::EntityWorld& world);
        //! @brief Collect systems and execute the application's world schedule for one frame.
        Rc<WaitGroup> ScheduleUpdate() override;

        //! @brief Select the views rendered this frame and their targets.
        //!
        //! The default renders the world's camera views into the main viewport, followed by the ImGui viewports.
        virtual void BuildRenderRequest(Graphics::RenderRequest& request);

        [[nodiscard]] Graphics::Core::Viewport* GetMainViewport() const
        {
            return m_viewport.Get();
        }

    private:
        enum class StartupStage : uint32_t
        {
            kLoadingAssets,
            kCompilingPipelines,
            kCompleted,
        };

        void NotifyWorldLoaded();
        void NotifyWorldUnloading();
        void DrawFrameImGui();
        bool UpdateWorldLoading();
        void AddShaderSources(const ApplicationSettings& settings);
        void UpdateStartup();
        void FinishLoadingStartupAssets();
        void PresentStartupFrame();
        void LoadShaderAssets();
        void LoadFonts();
        void ApplyFonts();
        void DoRelease() override;

        Rc<Graphics::Core::Device> m_device;
        Rc<Graphics::Core::Viewport> m_viewport;
        Rc<Graphics::Core::PipelineFactory> m_pipelineFactory;

        festd::unique_ptr<Graphics::ImGuiRenderer> m_imguiRenderer;
        festd::unique_ptr<Framework::EntityWorldInstance> m_world;

        IO::AssetRequest m_worldRequest;
        IO::AssetID m_requestedWorld = IO::AssetID::kNull;
        IO::AssetID m_worldAsset = IO::AssetID::kNull;
        festd::inline_string m_worldLoadError;

        StartupStage m_startupStage = StartupStage::kLoadingAssets;
        bool m_worldDefinitionLoaded = false;
        bool m_worldLoadPending = false;
        bool m_startPaused = false;
        bool m_isExitRequested = false;
        int32_t m_exitCode = 0;

        uint64_t m_previousUpdateTicks = 0;
        Graphics::MaterialStreamer* m_materialStreamer = nullptr;
        Graphics::MeshStreamer* m_meshStreamer = nullptr;
        Graphics::TextureStreamer* m_textureStreamer = nullptr;
        Graphics::ShaderPackageStreamer* m_shaderPackageStreamer = nullptr;
        Graphics::ShaderCacheStreamer* m_shaderCacheStreamer = nullptr;

        festd::vector<IO::AssetRequest> m_shaderAssetRequests;
        festd::inline_vector<IO::AssetRequest, 4> m_fontRequests;
        festd::inline_vector<ApplicationExtension*, 4> m_extensions;
    };
} // namespace FE::GameFramework
