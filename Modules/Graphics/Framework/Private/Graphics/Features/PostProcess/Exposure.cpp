#include <Core/Time/BaseTime.h>
#include <Graphics/Core/GraphicsQueue.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Core/ResourcePool.h>
#include <Graphics/Features/PostProcess/Exposure.h>
#include <Graphics/Renderer.h>
#include <Graphics/Scene/RenderViewData.h>
#include <Shaders/Passes/Exposure/Exposure.h>
#include <cmath>
#include <cstring>

namespace FE::Graphics::Exposure
{
    namespace
    {
        FE_COMPUTE_PIPELINE_SET(ClearPipeline, "Shaders/Passes/Exposure/Clear.cs.hlsl");
        FE_COMPUTE_PIPELINE_SET(HistogramPipeline, "Shaders/Passes/Exposure/Histogram.cs.hlsl");
        FE_COMPUTE_PIPELINE_SET(ReducePipeline, "Shaders/Passes/Exposure/Reduce.cs.hlsl");
    } // namespace


    void Settings::Blend(const Settings& source, const float weight)
    {
        m_automatic.Blend(source.m_automatic, weight);
        m_manualEV100.Blend(source.m_manualEV100, weight);
        m_compensation.Blend(source.m_compensation, weight);
        m_minEV100.Blend(source.m_minEV100, weight);
        m_maxEV100.Blend(source.m_maxEV100, weight);
        m_adaptationSpeedUp.Blend(source.m_adaptationSpeedUp, weight);
        m_adaptationSpeedDown.Blend(source.m_adaptationSpeedDown, weight);
        m_lowPercentile.Blend(source.m_lowPercentile, weight);
        m_highPercentile.Blend(source.m_highPercentile, weight);
        m_histogramMinEV100.Blend(source.m_histogramMinEV100, weight);
        m_histogramMaxEV100.Blend(source.m_histogramMaxEV100, weight);
    }


    Rtti::TypeID Settings::GetModuleType() const
    {
        return PostProcessModule::TypeID;
    }


    Rc<Graphics::PostProcessModule> Settings::CreateModule(PostProcessViewModule* parent) const
    {
        return Memory::DefaultNew<PostProcessModule>(parent);
    }


    Rc<PostProcessSettings> Settings::Clone() const
    {
        return Memory::DefaultNew<Settings>(*this);
    }


    float EV100ToExposure(const float ev100, const float compensation)
    {
        return std::exp2(Math::Clamp(compensation - ev100, -32.0f, 24.0f)) / 1.2f;
    }


    float AdaptEV100(const float current, const float target, const float deltaTime, const float speedUp, const float speedDown)
    {
        const float speed = Math::Max(target > current ? speedUp : speedDown, 0.0f);
        return current + (target - current) * (1 - std::exp(-speed * Math::Max(deltaTime, 0.0f)));
    }


    PostProcessModule::PostProcessModule(PostProcessViewModule* parent)
        : Graphics::PostProcessModule(parent)
    {
    }


    void PostProcessModule::ConsumeReadback()
    {
        for (Slot& slot : m_slots)
        {
            if (!slot.m_pending || !slot.m_fence.IsReady())
                continue;

            if (slot.m_sequence > m_consumedSequence)
            {
                const void* mapped = slot.m_buffer->Map();
                slot.m_buffer->InvalidateMappedRange(0, sizeof(Readback));
                std::memcpy(&m_readback, mapped, sizeof(Readback));
                slot.m_buffer->Unmap();
                m_consumedSequence = slot.m_sequence;
                m_hasReadback = std::isfinite(m_readback.m_meteredEV100);
            }

            slot.m_pending = false;
        }
    }


    void PostProcessModule::DiscardReadbacks()
    {
        m_consumedSequence = m_sequence;
        m_hasReadback = false;
    }


