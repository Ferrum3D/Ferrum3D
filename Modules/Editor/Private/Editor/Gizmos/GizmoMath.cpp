#include <Editor/Gizmos/GizmoMath.h>
#include <Framework/UI/Theme.h>
#include <imgui.h>
#include <limits>

namespace FE::Editor::Gizmos
{
    namespace
    {
        Vector3 Unproject(const Matrix4x4& inverseViewProjection, const Vector2 ndc, const float depth)
        {
            const Vector4 point = Vector4(ndc.x, ndc.y, depth, 1.0f) * inverseViewProjection;
            return Vector4::GetXYZ(point) / point.w;
        }


        float DistanceToSegment(const Vector2 point, const Vector2 start, const Vector2 end)
        {
            const Vector2 segment = end - start;
            const float lengthSquared = Math::Dot(segment, segment);
            const float t =
                lengthSquared > 0.0f ? Math::Clamp(Math::Dot(point - start, segment) / lengthSquared, 0.0f, 1.0f) : 0.0f;
            return Math::Length(point - (start + segment * t));
        }


        Color4F ToColor(const ImU32 color)
        {
            return Color4F::FromBytes(static_cast<uint8_t>(color >> IM_COL32_R_SHIFT),
                                      static_cast<uint8_t>(color >> IM_COL32_G_SHIFT),
                                      static_cast<uint8_t>(color >> IM_COL32_B_SHIFT),
                                      static_cast<uint8_t>(color >> IM_COL32_A_SHIFT));
        }


        Color4F GetAxisColor(const uint32_t axis)
        {
            constexpr ImU32 kAxisColors[] = { UI::Colors::kAxisX, UI::Colors::kAxisY, UI::Colors::kAxisZ };
            return ToColor(kAxisColors[axis]);
        }
    } // namespace


    bool Project(const Vector3 point, const GizmoViewport& viewport, Vector2& screen)
    {
        const Vector4 clip = Vector4(point, 1) * viewport.m_view->GetViewProjectionMatrix();
        if (clip.w <= 0.001f)
            return false;

        const Vector2 normalized(clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f);
        screen = viewport.m_origin + normalized * viewport.m_size;
        return true;
    }


    //! Reverse-Z: the near plane is at depth one.
    GizmoRay GetMouseRay(const GizmoViewport& viewport, const Vector2 mouse)
    {
        const Vector2 normalized = (mouse - viewport.m_origin) / viewport.m_size;
        const Vector2 ndc(normalized.x * 2.0f - 1.0f, 1.0f - normalized.y * 2.0f);
        const Matrix4x4& inverseViewProjection = viewport.m_view->GetInverseViewProjectionMatrix();
        const Vector3 nearPoint = Unproject(inverseViewProjection, ndc, 1.0f);
        const Vector3 farPoint = Unproject(inverseViewProjection, ndc, 0.5f);
        return { nearPoint, Math::Normalize(farPoint - nearPoint) };
    }


    bool IntersectAxis(const GizmoRay& ray, const Vector3 origin, const Vector3 axis, Vector3& result)
    {
        const float alignment = Math::Dot(axis, ray.m_direction);
        const float denominator = 1.0f - alignment * alignment;
        if (denominator < 1e-4f)
            return false;

        const Vector3 offset = origin - ray.m_origin;
        const float t = (alignment * Math::Dot(ray.m_direction, offset) - Math::Dot(axis, offset)) / denominator;
        result = origin + axis * t;
        return true;
    }


    bool IntersectPlane(const GizmoRay& ray, const Vector3 point, const Vector3 normal, Vector3& result)
    {
        const float alignment = Math::Dot(ray.m_direction, normal);
        if (Math::Abs(alignment) < 1e-4f)
            return false;

        const float t = Math::Dot(point - ray.m_origin, normal) / alignment;
        if (t < 0.0f)
            return false;

        result = ray.m_origin + ray.m_direction * t;
        return true;
    }


    Vector3 ToParentDirection(const Matrix4x4& worldToParent, const Vector3 direction)
    {
        return Vector4::GetXYZ(Vector4(direction, 0.0f) * worldToParent);
    }


