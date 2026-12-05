#include <Core/Math/Colorimetry.h>
#include <Editor/LightVisualizationSystem.h>
#include <Framework/Entities/Query.h>
#include <GameFramework/Components/LightComponents.h>
#include <GameFramework/Components/TransformComponents.h>
#include <GameFramework/Phases.h>
#include <Graphics/Features/DebugDraw/DebugDraw.h>

namespace FE::Editor
{
    namespace
    {
        constexpr float kOccludedOpacity = 0.25f;
        constexpr float kLineWidth = 1.25f;
        constexpr float kSelectedLineWidth = 2.5f;


        //! The hue of the light at full brightness, encoded for the nonlinear output like UI colors.
        Color4F GetDisplayColor(const Graphics::LocalLightParameters& light)
        {
            const PackedVector3F linear = light.GetLinearColor();
            const float brightest = Math::Max(linear.x, Math::Max(linear.y, linear.z));
            if (brightest <= 0.0f)
                return Color4F(1.0f, 1.0f, 1.0f, 1.0f);

            return Color4F(Math::LinearToSrgb(linear.x / brightest),
                           Math::LinearToSrgb(linear.y / brightest),
                           Math::LinearToSrgb(linear.z / brightest),
                           1.0f);
        }


        Graphics::DebugDraw::Style GetStyle(const Graphics::LocalLightParameters& light, const bool isSelected)
        {
            Graphics::DebugDraw::Style style;
            style.m_color = GetDisplayColor(light);
            style.m_color.a = isSelected ? 1.0f : 0.7f;
            style.m_lineWidth = isSelected ? kSelectedLineWidth : kLineWidth;
            style.m_occludedOpacity = kOccludedOpacity;
            return style;
        }
    } // namespace


    void LightVisualizationSystem::Update(Framework::EntityUpdateContext& context)
    {
        if (m_view == nullptr)
            return;

        auto* debugDraw = m_view->GetModules().TryFind<Graphics::DebugDraw::ViewModule>();
        if (debugDraw == nullptr)
            return;

        const Framework::EntityID selected = m_selected;
        const auto drawPointLight = [debugDraw, selected](const Framework::Entity& entity,
                                                          const GameFramework::PointLightComponent& light,
                                                          const GameFramework::WorldTransformComponent& transform) {
            if (!light.Validate())
                return;

            const auto style = GetStyle(light.m_parameters, entity.GetID() == selected);
            debugDraw->DrawSphere(transform.m_world.GetTranslation(), light.m_parameters.m_range, style);
        };

        // Spot lights emit along local +Z.
        const auto drawSpotLight = [debugDraw, selected](const Framework::Entity& entity,
                                                         const GameFramework::SpotLightComponent& light,
                                                         const GameFramework::WorldTransformComponent& transform) {
            if (!light.Validate())
                return;

            const Matrix4x4 world = Matrix3x4::ToMatrix4x4(transform.m_world);
            const Vector3 direction = Vector4::GetXYZ(world.m_rows[2]);
            if (Math::LengthSquared(direction) < 1e-12f)
                return;

            const Vector3 apex = transform.m_world.GetTranslation();
            auto style = GetStyle(light.m_parameters, entity.GetID() == selected);
            debugDraw->DrawCone(apex, direction, light.m_parameters.m_range, light.m_outerAngle, style);

            style.m_color.a *= 0.5f;
            style.m_lineWidth = kLineWidth;
            debugDraw->DrawCone(apex, direction, light.m_parameters.m_range, light.m_innerAngle, style);
        };

        const auto points =
            Framework::Query<const GameFramework::PointLightComponent, const GameFramework::WorldTransformComponent>::Create()
                .SetExecutionPolicy(Framework::ExecutionPolicy::kMainThread)
                .Traverse(context, GameFramework::Phases::GraphicsExtraction, drawPointLight);

        Framework::Query<const GameFramework::SpotLightComponent, const GameFramework::WorldTransformComponent>::Create()
            .SetPrerequisites({ points })
            .SetExecutionPolicy(Framework::ExecutionPolicy::kMainThread)
            .Traverse(context, GameFramework::Phases::GraphicsExtraction, drawSpotLight);
    }
} // namespace FE::Editor
