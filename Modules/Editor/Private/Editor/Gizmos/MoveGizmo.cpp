#include <Editor/GizmoAssets.h>
#include <Editor/Gizmos/GizmoMath.h>

namespace FE::Editor
{
    void MoveGizmo::LoadMeshes()
    {
        m_arrow.Load(GizmoAssets::kTranslateArrow);
        m_center.Load(GizmoAssets::kCenterSphere);
    }


    void MoveGizmo::ReleaseMeshes()
    {
        m_arrow.Release();
        m_center.Release();
    }


    int32_t MoveGizmo::HitTest(const GizmoFrame& frame, const GizmoViewport& viewport, const Vector2 mouse) const
    {
        return Gizmos::PickHandle(frame, viewport, mouse, Gizmos::GetAxisDistance, true);
    }


    bool MoveGizmo::BeginDrag(const GizmoDragStart& drag, const GizmoViewport& viewport)
    {
        if (!GetDragPoint(drag, Gizmos::GetMouseRay(viewport, drag.m_mouse), m_startPoint))
            return false;

        m_lastPoint = m_startPoint;
        return true;
    }


    bool MoveGizmo::UpdateDrag(const GizmoDragStart& drag, const GizmoViewport& viewport, const Vector2 mouse, GizmoEdit& edit)
    {
        Vector3 point;
        if (!GetDragPoint(drag, Gizmos::GetMouseRay(viewport, mouse), point) || Math::CmpEqual(point, m_lastPoint))
            return false;

        m_lastPoint = point;
        const Vector3 motion = Gizmos::ToParentDirection(drag.m_worldToParent, point - m_startPoint);
        const Transform& start = drag.m_local;
        edit.m_local = Transform::Create(start.Translation() + motion, start.Rotation(), start.Scale());
        return true;
    }


    void MoveGizmo::Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, const int32_t hotHandle) const
    {
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            const auto style = Gizmos::GetHandleStyle(static_cast<int32_t>(axis), hotHandle);
            if (!m_arrow.Draw(debugDraw, frame, axis, style))
                debugDraw.DrawLine(frame.m_center, frame.m_center + frame.m_axes[axis] * frame.m_length, style);
        }

        const auto centerStyle = Gizmos::GetHandleStyle(kCenterHandle, hotHandle);
        if (!m_center.Draw(debugDraw, frame, 0, centerStyle))
            debugDraw.DrawSphere(frame.m_center, frame.m_length * 0.07f, centerStyle);
    }


    void MoveGizmo::DrawDragFeedback(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoDragStart& drag) const
    {
        if (drag.m_handle == kCenterHandle)
            return;

        // The line the entity moves along.
        const GizmoFrame& frame = drag.m_frame;
        const Vector3 extent = frame.m_axes[drag.m_handle] * (frame.m_length * 50.0f);
        debugDraw.DrawLine(frame.m_center - extent, frame.m_center + extent, Gizmos::GetGuideStyle(drag.m_handle));
    }


    bool MoveGizmo::GetDragPoint(const GizmoDragStart& drag, const GizmoRay& ray, Vector3& result)
    {
        const GizmoFrame& frame = drag.m_frame;
        if (drag.m_handle == kCenterHandle)
            return Gizmos::IntersectPlane(ray, frame.m_center, Math::Normalize(frame.m_center - ray.m_origin), result);

        return Gizmos::IntersectAxis(ray, frame.m_center, frame.m_axes[drag.m_handle], result);
    }
} // namespace FE::Editor
