#include <Editor/GizmoAssets.h>
#include <Editor/Gizmos/GizmoMath.h>
#include <limits>

namespace FE::Editor
{
    namespace
    {
        //! The point of the ring around an axis closest to the mouse on screen, as a direction from the center.
        Vector3 FindGrabDirection(const GizmoFrame& frame, const uint32_t axis, const GizmoViewport& viewport,
                                  const Vector2 mouse)
        {
            const Vector3 tangentX = frame.m_axes[(axis + 1) % 3];
            const Vector3 tangentY = frame.m_axes[(axis + 2) % 3];

            float closest = std::numeric_limits<float>::max();
            Vector3 result = tangentX;
            for (uint32_t segment = 0; segment < Gizmos::kRingSegments; ++segment)
            {
                const float angle =
                    2.0f * Constants::kPI * static_cast<float>(segment) / static_cast<float>(Gizmos::kRingSegments);
                const Vector3 direction = tangentX * Math::Cos(angle) + tangentY * Math::Sin(angle);
                Vector2 screen;
                if (!Gizmos::Project(frame.m_center + direction * frame.m_length, viewport, screen))
                    continue;

                const float distance = Math::Length(screen - mouse);
                if (distance < closest)
                {
                    closest = distance;
                    result = direction;
                }
            }

            return result;
        }
    } // namespace


    void RotateGizmo::LoadMeshes()
    {
        m_ring.Load(GizmoAssets::kRotateRing);
    }


    void RotateGizmo::ReleaseMeshes()
    {
        m_ring.Release();
    }


    int32_t RotateGizmo::HitTest(const GizmoFrame& frame, const GizmoViewport& viewport, const Vector2 mouse) const
    {
        return Gizmos::PickHandle(frame, viewport, mouse, Gizmos::GetRingDistance, false);
    }


    bool RotateGizmo::BeginDrag(const GizmoDragStart& drag, const GizmoViewport& viewport)
    {
        const GizmoFrame& frame = drag.m_frame;
        const Vector3 axis = frame.m_axes[drag.m_handle];
        m_grabDirection = FindGrabDirection(frame, drag.m_handle, viewport, drag.m_mouse);
        m_angle = 0.0f;

        // A positive rotation about the axis moves the grabbed point along cross(axis, direction).
        constexpr float kStep = 0.01f;
        const Vector3 grabPoint = frame.m_center + m_grabDirection * frame.m_length;
        const Vector3 tangent = Math::Cross(axis, m_grabDirection) * frame.m_length;
        Vector2 start;
        Vector2 end;
        if (!Gizmos::Project(grabPoint, viewport, start) || !Gizmos::Project(grabPoint + tangent * kStep, viewport, end))
            return false;

        m_pixelsPerRadian = (end - start) / kStep;
        return Math::Dot(m_pixelsPerRadian, m_pixelsPerRadian) >= 1e-4f;
    }


    bool RotateGizmo::UpdateDrag(const GizmoDragStart& drag, const GizmoViewport&, const Vector2 mouse, GizmoEdit& edit)
    {
        const float angle = Math::Dot(mouse - drag.m_mouse, m_pixelsPerRadian) / Math::Dot(m_pixelsPerRadian, m_pixelsPerRadian);
        if (angle == m_angle)
            return false;

        m_angle = angle;
        const Vector3 axis = Math::Normalize(Gizmos::ToParentDirection(drag.m_worldToParent, drag.m_frame.m_axes[drag.m_handle]));
        const Transform& start = drag.m_local;
        const Quaternion rotation = Math::Normalize(Quaternion::AxisAngle(axis, m_angle) * start.Rotation());
        edit.m_local = Transform::Create(start.Translation(), rotation, start.Scale());
        return true;
    }


    void RotateGizmo::Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, const int32_t hotHandle) const
    {
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            const auto style = Gizmos::GetHandleStyle(static_cast<int32_t>(axis), hotHandle);
            if (!m_ring.Draw(debugDraw, frame, axis, style))
                debugDraw.DrawCircle(frame.m_center, frame.m_axes[axis], frame.m_length, style, Gizmos::kRingSegments);
        }
    }


    void RotateGizmo::DrawDragFeedback(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoDragStart& drag) const
    {
        // The grabbed point and the angle swept from it.
        const GizmoFrame& frame = drag.m_frame;
        const auto style = Gizmos::GetGuideStyle(drag.m_handle);
        const Vector3 axis = frame.m_axes[drag.m_handle];
        debugDraw.DrawLine(frame.m_center, frame.m_center + m_grabDirection * frame.m_length, style);
        debugDraw.DrawArc(frame.m_center, axis, m_grabDirection, frame.m_length * 0.5f, m_angle, style);
    }
} // namespace FE::Editor