    float GetAxisDistance(const GizmoFrame& frame, const uint32_t axis, const GizmoViewport& viewport, const Vector2 mouse)
    {
        const Vector3 direction = frame.m_axes[axis] * frame.m_length;
        Vector2 start = Vector2::kZero;
        Vector2 end = Vector2::kZero;
        if (!Project(frame.m_center + direction * 0.2f, viewport, start))
            return std::numeric_limits<float>::max();

        if (!Project(frame.m_center + direction, viewport, end))
            return std::numeric_limits<float>::max();

        return DistanceToSegment(mouse, start, end);
    }


    float GetRingDistance(const GizmoFrame& frame, const uint32_t axis, const GizmoViewport& viewport, const Vector2 mouse)
    {
        const Vector3 tangentX = frame.m_axes[(axis + 1) % 3] * frame.m_length;
        const Vector3 tangentY = frame.m_axes[(axis + 2) % 3] * frame.m_length;

        float closest = std::numeric_limits<float>::max();
        Vector2 previous = Vector2::kZero;
        bool hasPrevious = false;
        for (uint32_t segment = 0; segment <= kRingSegments; ++segment)
        {
            const float angle = 2.0f * Constants::kPI * static_cast<float>(segment) / static_cast<float>(kRingSegments);
            const Vector3 point = frame.m_center + tangentX * Math::Cos(angle) + tangentY * Math::Sin(angle);
            Vector2 current = Vector2::kZero;
            const bool isVisible = Project(point, viewport, current);
            if (isVisible && hasPrevious)
                closest = Math::Min(closest, DistanceToSegment(mouse, previous, current));

            previous = current;
            hasPrevious = isVisible;
        }

        return closest;
    }


    int32_t PickHandle(const GizmoFrame& frame, const GizmoViewport& viewport, const Vector2 mouse,
                       const AxisDistanceFunc getDistance, const bool hasCenter)
    {
        const float dpiScale = ImGui::GetWindowDpiScale();

        Vector2 center = Vector2::kZero;
        const bool isCenterVisible = Project(frame.m_center, viewport, center);
        if (hasCenter && isCenterVisible && Math::Length(mouse - center) < kCenterPickRadius * dpiScale)
            return GizmoTool::kCenterHandle;

        int32_t result = GizmoTool::kNoHandle;
        float closest = kHandlePickDistance * dpiScale;
        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            const float distance = getDistance(frame, axis, viewport, mouse);
            if (distance < closest)
            {
                closest = distance;
                result = static_cast<int32_t>(axis);
            }
        }

        return result;
    }


    //! The meshes are modeled along +X in the source glTF; the importer mirrors X into the left-handed engine space, so they
    //! point along -X and the first row is negated to map them onto the axis.
    Matrix4x4 GetHandleMatrix(const GizmoFrame& frame, const uint32_t axis)
    {
        return Matrix4x4::FromRows(Vector4(frame.m_axes[axis] * -frame.m_length, 0.0f),
                                   Vector4(frame.m_axes[(axis + 1) % 3] * frame.m_length, 0.0f),
                                   Vector4(frame.m_axes[(axis + 2) % 3] * frame.m_length, 0.0f),
                                   Vector4(frame.m_center, 1.0f));
    }


    Graphics::DebugDraw::Style GetHandleStyle(const int32_t handle, const int32_t hotHandle)
    {
        Graphics::DebugDraw::Style style;
        style.m_occludedOpacity = 1.0f;
        style.m_lineWidth = 3.0f;
        if (handle == hotHandle)
            style.m_color = ToColor(UI::Colors::kGizmoHot);
        else if (handle == GizmoTool::kCenterHandle)
            style.m_color = Color4F(0.9f, 0.9f, 0.9f, 1.0f);
        else
            style.m_color = GetAxisColor(static_cast<uint32_t>(handle));

        return style;
    }


    Graphics::DebugDraw::Style GetGuideStyle(const uint32_t axis)
    {
        Graphics::DebugDraw::Style style;
        style.m_color = GetAxisColor(axis);
        style.m_color.a = 0.6f;
        style.m_occludedOpacity = 1.0f;
        style.m_lineWidth = 1.5f;
        return style;
    }
} // namespace FE::Editor::Gizmos
