#include <GameFramework/Components/PostProcessComponent.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <Graphics/Assets/Streamers.h>
#include <Graphics/Features/DebugDraw/DebugDraw.h>
#include <Graphics/Features/Lighting/LocalLightingSceneModule.h>
#include <Graphics/Features/Shadows/Shadows.h>
#include <Graphics/Passes/DeferredShadingPass.h>
#include <Graphics/Passes/DepthPyramidPass.h>
#include <Graphics/Passes/ForwardTransparencyPass.h>
#include <Graphics/Passes/Fsr3UpscalerPass.h>
#include <Graphics/Passes/GBufferDebugPass.h>
#include <Graphics/Passes/SurfaceEvaluationPass.h>
#include <Graphics/Passes/TextureFeedbackPass.h>
#include <Graphics/Passes/Tonemap.h>
#include <Graphics/Passes/VisibilityDebug.h>
#include <Graphics/Passes/VisibilityPass.h>
#include <Graphics/Renderer.h>
#include <Graphics/Scene/Culling.h>

namespace FE::GameFramework
{
    namespace
    {
        //! Debug modes are published by view modules, so a mode is known only once a view of the scene offers it.
        [[nodiscard]] bool IsDebugModePublished(const Graphics::Scene& scene, const Env::Name mode)
        {
            bool isPublished = false;
            for (uint32_t viewIndex = 0; viewIndex < scene.GetViewCount(); ++viewIndex)
            {
                scene.GetView(viewIndex)->GetModules().ForEachActive(
                    [&isPublished, mode](const Graphics::ViewModuleBase& module) {
                        for (const Env::Name published : module.GetDebugModes())
                            isPublished |= published == mode;
                    });
            }

            return isPublished;
        }
    } // namespace


    bool WorldGraphicsSceneService::Configure(const Configuration& settings)
    {
        FE_Assert(!m_scene, "Configure services before Init");
        return ApplyConfiguration(settings);
    }


    bool WorldGraphicsSceneService::ApplyConfiguration(const Configuration& settings)
    {
        if (!settings.Validate())
            return false;

        m_configuration = settings;
        if (m_scene)
        {
            if (auto* lighting = m_scene->GetModules().TryFind<Graphics::GlobalLightingSceneModule>())
                FE_Verify(lighting->SetParameters(settings));
        }

        return true;
    }


    WorldGraphicsSceneService::Configuration WorldGraphicsSceneService::CaptureConfiguration() const
    {
        return m_configuration;
    }


    void WorldGraphicsSceneService::Init(Framework::EntityWorld&)
    {
        FE_PROFILER_ZONE();

        FE_Assert(!m_scene);
        m_scene = CreateScene();
        FE_Verify(ApplyConfiguration(m_configuration));
        m_meshes.reset(CreateMeshBridge(*m_scene));
    }


    void WorldGraphicsSceneService::Shutdown(Framework::EntityWorld&)
    {
        FE_PROFILER_ZONE();

        FE_Assert(m_scene && m_scene->GetViewCount() == 0);
        m_meshes.reset();

        if (m_scene->GetModules().Contains<Graphics::MeshSceneModule>())
            m_scene->GetModules().Remove<Graphics::MeshSceneModule>();
        if (m_scene->GetModules().Contains<Graphics::LocalLightingSceneModule>())
            m_scene->GetModules().Remove<Graphics::LocalLightingSceneModule>();
        if (m_scene->GetModules().Contains<Graphics::GlobalLightingSceneModule>())
            m_scene->GetModules().Remove<Graphics::GlobalLightingSceneModule>();
        if (Graphics::Renderer* renderer = m_scene->GetRenderer())
            renderer->DestroyScene(m_scene.Get());

        m_scene.Reset();
    }


    Graphics::Scene& WorldGraphicsSceneService::GetScene() const
    {
        return *m_scene;
    }


