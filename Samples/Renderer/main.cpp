#include <Core/CLI/CommandLine.h>
#include <Core/IO/Artifact.h>
#include <Core/IO/AssetManager.h>
#include <Core/IO/BaseIO.h>
#include <Core/Jobs/Jobs.h>
#include <Core/Math/Matrix3x4.h>
#include <Core/Math/Matrix4x4.h>
#include <Core/Threading/Thread.h>
#include <Core/Time/BaseTime.h>
#include <Framework/Application/Application.h>
#include <Framework/Application/Project.h>
#include <Graphics/Assets/MaterialAssets.h>
#include <Graphics/Assets/Streamers.h>
#include <Graphics/Core/Device.h>
#include <Graphics/Core/DeviceFactory.h>
#include <Graphics/Core/PipelineFactory.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Core/ResourcePool.h>
#include <Graphics/Core/Viewport.h>
#include <Graphics/Features/Lighting/GlobalLightingSceneModule.h>
#include <Graphics/Features/Mesh/MeshSceneModule.h>
#include <Graphics/Features/PostProcess/Exposure.h>
#include <Graphics/Features/Shadows/Shadows.h>
#include <Graphics/Materials/MaterialInstance.h>
#include <Graphics/Passes/DeferredShadingPass.h>
#include <Graphics/Passes/DrawTags.h>
#include <Graphics/Passes/Fsr3UpscalerPass.h>
#include <Graphics/Passes/GBufferDebugPass.h>
#include <Graphics/Passes/SurfaceEvaluationPass.h>
#include <Graphics/Passes/TextureFeedbackPass.h>
#include <Graphics/Passes/Tonemap.h>
#include <Graphics/Passes/VisibilityDebug.h>
#include <Graphics/Passes/VisibilityPass.h>
#include <Graphics/Renderer.h>
#include <festd/vector.h>

using namespace FE;
using namespace FE::Graphics;

const IO::AssetID kBunnyModelAssetId("4B01B878-5EEF-4D6A-AD04-FC9AF1F78416");
const IO::AssetID kBunnyMaterialAssetId("EFA88960-2315-407E-BAAC-F88DFDF6FFBC");
const IO::AssetID kBunnyWarmMaterialAssetId("D5BA9140-9F93-4407-B5CE-E9FB01C2DDEC");
const IO::AssetID kBunnyCoolMaterialAssetId("FBD2877D-D6CB-4A11-A8A6-569E066A68EF");

const IO::AssetID kHelmetModelAssetId("968E3679-1025-43A2-AB3E-967494F90D35");
const IO::AssetID kHelmetMaterialAssetId("44B73EB3-0933-4221-96C8-C9E09CBF36FD");

namespace
{
    struct RotatingInstance final
    {
        MeshHandle m_handle;
        Matrix3x4 m_baseTransform;
    };


    struct ExampleApplication final : public Framework::Application
    {
        ~ExampleApplication() override
        {
            ShutdownApp();
        }

        void ShutdownApp()
        {
            if (m_device == nullptr)
                return;

            m_device->WaitIdle();

            m_scene->GetModules().Remove<MeshSceneModule>();
            m_scene->GetModules().Remove<GlobalLightingSceneModule>();
            m_view.Reset();
            m_scene.Reset();
            m_viewport.Reset();

            m_materialRequest.Reset();
            m_warmMaterialRequest.Reset();
            m_coolMaterialRequest.Reset();
            m_modelRequest.Reset();
            m_helmetModelRequest.Reset();
            m_helmetMaterialRequest.Reset();
            m_shaderAssetRequests.clear();
            IO::AssetManager::Shutdown();

            Memory::DefaultDelete(m_materialStreamer);
            Renderer::Get().SetTextureStreamer(nullptr);
            Memory::DefaultDelete(m_textureStreamer);
            Memory::DefaultDelete(m_meshStreamer);
            Memory::DefaultDelete(m_shaderPackageStreamer);
            Memory::DefaultDelete(m_shaderCacheStreamer);

            m_pipelineFactory.Reset();
            m_device.Reset();
            Renderer::Shutdown();
            Core::DeviceFactory::Shutdown();
        }