    void PostProcessModule::BeginFrame(Core::FrameGraph&, Core::FrameGraphBlackboard&, ViewRenderSetup& setup)
    {
        ConsumeReadback();

        // Metering stops in manual mode, so anything measured before it must not steer adaptation afterwards.
        if (!m_settings.m_automatic.m_value)
            DiscardReadbacks();

        const uint64_t ticks = Platform::GetTicks();
        const float deltaTime = m_previousTicks == 0
            ? 0
            : Math::Clamp(static_cast<float>((ticks - m_previousTicks) * Platform::GetSecondsPerTick()), 0.0f, 1.0f);
        m_previousTicks = ticks;

        const float minimum = Math::Clamp(m_settings.m_minEV100.m_value, -24.0f, 32.0f);
        const float maximum = Math::Clamp(m_settings.m_maxEV100.m_value, minimum, 32.0f);
        // A frame without a single lit pixel says nothing about the scene; hold the current exposure through it.
        const bool hasMeteredLuminance = m_hasReadback && m_readback.m_sampleCount > 0;
        if (!m_initialized || !m_settings.m_automatic.m_value)
        {
            m_ev100 = Math::Clamp(m_settings.m_manualEV100.m_value, -24.0f, 32.0f);
        }
        else if (hasMeteredLuminance)
        {
            const float target = Math::Clamp(m_readback.m_meteredEV100, minimum, maximum);
            m_ev100 = AdaptEV100(m_ev100,
                                 target,
                                 deltaTime,
                                 m_settings.m_adaptationSpeedUp.m_value,
                                 m_settings.m_adaptationSpeedDown.m_value);
        }

        const float compensation = Math::Clamp(m_settings.m_compensation.m_value, -16.0f, 16.0f);
        const float exposure = EV100ToExposure(m_ev100, compensation);
        setup.m_constants->m_exposure = PackedVector4F(exposure, exposure, 0, 0);
        m_initialized = true;
    }


    void PostProcessModule::AddPreUpscalePasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard)
    {
        if (!m_settings.m_automatic.m_value || blackboard.Contains<ViewColorOverride>())
            return;

        Core::ComputePipeline* clear = ClearPipeline::GetPipeline();
        Core::ComputePipeline* histogram = HistogramPipeline::GetPipeline();
        Core::ComputePipeline* reduce = ReducePipeline::GetPipeline();
        if (!clear || !histogram || !reduce || !clear->IsReady() || !histogram->IsReady() || !reduce->IsReady())
            return;

        Slot* available = nullptr;
        for (Slot& slot : m_slots)
        {
            if (!slot.m_pending)
            {
                available = &slot;
                break;
            }
        }

        if (!available)
            return;

        // An unwritten main color holds only the cleared background and carries no scene luminance.
        const auto& view = blackboard.Get<RendererViewData>();
        if (!view.m_isMainColorWritten)
            return;

        auto bins = Core::Buffer::CreateStructured<uint32_t>(graph.GetDevice(), "ExposureHistogram", kHistogramBinCount + 4);
        Constants constants{};
        constants.m_histogram = graph.GetUAV(bins.Get());
        graph.AddDispatch("ClearExposureHistogram", clear, constants, 1);

        constants.m_input = graph.GetSRV(view.m_mainColorTarget);
        constants.m_resolution = view.m_mainColorTarget->GetDesc().GetSize2D();
        constants.m_preExposure = blackboard.Get<ViewData>().m_exposure.y;
        constants.m_minEV100 = Math::Clamp(m_settings.m_histogramMinEV100.m_value, -24.0f, 31.0f);
        constants.m_maxEV100 = Math::Clamp(m_settings.m_histogramMaxEV100.m_value, constants.m_minEV100 + 0.01f, 32.0f);
        graph.AddDispatch("BuildExposureHistogram", histogram, constants, Math::CeilDivide(constants.m_resolution, 16u));

        constants.m_input = {};
        constants.m_lowPercentile = Math::Clamp(m_settings.m_lowPercentile.m_value, 0.0f, 0.999f);
        constants.m_highPercentile = Math::Clamp(m_settings.m_highPercentile.m_value, constants.m_lowPercentile + 0.001f, 1.0f);
        constants.m_minExposureEV100 = Math::Clamp(m_settings.m_minEV100.m_value, -24.0f, 32.0f);
        constants.m_maxExposureEV100 = Math::Clamp(m_settings.m_maxEV100.m_value, constants.m_minExposureEV100, 32.0f);
        constants.m_compensation = Math::Clamp(m_settings.m_compensation.m_value, -16.0f, 16.0f);
        graph.AddDispatch("ReduceExposureHistogram", reduce, constants, 1);

        if (!available->m_buffer)
        {
            available->m_buffer = Core::Buffer::CreateByteAddress(graph.GetDevice(), "ExposureReadback", sizeof(Readback));
            Core::ResourceCommitParams commit;
            commit.m_memory = Core::ResourceMemory::kHostRandomAccess;
            commit.m_bindFlags = Core::BarrierAccessFlags::kCopyDest;
            Renderer::Get().GetResourcePool()->CommitBufferMemory(available->m_buffer.Get(), commit);
        }

        graph.AddCopyPass(Core::BufferView(available->m_buffer.Get()), Core::BufferView(bins.Get()));
        available->m_fence = Renderer::Get().GetGraphicsQueue()->GetCurrentFence();
        available->m_sequence = ++m_sequence;
        available->m_pending = true;
    }
} // namespace FE::Graphics::Exposure
