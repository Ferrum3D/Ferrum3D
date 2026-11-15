#include <Graphics/Core/DeviceFactory.h>
#include <Graphics/Core/GraphicsQueue.h>
#include <Graphics/Core/PipelineFactory.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Core/Vulkan/GraphicsQueue.h>
#include <Graphics/Features/PostProcess/ColorGrading.h>
#include <Graphics/Features/PostProcess/Exposure.h>
#include <Graphics/Features/PostProcess/PostProcessVolumesSceneModule.h>
#include <Graphics/Passes/RendererPassCommon.h>
#include <Graphics/Renderer.h>
#include <Graphics/Scene/SceneImpl.h>
#include <cmath>
#include <gtest/gtest.h>

using namespace FE;
using namespace FE::Graphics;

TEST(PostProcessVolumes, WorldDistanceRotationScaleWeightAndHardBoundary)
{
    PostProcessVolume box;
    box.m_halfExtent = PackedVector3F(1, 2, 3);
    box.m_blendDistance = 2;
    box.m_weight = 0.8f;
    EXPECT_FLOAT_EQ(box.GetInfluence(Vector3::kZero), 0.8f);
    EXPECT_FLOAT_EQ(box.GetInfluence(Vector3(1, 2, 3)), 0.8f);
    EXPECT_NEAR(box.GetInfluence(Vector3(2, 0, 0)), 0.4f, 0.00001f);
    EXPECT_FLOAT_EQ(box.GetInfluence(Vector3(3, 0, 0)), 0);

    box.m_world = Matrix3x4::FromMatrix4x4(Matrix4x4::Scale(Vector3(2, 1, 1)) * Matrix4x4::RotationY(Constants::kPI * 0.5f)
                                           * Matrix4x4::Translation(Vector3(10, 0, 0)));
    EXPECT_NEAR(box.GetInfluence(Vector3(10, 0, 3)), 0.4f, 0.00001f);
    box.m_blendDistance = 0;
    EXPECT_FLOAT_EQ(box.GetInfluence(Vector3(10, 0, 3)), 0);
    EXPECT_FLOAT_EQ(box.GetInfluence(Vector3(10, 0, 1)), 0.8f);
}


TEST(PostProcessVolumes, ExplicitOverridesPriorityPerViewAndStaleHandles)
{
    Rc<SceneImpl> scene = Memory::DefaultNew<SceneImpl>(nullptr);
    scene->GetModules().Add<PostProcessVolumesSceneModule>();
    auto& volumes = scene->GetModules().Find<PostProcessVolumesSceneModule>();
    View* first = scene->CreateView();
    View* second = scene->CreateView();
    first->GetModules().Add<PostProcessViewModule>();
    second->GetModules().Add<PostProcessViewModule>();
    auto& stack = first->GetModules().Find<PostProcessViewModule>();
    auto& other = second->GetModules().Find<PostProcessViewModule>();
    stack.GetGlobalVolume().Add<Exposure::Settings>().m_compensation = { true, 2 };
    other.GetGlobalVolume().Add<Exposure::Settings>().m_compensation = { true, -2 };

    PostProcessVolume high;
    high.m_priority = 20;
    high.m_weight = 0.5f;
    high.m_profile.Add<Exposure::Settings>().m_compensation = { true, 8 };
    high.m_profile.Add<ColorGrading::Settings>().m_saturation = { true, 0 };
    const auto highHandle = volumes.CreateVolume();
    volumes.UpdateVolume(highHandle, high);

    PostProcessVolume low;
    low.m_priority = 10;
    auto& lowSettings = low.m_profile.Add<Exposure::Settings>();
    lowSettings.m_compensation = { true, 4 };
    lowSettings.m_manualEV100 = { false, 30 };
    const auto lowHandle = volumes.CreateVolume();
    volumes.UpdateVolume(lowHandle, low);
    stack.ResolveSettings();
    EXPECT_FLOAT_EQ(stack.Find<Exposure::PostProcessModule>().GetSettings().m_compensation.m_value, 6);
    EXPECT_FLOAT_EQ(stack.Find<Exposure::PostProcessModule>().GetSettings().m_manualEV100.m_value, 12);
    EXPECT_EQ(stack.TryFind<ColorGrading::PostProcessModule>(), nullptr);

    second->SetCameraTransform(Transform::Create(Vector3(100, 0, 0), Quaternion::kIdentity, 1));
    other.ResolveSettings();
    EXPECT_FLOAT_EQ(other.Find<Exposure::PostProcessModule>().GetSettings().m_compensation.m_value, -2);

    volumes.DestroyVolume(highHandle);
    const auto reused = volumes.CreateVolume();
    EXPECT_EQ(reused.m_index, highHandle.m_index);
    EXPECT_NE(reused.m_generation, highHandle.m_generation);
    EXPECT_EQ(volumes.FindVolume(highHandle), nullptr);
    volumes.UpdateVolume(highHandle, high);
    stack.ResolveSettings();
    EXPECT_FLOAT_EQ(stack.Find<Exposure::PostProcessModule>().GetSettings().m_compensation.m_value, 4);
    volumes.DestroyVolume(lowHandle);
    stack.ResolveSettings();
    EXPECT_FLOAT_EQ(stack.Find<Exposure::PostProcessModule>().GetSettings().m_compensation.m_value, 2);
    scene->DestroyView(first);
    scene->DestroyView(second);
}


