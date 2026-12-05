#pragma once
#include <Framework/Entities/EntityWorld.h>
#include <Graphics/Scene/View.h>

namespace FE::Editor
{
    //! @brief Draw the range of local lights with the debug drawer of the editor view.
    //!
    //! Point lights show a sphere and spot lights their inner and outer cones, in the color of the light. Parts behind scene
    //! geometry stay faintly visible, and the selected light is drawn brighter.
    struct LightVisualizationSystem final : public Framework::WorldSystem
    {
        FE_RTTI("8F3D4DA1-69F8-44B5-B812-2414B1D56D09");

        void Update(Framework::EntityUpdateContext& context) override;

        Framework::EntityID m_selected;
        Graphics::View* m_view = nullptr;
    };
} // namespace FE::Editor
