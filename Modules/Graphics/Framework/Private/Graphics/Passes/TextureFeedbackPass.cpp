#include <Graphics/Assets/TextureStreamer.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Passes/RendererPassCommon.h>
#include <Graphics/Passes/TextureFeedbackPass.h>
#include <Graphics/Passes/VisibilityPass.h>
#include <Graphics/Renderer.h>
#include <Shaders/Streaming/VisibilityTextureFeedback.h>

namespace FE::Graphics::TextureFeedback
{
    namespace
    {
        FE_COMPUTE_PIPELINE_SET(VisibilityTextureFeedbackPipeline, "Shaders/Streaming/VisibilityTextureFeedback.cs.hlsl");
    }


    ViewModule::ViewModule(View* view)
        : ViewModuleBase(view)
    {
    }


    ViewModule::~ViewModule() = default;


    void ViewModule::DoRelease()
    {
        Memory::DefaultDelete(this);
    }


    void ViewModule::Update(Core::FrameGraphBlackboard& blackboard)
    {
        const TextureStreamer* streamer = Renderer::Get().GetTextureStreamer();
        if (streamer == nullptr)
            return;

        // Frames whose feedback readbacks are all in flight record no feedback.
        const Core::StructuredBufferPtr<uint32_t> buffer = streamer->GetFrameFeedback();
        if (buffer == nullptr)
            return;

        PassData& data = blackboard.Add<PassData>();
        data.m_buffer = buffer;
        data.m_phase = streamer->GetFeedbackPhase();
        blackboard.Add<Sources>();
    }


    void AddPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard)
    {
        const auto* data = blackboard.TryGet<PassData>();
        const auto* visibility = blackboard.TryGet<Visibility::Output>();
        if (data == nullptr || visibility == nullptr)
            return;

        const Sources& sources = blackboard.Get<Sources>();
        VisibilityTextureFeedbackConstants constants{};
        constants.m_visibility = graph.GetSRV(visibility->m_target.Get());
        constants.m_output = graph.GetUAV(data->m_buffer);
        constants.m_sources = graph.CreateConstantsArray(festd::span<const TextureFeedbackSource>(sources.m_sources));
        constants.m_view = blackboard.Get<RendererViewData>().m_constants;
        constants.m_resolution = visibility->m_target->GetDesc().GetSize2D();
        constants.m_phase = data->m_phase;

        // One thread per 4x4 pixel block.
        const Vector2UInt blocks = Math::CeilDivide(constants.m_resolution, kTextureFeedbackBlockSize);
        graph.AddDispatch("VisibilityTextureFeedback",
                          VisibilityTextureFeedbackPipeline::GetPipeline(),
                          constants,
                          Math::CeilDivide(blocks, 8u));
    }
} // namespace FE::Graphics::TextureFeedback
