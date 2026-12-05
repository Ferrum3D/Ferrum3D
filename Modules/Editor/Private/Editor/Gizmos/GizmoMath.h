#pragma once
#include <Editor/Gizmos.h>

//! Screen-space picking, ray math and styles shared by the gizmo tools.
namespace FE::Editor::Gizmos
{
    //! Handles are this many pixels wide for the mouse, at a DPI scale of one.
    inline constexpr float kHandlePickDistance = 8.0f;
    inline constexpr float kCenterPickRadius = 12.0f;

    //! Rings are picked and grabbed at this many points.
    inline constexpr uint32_t kRingSegments = 64;


    //! @brief The pixel of the viewport that shows a world point; false behind the camera.
    bool Project(Vector3 point, const GizmoViewport& viewport, Vector2& screen);

    [[nodiscard]] GizmoRay GetMouseRay(const GizmoViewport& viewport, Vector2 mouse);

    //! @brief The point of the line through origin along a unit axis that is closest to the ray.
    bool IntersectAxis(const GizmoRay& ray, Vector3 origin, Vector3 axis, Vector3& result);

    bool IntersectPlane(const GizmoRay& ray, Vector3 point, Vector3 normal, Vector3& result);

    [[nodiscard]] Vector3 ToParentDirection(const Matrix4x4& worldToParent, Vector3 direction);


    using AxisDistanceFunc = float (*)(const GizmoFrame& frame, uint32_t axis, const GizmoViewport& viewport, Vector2 mouse);

    //! @brief Screen distance from the mouse to an axis handle, ignoring the part hidden behind the center handle.
    [[nodiscard]] float GetAxisDistance(const GizmoFrame& frame, uint32_t axis, const GizmoViewport& viewport, Vector2 mouse);

    //! @brief Screen distance from the mouse to the ring around an axis.
    [[nodiscard]] float GetRingDistance(const GizmoFrame& frame, uint32_t axis, const GizmoViewport& viewport, Vector2 mouse);

    //! @brief The center handle when the mouse is over it, otherwise the closest axis handle within the pick distance.
    [[nodiscard]] int32_t PickHandle(const GizmoFrame& frame, const GizmoViewport& viewport, Vector2 mouse,
                                     AxisDistanceFunc getDistance, bool hasCenter);


    //! @brief Places a mesh modeled along +X on an axis: X maps to the axis and Y, Z to the next two axes.
    [[nodiscard]] Matrix4x4 GetHandleMatrix(const GizmoFrame& frame, uint32_t axis);

    //! @brief Style of an axis or center handle; handles stay visible behind scene geometry.
    [[nodiscard]] Graphics::DebugDraw::Style GetHandleStyle(int32_t handle, int32_t hotHandle);

    //! @brief Style of the feedback lines of a drag along an axis.
    [[nodiscard]] Graphics::DebugDraw::Style GetGuideStyle(uint32_t axis);
} // namespace FE::Editor::Gizmos
