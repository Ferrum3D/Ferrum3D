#pragma once
#include <Graphics/Features/PostProcess/PostProcess.h>

namespace FE::Graphics::ColorGrading
{
    struct Settings final : PostProcessSettings
    {
        FE_RTTI("2BA3EC6B-48ED-4C19-AEEA-2D2ADF219E2F");
        FE_RTTI_Reflect();
        FE_RTTI_Serialize();

        FloatOverride m_saturation{ false, 1 };

        void Blend(const Settings& source, float weight);
        Rtti::TypeID GetModuleType() const override;
        Rc<Graphics::PostProcessModule> CreateModule(PostProcessViewModule* parent) const override;
        Rc<PostProcessSettings> Clone() const override;

    private:
        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }
    };


    //! Resolved grading published for the tonemap output pass, which applies it without a pass of its own.
    struct Output final
    {
        float m_saturation = 1;
    };


    struct PostProcessModule final : public Graphics::PostProcessModule
    {
        FE_RTTI("D2625B1D-6669-4935-BA32-BA92F5E93F9A");

        explicit PostProcessModule(PostProcessViewModule* parent);

        void Update(Core::FrameGraphBlackboard& blackboard) override;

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
        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        Settings m_settings;
    };
} // namespace FE::Graphics::ColorGrading
