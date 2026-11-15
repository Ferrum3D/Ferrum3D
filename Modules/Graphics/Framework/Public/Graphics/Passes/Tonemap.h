#pragma once
#include <Graphics/Scene/View.h>

namespace FE::Graphics::Tonemap
{
    //! @brief Map the HDR output color of a scene view onto its presentation output.
    struct ViewModule final : public ViewModuleBase
    {
        FE_RTTI("93BC5B9C-7B1C-4829-BFC7-98475F8D91BD");

        explicit ViewModule(View* view);
        ~ViewModule() override;
        void Update(Core::FrameGraphBlackboard& blackboard) override;

    private:
        void DoRelease() override;
    };


    //! @brief Tonemap the output color target into the acquired ViewOutput.
    void AddOutputPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);
} // namespace FE::Graphics::Tonemap
