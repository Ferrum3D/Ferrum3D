#include <Editor/GizmoAssets.h>
#include <Editor/Gizmos/GizmoMath.h>
#include <GameFramework/Components/TransformComponents.h>
#include <imgui.h>

namespace FE::Editor
{
    namespace
    {
        //! Pixels of mouse motion that double the scale with the center handle.
        constexpr float kCenterScalePixels = 100.0f;
        constexpr float kMinScaleFactor = 0.01f;
    } // namespace


    void ScaleGizmo::LoadMeshes()
    {
        m_handle.Load(GizmoAssets::kScaleHandle);
        m_center.Load(GizmoAssets::kCenterCube);
    }


    void ScaleGizmo::ReleaseMeshes()
    {
        m_handle.Release();
        m_center.Release();
    }


    void ScaleGizmo::GetAxes(const Framework::Entity& entity, const Matrix4x4& world, Vector3 (&axes)[3]) const
    {
        GizmoTool::GetAxes(entity, world, axes);
        if (!entity.FindComponent<const GameFramework::NonUniformScaleComponent>())
            return;

        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            const Vector3 localAxis = Vector4::GetXYZ(world.m_rows[axis]);
            if (Math::LengthSquared(localAxis) > 1e-12f)
                axes[axis] = Math::Normalize(localAxis);
        }
    }


    int32_t ScaleGizmo::HitTest(const GizmoFrame& frame, const GizmoViewport& viewport, const Vector2 mouse) const
    {
        return Gizmos::PickHandle(frame, viewport, mouse, Gizmos::GetAxisDistance, true);
    }


    bool ScaleGizmo::BeginDrag(const GizmoDragStart& drag, const GizmoViewport& viewport)
    {
        m_lastFactor = 1.0f;
        if (drag.m_handle == kCenterHandle)
            return true;

        const GizmoFrame& frame = drag.m_frame;
        const GizmoRay ray = Gizmos::GetMouseRay(viewport, drag.m_mouse);
        if (!Gizmos::IntersectAxis(ray, frame.m_center, frame.m_axes[drag.m_handle], m_startPoint))
            return false;

        return Math::Abs(Math::Dot(m_startPoint - frame.m_center, frame.m_axes[drag.m_handle])) >= 1e-6f;
    }


    bool ScaleGizmo::UpdateDrag(const GizmoDragStart& drag, const GizmoViewport& viewport, const Vector2 mouse, GizmoEdit& edit)
    {
        float factor = 1.0f;
        if (!GetFactor(drag, viewport, mouse, factor) || factor == m_lastFactor)
            return false;

        m_lastFactor = factor;
        if (drag.m_handle != kCenterHandle && drag.m_hasScale)
        {
            edit.m_hasScale = true;
            edit.m_scale = drag.m_scale;
            edit.m_scale.m_values[drag.m_handle] *= factor;
            return true;
        }

        const Transform& start = drag.m_local;
        edit.m_local = Transform::Create(start.Translation(), start.Rotation(), start.Scale() * factor);
        return true;
    }


    void ScaleGizmo::Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, const int32_t hotHandle) const
    {
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            const auto style = Gizmos::GetHandleStyle(static_cast<int32_t>(axis), hotHandle);
            if (!m_handle.Draw(debugDraw, frame, axis, style))
                debugDraw.DrawLine(frame.m_center, frame.m_center + frame.m_axes[axis] * frame.m_length, style);
        }

        const auto centerStyle = Gizmos::GetHandleStyle(kCenterHandle, hotHandle);
        if (!m_center.Draw(debugDraw, frame, 0, centerStyle))
            debugDraw.DrawSphere(frame.m_center, frame.m_length * 0.07f, centerStyle);
    }


    //! The center handle scales with the mouse motion to the right and up; an axis handle by how far along the axis the
    //! grabbed point moved.
    bool ScaleGizmo::GetFactor(const GizmoDragStart& drag, const GizmoViewport& viewport, const Vector2 mouse,
                               float& factor) const
    {
        if (drag.m_handle == kCenterHandle)
        {
            const Vector2 motion = mouse - drag.m_mouse;
            const float pixels = (motion.x - motion.y) / ImGui::GetWindowDpiScale();
            factor = Math::Max(1.0f + pixels / kCenterScalePixels, kMinScaleFactor);
            return true;
        }

        const GizmoFrame& frame = drag.m_frame;
        const Vector3 axis = frame.m_axes[drag.m_handle];
        Vector3 point;
        if (!Gizmos::IntersectAxis(Gizmos::GetMouseRay(viewport, mouse), frame.m_center, axis, point))
            return false;

        const float start = Math::Dot(m_startPoint - frame.m_center, axis);
        factor = Math::Max(Math::Dot(point - frame.m_center, axis) / start, kMinScaleFactor);
        return true;
    }
} // namespace FE::Editor