        int32_t RunSmoke()
        {
            for (uint32_t frame = 0; frame < 8; ++frame)
            {
                m_platformApplication->PollEvents();
                ScheduleUpdate();
            }

            Logger::LogInfo("RendererSample completed its smoke frames");
            ShutdownApp();
            Jobs::StopJobSystem();
            return 0;
        }

        void InitializeApp()
        {
            FE_PROFILER_ZONE();

            Core::DeviceFactory::Init(Core::GraphicsApi::kVulkan);

            auto& factory = Core::DeviceFactory::Get();
            for (const Core::AdapterInfo& adapterInfo : factory.EnumerateAdapters())
            {
                if (adapterInfo.m_kind == Core::AdapterKind::kDiscrete)
                {
                    m_device = factory.CreateDevice(adapterInfo.m_name);
                    break;
                }
            }

            Renderer::Init(m_device.Get());

            auto& renderer = Renderer::Get();
            Core::ResourcePool* resourcePool = renderer.GetResourcePool();
            Core::GraphicsQueue* graphicsQueue = renderer.GetGraphicsQueue();

            IO::ArtifactStore::SetCatalogSource(m_assetDirectory);
            IO::AssetManager::Init();
            m_meshStreamer =
                Memory::DefaultNew<MeshStreamer>(m_device.Get(), resourcePool, renderer.GetAsyncCopyQueue(), graphicsQueue);
            m_textureStreamer = Memory::DefaultNew<TextureStreamer>(m_device.Get(),
                                                                    resourcePool,
                                                                    renderer.GetAsyncCopyQueue(),
                                                                    graphicsQueue,
                                                                    renderer.GetDescriptorManager());
            IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<MeshAsset>(), m_meshStreamer);
            IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<TextureAsset>(), m_textureStreamer);
            renderer.SetTextureStreamer(m_textureStreamer);