TEST(PostProcess, ProfileCopiesOwnSettingsAndReorderPreservesRuntime)
{
    Rc<SceneImpl> scene = Memory::DefaultNew<SceneImpl>(nullptr);
    View* view = scene->CreateView();
    view->GetModules().Add<PostProcessViewModule>();
    auto& stack = view->GetModules().Find<PostProcessViewModule>();
    PostProcessProfile profile;
    profile.Add<Exposure::Settings>().m_compensation = { true, 1 };
    profile.Add<ColorGrading::Settings>();
    stack.SetGlobalVolume(profile);
    stack.ResolveSettings();
    auto* exposure = stack.TryFind<Exposure::PostProcessModule>();
    Rtti::AssertCast<Exposure::Settings*>(profile.m_modules.front().Get())->m_compensation.m_value = 9;
    EXPECT_FLOAT_EQ(exposure->GetSettings().m_compensation.m_value, 1);
    std::swap(profile.m_modules[0], profile.m_modules[1]);
    stack.SetGlobalVolume(profile);
    stack.ResolveSettings();
    EXPECT_EQ(stack.GetModules()[0]->RTTI_GetDynamicType().m_id, ColorGrading::PostProcessModule::TypeID);
    EXPECT_EQ(stack.GetModules()[1].Get(), exposure);
    EXPECT_FLOAT_EQ(exposure->GetSettings().m_compensation.m_value, 9);
    profile.m_modules.erase(profile.m_modules.begin());
    stack.SetGlobalVolume(profile);
    EXPECT_EQ(stack.TryFind<ColorGrading::PostProcessModule>(), nullptr);
    scene->DestroyView(view);
}


TEST(Exposure, EV100ManualCompensationAndFrameRateIndependentAdaptation)
{
    EXPECT_FLOAT_EQ(Exposure::EV100ToExposure(0), 1 / 1.2f);
    EXPECT_FLOAT_EQ(Exposure::EV100ToExposure(12, 1), Exposure::EV100ToExposure(12) * 2);
    const float full = Exposure::AdaptEV100(4, 16, 1, 3, 1);
    const float half = Exposure::AdaptEV100(4, 16, 0.5f, 3, 1);
    EXPECT_NEAR(Exposure::AdaptEV100(half, 16, 0.5f, 3, 1), full, 0.00001f);
    EXPECT_FLOAT_EQ(Exposure::AdaptEV100(4, 16, 1, 0, 1), 4);
    EXPECT_GT(Exposure::AdaptEV100(4, 16, 1, 3, 1) - 4, 16 - Exposure::AdaptEV100(16, 4, 1, 3, 1));
}


