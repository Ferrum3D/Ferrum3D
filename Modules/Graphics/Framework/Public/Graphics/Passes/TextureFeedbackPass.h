#pragma once
#include <Graphics/Core/Buffer.h>
#include <Graphics/Scene/View.h>
#include <Shaders/Streaming/VisibilityTextureFeedback.h>

namespace FE::Graphics::TextureFeedback
{
    //! The feedback buffer of the texture streamer for the current frame, shared by every view that records feedback.
    struct PassData final
    {
        Core::StructuredBufferPtr<uint32_t> m_buffer;

        //! Selects the pixel of each 4x4 block that records feedback in this frame.
        uint32_t m_phase = 0;
    };


    //! Geometry of each visibility object type. Scene modules fill in their entries while they prepare the view.
    struct Sources final
    {
        festd::array<TextureFeedbackSource, 1u << (32 - Visibility::kObjectTypeShift)> m_sources{};
    };


    //! Records which texture tiles the view samples, so that the texture streamer keeps them resident.
    struct ViewModule final : public ViewModuleBase
    {
        FE_RTTI("860A388E-5B92-45E7-9B07-E17BE138A869");

        explicit ViewModule(View* view);
        ~ViewModule() override;
        void Update(Core::FrameGraphBlackboard& blackboard) override;

    private:
        void DoRelease() override;
    };


    void AddPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);
} // namespace FE::Graphics::TextureFeedback