            // Pipelines compile right after startup, so the shader cache and any shader packages must be loaded first.
            m_shaderPackageStreamer = Memory::DefaultNew<ShaderPackageStreamer>();
            m_shaderCacheStreamer = Memory::DefaultNew<ShaderCacheStreamer>();
            IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<ShaderPackageAsset>(), m_shaderPackageStreamer);
            IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<ShaderCacheAsset>(), m_shaderCacheStreamer);
            LoadShaderAssets(m_shaderAssetRequests);
            IO::AssetManager::TickUntilCompleted({ m_shaderAssetRequests.data(), m_shaderAssetRequests.size() });
            ReportShaderAssetFailures({ m_shaderAssetRequests.data(), m_shaderAssetRequests.size() });

            const RectInt clientRect = m_mainWindow->GetClientRect();
            m_viewport = m_device->CreateViewport(resourcePool, graphicsQueue);
            m_viewport->Init(Core::ViewportDesc::Create(clientRect, m_mainWindow->GetNativeHandle().m_value));

            m_pipelineFactory = m_device->CreatePipelineFactory(renderer.GetDescriptorManager());
            m_scene = renderer.CreateScene();
            m_materialStreamer =
                Memory::DefaultNew<MaterialStreamer>(renderer.GetMaterialParameterAllocator(), m_pipelineFactory.Get());
            IO::AssetManager::RegisterStreamer(Rtti::GetTypeID<MaterialInstanceAsset>(), m_materialStreamer);
            Core::CompileGlobalPipelineSets(m_pipelineFactory.Get());
            Core::WaitForGlobalPipelineSets();

            m_scene->GetModules().Add<MeshSceneModule>();
            m_scene->GetModules().Add<GlobalLightingSceneModule>();
            GlobalLightingParameters lighting;
            lighting.m_directionalLight.m_orientation = Quaternion(-0.77585731f, 0.44334703f, 0.0f, 0.44887509f);
            lighting.m_directionalLight.m_illuminanceLux = 10000.0f;
            FE_Verify(m_scene->GetModules().Find<GlobalLightingSceneModule>().SetParameters(lighting));
            m_view = m_scene->CreateView();
            m_view->GetModules().Add<Visibility::ViewModule>();
            m_view->GetModules().Add<TextureFeedback::ViewModule>();
            m_view->GetModules().Add<SurfaceEvaluation::ViewModule>();
            m_view->GetModules().Add<DeferredShading::ViewModule>();
            m_view->GetModules().Add<Shadows::ViewModule>();
            m_view->GetModules().Add<Visibility::DebugViewModule>();
            m_view->GetModules().Add<GBufferDebug::ViewModule>();
            m_view->GetModules().Add<PostProcessViewModule>();
            m_view->GetModules().Find<PostProcessViewModule>().GetGlobalVolume().Add<Exposure::Settings>();
            m_view->GetModules().Add<Tonemap::ViewModule>();
            m_view->GetModules().Add<Fsr3::ViewModule>();
            if (const auto debugMode = Cli::GetValue("--visibility-debug"); debugMode && *debugMode != "deferred")
                FE_Verify(m_view->SetDebugMode(Env::Name(*debugMode)), "Unknown debug mode");

            const float aspectRatio = static_cast<float>(clientRect.Width()) / static_cast<float>(clientRect.Height());
            const Vector3 cameraPosition(0.0f, 3.0f, -8.0f);
            const Vector3 cameraTarget(0.0f, 0.75f, 0.0f);
            const Matrix4x4 cameraMatrix = Math::Invert(Matrix4x4::LookAt(cameraPosition, cameraTarget, Vector3::AxisY()));
            m_view->SetCameraTransform(Transform::Create(cameraPosition, Math::ExtractRotation(cameraMatrix), 1.0f));
            m_view->SetProjection(Constants::kPI * 0.3f, aspectRatio, 0.01f, 1000.0f);

            const IO::Link<ModelAsset> modelLink(kBunnyModelAssetId);
            m_modelRequest = IO::AssetManager::LoadAsset(modelLink);
            IO::AssetManager::TickUntilCompleted({ &m_modelRequest, 1 });
            FE_Assert(m_modelRequest.GetResult() == IO::AssetLoadResult::kSucceeded, "Failed to load bunny model asset");

            const IO::AssetHandle<ModelAsset> modelHandle(m_modelRequest.GetAssetSlot());
            const IO::AssetRead<ModelAsset> model = modelHandle.Read();
            FE_Assert(model && model->m_meshes.size() == 1);
            const IO::AssetLease<MeshAsset> meshLease(model->m_meshes[0].GetAssetHandle().GetAssetSlot());
            FE_Assert(meshLease.IsReady());
            {
                const auto mesh = meshLease.Read();
                m_meshStreamer->SetResidentLod(*mesh.Get(), 0);
            }

            m_materialRequest = IO::AssetManager::LoadAsset(IO::Link<MaterialInstanceAsset>(kBunnyMaterialAssetId));
            m_warmMaterialRequest = IO::AssetManager::LoadAsset(IO::Link<MaterialInstanceAsset>(kBunnyWarmMaterialAssetId));
            m_coolMaterialRequest = IO::AssetManager::LoadAsset(IO::Link<MaterialInstanceAsset>(kBunnyCoolMaterialAssetId));
            for (const IO::AssetRequest* request : { &m_materialRequest, &m_warmMaterialRequest, &m_coolMaterialRequest })
                IO::AssetManager::TickUntilCompleted({ request, 1 });

            FE_Assert(m_materialRequest.GetResult() == IO::AssetLoadResult::kSucceeded, "Failed to load bunny material instance");
            FE_Assert(m_warmMaterialRequest.GetResult() == IO::AssetLoadResult::kSucceeded, "Failed to load warm bunny material");
            FE_Assert(m_coolMaterialRequest.GetResult() == IO::AssetLoadResult::kSucceeded, "Failed to load cool bunny material");

            const IO::AssetRead<MaterialInstanceAsset> materialInstance =
                IO::AssetHandle<MaterialInstanceAsset>(m_materialRequest.GetAssetSlot()).Read();
            FE_Assert(materialInstance && materialInstance->m_runtime);
            for (const MaterialParameterValue& parameter : materialInstance->m_parameters)
            {
                if (!parameter.m_texture.GetAssetID().IsValid())
                    continue;

                const IO::AssetRead<TextureAsset> texture = parameter.m_texture.GetAssetHandle().Read();
                FE_Assert(texture);
                m_textureStreamer->SetResidentMip(*texture.Get(), 1);
            }

            m_helmetModelRequest = IO::AssetManager::LoadAsset(IO::Link<ModelAsset>(kHelmetModelAssetId));
            m_helmetMaterialRequest = IO::AssetManager::LoadAsset(IO::Link<MaterialInstanceAsset>(kHelmetMaterialAssetId));
            for (const IO::AssetRequest* request : { &m_helmetModelRequest, &m_helmetMaterialRequest })
                IO::AssetManager::TickUntilCompleted({ request, 1 });
            FE_Assert(m_helmetModelRequest.GetResult() == IO::AssetLoadResult::kSucceeded, "Failed to load helmet model");
            FE_Assert(m_helmetMaterialRequest.GetResult() == IO::AssetLoadResult::kSucceeded, "Failed to load helmet material");

            const auto helmetModel = IO::AssetHandle<ModelAsset>(m_helmetModelRequest.GetAssetSlot()).Read();
            FE_Assert(helmetModel && helmetModel->m_meshes.size() == 1);
            const IO::AssetLease<MeshAsset> helmetMeshLease(helmetModel->m_meshes[0].GetAssetHandle().GetAssetSlot());
            FE_Assert(helmetMeshLease.IsReady());
            {
                const auto mesh = helmetMeshLease.Read();
                m_meshStreamer->SetResidentLod(*mesh.Get(), 0);
            }

            const auto helmetMaterialInstance =
                IO::AssetHandle<MaterialInstanceAsset>(m_helmetMaterialRequest.GetAssetSlot()).Read();
            FE_Assert(helmetMaterialInstance && helmetMaterialInstance->m_runtime);
            for (const MaterialParameterValue& parameter : helmetMaterialInstance->m_parameters)
            {
                if (!parameter.m_texture.GetAssetID().IsValid())
                    continue;

                const auto texture = parameter.m_texture.GetAssetHandle().Read();
                FE_Assert(texture);
                m_textureStreamer->SetResidentMip(*texture.Get(), 0);
            }
            const IO::AssetLease<MaterialInstanceAsset> helmetMaterial(m_helmetMaterialRequest.GetAssetSlot());

            const IO::AssetLease<MaterialInstanceAsset> originalMaterial(m_materialRequest.GetAssetSlot());
            const IO::AssetLease<MaterialInstanceAsset> warmMaterial(m_warmMaterialRequest.GetAssetSlot());
            const IO::AssetLease<MaterialInstanceAsset> coolMaterial(m_coolMaterialRequest.GetAssetSlot());

            auto& meshSceneModule = m_scene->GetModules().Find<MeshSceneModule>();
            MeshInstanceDesc instanceDesc;
            for (int32_t batchIndex = -1; batchIndex <= 1; ++batchIndex)
            {
                const IO::AssetLease<MaterialInstanceAsset> batchMaterial = batchIndex < 0 ? warmMaterial
                    : batchIndex > 0                                                       ? coolMaterial
                                                                                           : originalMaterial;
                const float batchX = static_cast<float>(batchIndex) * 2.5f;
                MeshBatchDesc batchDesc;
                batchDesc.m_bounds = Aabb{ Vector3(batchX - 5.0f, -5.0f, -5.0f), Vector3(batchX + 5.0f, 5.0f, 5.0f) };
                batchDesc.m_drawTagMask = DrawTagMask(DrawTags::Visibility) | DrawTagMask(DrawTags::Visibility);
                // Every instance rotates, so cached shadow pages would be invalidated each frame.
                batchDesc.m_mobility = MeshMobility::kDynamic;
                instanceDesc.m_batch = meshSceneModule.CreateBatch(batchDesc);

                for (int32_t instanceIndex = -1; instanceIndex <= 1; ++instanceIndex)
                {
                    const bool isHelmet = batchIndex == 0 && instanceIndex == 0;
                    instanceDesc.m_asset = isHelmet ? helmetMeshLease : meshLease;
                    instanceDesc.m_material = isHelmet ? helmetMaterial : batchMaterial;
                    const float height = isHelmet ? 1.25f : 0.0f;
                    instanceDesc.m_transform = Matrix3x4::FromMatrix4x4(
                        Matrix4x4::RotationY(Constants::kPI)
                        * Matrix4x4::Translation(Vector3(batchX, height, static_cast<float>(instanceIndex) * 1.5f)));
                    const MeshHandle handle = meshSceneModule.CreateInstance(instanceDesc);
                    m_rotatingInstances.push_back({ handle, instanceDesc.m_transform });
                }
            }
            m_frameTimer.Start();
        }


        Rc<WaitGroup> ScheduleUpdate() override
        {
            FE_PROFILER_ZONE();
            m_frameTimer.Stop();
            const float deltaSeconds = static_cast<float>(m_frameTimer.GetElapsedSeconds());
            m_frameTimer.Start();

            constexpr float angularSpeed = Constants::kPI / 6.0f;
            m_rotationAngle = Math::Fmod(m_rotationAngle + angularSpeed * deltaSeconds, 2.0f * Constants::kPI);
            const Matrix3x4 rotation = Matrix3x4::FromMatrix4x4(Matrix4x4::RotationY(m_rotationAngle));

            IO::AssetManager::Tick();
            auto& meshSceneModule = m_scene->GetModules().Find<MeshSceneModule>();
            for (const RotatingInstance& instance : m_rotatingInstances)
                meshSceneModule.UpdateTransform(instance.m_handle, rotation * instance.m_baseTransform);

            Renderer::Get().Render(RenderRequest::CreateForScene(m_scene.Get(), m_viewport.Get()));
            return nullptr;
        }


        void DoRelease() override
        {
            this->~ExampleApplication();
        }

        Rc<Core::Device> m_device;
        Rc<Core::Viewport> m_viewport;
        Rc<Core::PipelineFactory> m_pipelineFactory;

        Rc<Scene> m_scene;
        Rc<View> m_view;

        festd::fixed_vector<RotatingInstance, 9> m_rotatingInstances;
        HighResolutionTimer m_frameTimer;
        float m_rotationAngle = 0.0f;

        IO::AssetRequest m_modelRequest;
        IO::AssetRequest m_helmetModelRequest;
        IO::AssetRequest m_helmetMaterialRequest;
        IO::AssetRequest m_materialRequest;
        IO::AssetRequest m_warmMaterialRequest;
        IO::AssetRequest m_coolMaterialRequest;
        MaterialStreamer* m_materialStreamer = nullptr;
        MeshStreamer* m_meshStreamer = nullptr;
        ShaderPackageStreamer* m_shaderPackageStreamer = nullptr;
        ShaderCacheStreamer* m_shaderCacheStreamer = nullptr;
        festd::vector<IO::AssetRequest> m_shaderAssetRequests;
        TextureStreamer* m_textureStreamer = nullptr;

        //! Cooked artifact catalog of the sample's project.
        IO::Path m_assetDirectory;
    };
} // namespace