TEST(Exposure, HistogramReadbackRecoversSceneLuminanceForEachView)
{
    Core::DeviceFactory::Init(Core::GraphicsApi::kVulkan);
    const auto shutdown = festd::defer([] {
        Core::DeviceFactory::Shutdown();
    });
    const auto adapters = Core::DeviceFactory::Get().EnumerateAdapters();
    ASSERT_FALSE(adapters.empty());
    const Rc device = Core::DeviceFactory::Get().CreateDevice(adapters.front().m_name);
    Renderer::Init(device.Get());
    auto& renderer = Renderer::Get();
    Rc pipelines = device->CreatePipelineFactory(renderer.GetDescriptorManager());
    Core::CompileGlobalPipelineSets(pipelines.Get());
    Core::WaitForGlobalPipelineSets();

    Scene* scene = renderer.CreateScene();
    View* views[2] = { scene->CreateView(), scene->CreateView() };
    auto* queue = renderer.GetGraphicsQueue();
    Rc graph = device->CreateFrameGraph(renderer.GetDescriptorManager(), renderer.GetResourcePool(), queue);
    Rc<Core::Texture> colors[2];
    for (uint32_t index = 0; index < 2; ++index)
    {
        views[index]->GetModules().Add<PostProcessViewModule>();
        auto& stack = views[index]->GetModules().Find<PostProcessViewModule>();
        auto& settings = stack.GetGlobalVolume().Add<Exposure::Settings>();
        settings.m_manualEV100 = { true, static_cast<float>(index * 8) };
        settings.m_histogramMinEV100 = { true, -24 };
        stack.ResolveSettings();
        colors[index] = Core::Texture::Create(device.Get(), "ExposureProbeColor", Core::Format::kR32G32B32A32_SFLOAT, { 33, 17 });
    }

    for (const float luminance : { 0.216f, 0.216f * 1024, 0.216f / 1048576, 0.0f })
    {
        for (uint32_t frame = 0; frame < 4; ++frame)
        {
            queue->BeginFrame();
            graph->BeginFrame();
            for (uint32_t index = 0; index < 2; ++index)
            {
                auto& blackboard = graph->CreateBlackboard();
                auto& camera = blackboard.Add<ViewData>();
                ViewRenderSetup setup;
                setup.m_constants = &camera;
                auto& exposure = views[index]->GetModules().Find<PostProcessViewModule>().Find<Exposure::PostProcessModule>();
                exposure.BeginFrame(*graph, blackboard, setup);
                auto& data = blackboard.Add<RendererViewData>();
                data.m_mainColorTarget = colors[index].Get();
                data.m_outputColorTarget = colors[index].Get();
                data.m_isMainColorWritten = true;
                auto* fill = graph->AllocatePassData<RendererTargetClearPassDesc>();
                fill->m_colorTarget = Core::TextureView::Create(colors[index].Get());
                fill->m_viewport = RectF::FromPosAndSize(Vector2::kZero, Vector2(33, 17));
                const float value = luminance * camera.m_exposure.y / 0.77272f;
                graph->AddPass("FillExposureProbe", fill, [value](Core::FrameGraphContext& context) {
                    context.ClearColorTarget(0, Color4F(value * 0.4f, value * 0.8f, value * 1.6f, 1));
                    context.ClearRenderTargets();
                });
                exposure.AddPreUpscalePasses(*graph, blackboard);
            }

            graph->CompileAndExecute();
            auto* native = Vulkan::ImplCast(queue)->GetCurrentCommandBuffer();
            const auto fence = queue->CloseFrame();
            native->EnqueueFenceToSignal(fence);
            native->Submit();
            fence.Wait();
            device->WaitIdle();
        }

        for (uint32_t index = 0; index < 2; ++index)
        {
            auto& exposure = views[index]->GetModules().Find<PostProcessViewModule>().Find<Exposure::PostProcessModule>();
            ASSERT_TRUE(exposure.HasReadback());
            const auto& readback = exposure.GetReadback();
            uint32_t samples = 0;
            for (const uint32_t count : readback.m_histogram)
                samples += count;

            EXPECT_EQ(samples, 33u * 17u);
            if (luminance > 0)
            {
                EXPECT_EQ(readback.m_sampleCount, 33u * 17u);
                const auto& settings = exposure.GetSettings();
                const float histogramRange = settings.m_histogramMaxEV100.m_value - settings.m_histogramMinEV100.m_value;
                const float quantizationTolerance = 0.5f * histogramRange / (Exposure::kHistogramBinCount - 1) + 0.001f;
                EXPECT_NEAR(readback.m_meteredEV100, std::log2(luminance / 0.216f), quantizationTolerance);
                EXPECT_NEAR(readback.m_exposure, Exposure::EV100ToExposure(readback.m_targetEV100), 0.00001f);
            }
            else
            {
                EXPECT_EQ(readback.m_histogram[0], 33u * 17u);
                EXPECT_EQ(readback.m_sampleCount, 0u);
                EXPECT_TRUE(std::isfinite(readback.m_exposure));
            }
        }
    }

    graph.Reset();
    for (uint32_t index = 0; index < 2; ++index)
    {
        colors[index].Reset();
        scene->DestroyView(views[index]);
    }

    renderer.DestroyScene(scene);
    Renderer::Shutdown();
    pipelines.Reset();
    device->WaitIdle();
}