    MeshSceneBridge& WorldGraphicsSceneService::GetMeshes() const
    {
        return *m_meshes;
    }


    Graphics::View* WorldGraphicsSceneService::CreateCameraView()
    {
        FE_PROFILER_ZONE();

        Graphics::View* view = GetScene().CreateView();
        view->GetModules().Add<Graphics::Culling::ViewModule>();
        view->GetModules().Add<Graphics::Visibility::ViewModule>();
        view->GetModules().Add<Graphics::TextureFeedback::ViewModule>();
        view->GetModules().Add<Graphics::DepthPyramidPass::ViewModule>();
        view->GetModules().Add<Graphics::SurfaceEvaluation::ViewModule>();
        view->GetModules().Add<Graphics::DeferredShading::ViewModule>();
        view->GetModules().Add<Graphics::ForwardTransparency::ViewModule>();
        view->GetModules().Add<Graphics::Shadows::ViewModule>();
        view->GetModules().Add<Graphics::Visibility::DebugViewModule>();
        view->GetModules().Add<Graphics::GBufferDebug::ViewModule>();
        view->GetModules().Add<Graphics::PostProcessViewModule>();
        view->GetModules().Find<Graphics::PostProcessViewModule>().SetGlobalVolume(PostProcessComponent{}.m_profile);
        view->GetModules().Add<Graphics::Tonemap::ViewModule>();
        view->GetModules().Add<Graphics::Fsr3::ViewModule>();
#if FE_DEVELOPMENT
        view->GetModules().Add<Graphics::DebugDraw::ViewModule>();
#endif
        ApplyCameraViewSettings(*view);
        view->SetEnabled(false);
        return view;
    }


    bool WorldGraphicsSceneService::SetCameraViewSettings(const CameraViewSettings& settings)
    {
        FE_Assert(m_scene, "Set camera view settings after Init");
        if (!settings.m_shadows.Validate())
            return false;

        if (settings.m_debugMode.IsValid() && !IsDebugModePublished(*m_scene, settings.m_debugMode))
            return false;

        m_cameraViewSettings = settings;
        for (uint32_t viewIndex = 0; viewIndex < m_scene->GetViewCount(); ++viewIndex)
            ApplyCameraViewSettings(*m_scene->GetView(viewIndex));

        return true;
    }


    void WorldGraphicsSceneService::ApplyCameraViewSettings(Graphics::View& view) const
    {
        view.SetDebugMode(m_cameraViewSettings.m_debugMode);
        if (auto* culling = view.GetModules().TryFind<Graphics::Culling::ViewModule>())
            culling->m_settings = m_cameraViewSettings.m_culling;

        if (auto* shadows = view.GetModules().TryFind<Graphics::Shadows::ViewModule>())
            shadows->m_settings = m_cameraViewSettings.m_shadows;
    }


    Graphics::Scene* WorldGraphicsSceneService::CreateScene()
    {
        FE_PROFILER_ZONE();

        Graphics::Scene* scene = Graphics::Renderer::Get().CreateScene();
        scene->GetModules().Add<Graphics::MeshSceneModule>();
        scene->GetModules().Add<Graphics::GlobalLightingSceneModule>();
        scene->GetModules().Add<Graphics::LocalLightingSceneModule>();
        scene->GetModules().Add<Graphics::PostProcessVolumesSceneModule>();
        return scene;
    }


    MeshSceneBridge* WorldGraphicsSceneService::CreateMeshBridge(Graphics::Scene& scene)
    {
        FE_PROFILER_ZONE();

        auto* meshes = IO::AssetManager::FindStreamer(Rtti::GetTypeID<Graphics::MeshAsset>());
        return Memory::DefaultNew<MeshSceneBridge>(&scene.GetModules().Find<Graphics::MeshSceneModule>(),
                                                   static_cast<Graphics::MeshStreamer*>(meshes));
    }
} // namespace FE::GameFramework
