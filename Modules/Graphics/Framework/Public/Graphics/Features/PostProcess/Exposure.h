#pragma once
#include <Graphics/Core/Fence.h>
#include <Graphics/Features/PostProcess/PostProcess.h>
#include <Shaders/Passes/Exposure/Exposure.h>

namespace FE::Graphics::Exposure
{
    struct Settings final : public PostProcessSettings
    {
        FE_RTTI("7A60A594-45AA-4C97-8E69-FCB9A2EEDEFC");
        FE_RTTI_Reflect();
        FE_RTTI_Serialize();

        BoolOverride m_automatic{ false, true };
        FloatOverride m_manualEV100{ false, 12 };
        FloatOverride m_compensation{ false, 0 };
        FloatOverride m_minEV100{ false, -10 };
        FloatOverride m_maxEV100{ false, 20 };
        //! Exponential response rates in inverse seconds; zero freezes adaptation.
        FloatOverride m_adaptationSpeedUp{ false, 3 };
        FloatOverride m_adaptationSpeedDown{ false, 1 };
        FloatOverride m_lowPercentile{ false, 0.02f };
        FloatOverride m_highPercentile{ false, 0.98f };
        FloatOverride m_histogramMinEV100{ false, -10 };
        FloatOverride m_histogramMaxEV100{ false, 20 };

        void Blend(const Settings& source, float weight);
        Rtti::TypeID GetModuleType() const override;
        Rc<PostProcessModule> CreateModule(PostProcessViewModule* parent) const override;
        Rc<PostProcessSettings> Clone() const override;

    private:
        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }
    };


    struct Readback final
    {
        uint32_t m_histogram[kHistogramBinCount]{};
        float m_meteredEV100 = 0;
        float m_targetEV100 = 0;
        float m_exposure = 1;
        uint32_t m_sampleCount = 0;
    };


    [[nodiscard]] float EV100ToExposure(float ev100, float compensation = 0);
    [[nodiscard]] float AdaptEV100(float current, float target, float deltaTime, float speedUp, float speedDown);


    struct PostProcessModule final : public Graphics::PostProcessModule
    {
        FE_RTTI("50B065CD-9AD6-4962-84F1-1DE2E71FF88B");

        explicit PostProcessModule(PostProcessViewModule* parent);
        void BeginFrame(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard, ViewRenderSetup& setup) override;
        void AddPreUpscalePasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard) override;

        [[nodiscard]] const Readback& GetReadback() const
        {
            return m_readback;
        }


        [[nodiscard]] float GetEV100() const
        {
            return m_ev100;
        }


        [[nodiscard]] bool HasReadback() const
        {
            return m_hasReadback;
        }


        [[nodiscard]] const Settings& GetSettings() const
        {
            return m_settings;
        }


        void ResetSettings() override
        {
            m_settings = Settings{};
        }


        void BlendSettings(const PostProcessSettings& settings, float weight) override
        {
            if (const auto* typed = Rtti::Cast<const Settings*>(&settings))
                m_settings.Blend(*typed, weight);
        }

    private:
        struct Slot final
        {
            Rc<Core::Buffer> m_buffer;
            Core::FenceSyncPoint m_fence;
            uint64_t m_sequence = 0;
            bool m_pending = false;
        };

        void ConsumeReadback();
        void DiscardReadbacks();

        Settings m_settings;

        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        Slot m_slots[3];
        Readback m_readback;
        uint64_t m_sequence = 0;
        uint64_t m_consumedSequence = 0;
        uint64_t m_previousTicks = 0;
        float m_ev100 = 0;
        bool m_initialized = false;
        bool m_hasReadback = false;
    };
} // namespace FE::Graphics::Exposure
