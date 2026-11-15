#include <Graphics/Core/FrameGraph/Blackboard.h>
#include <Graphics/Core/FrameGraph/FrameGraph.h>
#include <Graphics/Core/FrameGraph/FrameGraphPass.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Features/PostProcess/ColorGrading.h>
#include <Graphics/Passes/Tonemap.h>
#include <Graphics/Scene/RenderViewData.h>
#include <Shaders/Passes/Tonemap/Tonemap.h>
#include <Shaders/Scene/ViewData.h>

namespace FE::Graphics::Tonemap
{
    namespace
    {
        //! Targets are UNORM in the sRGB nonlinear presentation color space.
        struct TonemapPipeline final : public Core::GraphicsPipelineVariantSet
        {
            FE_SHADER_SPEC(ColorTargetFormat, Core::Format::kR8G8B8A8_UNORM, Core::Format::kB8G8R8A8_UNORM);
            using Specializer = Core::ShaderSpecializer<ColorTargetFormat>;

            FE_DECLARE_PIPELINE_SET(TonemapPipeline, Specializer);

        private:
            void SetupRequest(const uint32_t variantIndex, Core::GraphicsPipelineRequest& request) override
            {
                const Specializer specializer(variantIndex);

                request.m_desc.SetTopology(Core::PrimitiveTopology::kTriangleList)
                    .SetPixelShader("Shaders/Passes/Tonemap/Tonemap.ps.hlsl")
                    .SetVertexShader("Shaders/Passes/Tonemap/Tonemap.vs.hlsl")
                    .SetRTVFormat(specializer.Get<ColorTargetFormat>());
            }
        };
        FE_IMPLEMENT_PIPELINE_SET(TonemapPipeline);
    } // namespace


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
        blackboard.Add<ViewModule*>(this);
    }


    void AddOutputPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard)
    {
        if (!blackboard.Contains<ViewModule*>())
            return;

        const RendererViewData& view = blackboard.Get<RendererViewData>();
        ViewOutput& output = blackboard.Get<ViewOutput>();

        TonemapPipeline::Specializer specializer;
        specializer.Set<TonemapPipeline::ColorTargetFormat>(output.m_target.GetBaseDesc().m_imageFormat);

        auto* passDesc = graph.AllocatePassData<PassDesc>();
        passDesc->m_colorTarget = output.m_target;
        passDesc->m_pipeline = TonemapPipeline::GetPipeline(specializer);
        passDesc->m_constants.m_input = graph.GetSRV(Core::TextureView::Create(view.m_outputColorTarget));
        passDesc->m_constants.m_sampler = graph.GetSampler(Core::SamplerState::kLinearClamp);
        passDesc->m_constants.m_exposureScale = 1.0f;
        passDesc->m_constants.m_saturation = 1.0f;

        // Debug visualizations are display-referred and bypass exposure and grading.
        if (!blackboard.Contains<ViewColorOverride>())
        {
            const PackedVector4F exposure = blackboard.Get<ViewData>().m_exposure;
            passDesc->m_constants.m_exposureScale = exposure.x / exposure.y;

            if (const auto* grading = blackboard.TryGet<ColorGrading::Output>())
                passDesc->m_constants.m_saturation = grading->m_saturation;
        }

        graph.AddDrawPass("Tonemap", passDesc, 6);
        output.m_isInitialized = true;
    }
} // namespace FE::Graphics::Tonemap