int main(const int32_t argc, const char** argv)
{
    // The project file names the application, so it loads before the environment initializes.
    IO::Path projectFile;
    auto project = Framework::LoadProjectArgument(argc, argv, projectFile);
    if (!project)
    {
        IO::EPrintLn("Error: Cannot load the project: {}", festd::string_view{ project.error() });
        return 1;
    }

    Env::ApplicationInfo applicationInfo;
    applicationInfo.m_name = project->m_name.c_str();

    Env::Init(applicationInfo, argc, argv);

    std::pmr::memory_resource* allocator = Env::GetStaticAllocator(Memory::StaticAllocatorType::kLinear);
    auto* application = Memory::New<ExampleApplication>(allocator);
    application->m_assetDirectory = Framework::ResolveProjectPath(projectFile, project->m_assetDirectory);

    struct ApplicationJob final : public Jobs::JobNode
    {
        void Execute() override
        {
            m_application->InitializeWindow();
            m_application->InitializeApp();
            m_exitCode = Cli::Check("--smoke") ? m_application->RunSmoke() : m_application->Run();
        }

        ExampleApplication* m_application = nullptr;
        int32_t m_exitCode = 0;
    };
    // The application stops the scheduler while this launch job is suspended.
    ApplicationJob applicationJob;
    applicationJob.m_application = application;
    applicationJob.Dispatch(Jobs::FiberAffinityMask::kMainThread);

    Jobs::StartJobSystem();

    Memory::Delete(allocator, application);
    Env::Shutdown();
    return applicationJob.m_exitCode;
}
