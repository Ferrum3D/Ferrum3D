#pragma once
#include <Core/IO/Assets.h>
#include <Framework/Entities/Entity.h>
#include <Framework/Entities/EntityCommandList.h>
#include <Graphics/Features/DebugDraw/DebugDraw.h>
#include <Graphics/Scene/View.h>

namespace FE::Editor
{
    enum class GizmoMode : uint32_t
    {
        kTranslate,
        kRotate,
        kScale,
    };


    //! @brief The latest result of a gizmo drag: a local transform, or a non-uniform scale when m_hasScale is set.
    struct GizmoEdit final
    {
        Framework::EntityID m_entity;
        Transform m_local;
        Vector3 m_scale;
        bool m_hasScale = false;
    };


    //! @brief A ray through a viewport pixel in world space.
    struct GizmoRay final
    {
        Vector3 m_origin;
        Vector3 m_direction;
    };


    //! @brief Where a view is shown on screen, in pixels.
    struct GizmoViewport final
    {
        const Graphics::View* m_view = nullptr;
        Vector2 m_origin;
        Vector2 m_size;
    };


    //! @brief The handles of the selected entity in world space, for the current frame.
    struct GizmoFrame final
    {
        Vector3 m_center;
        Vector3 m_axes[3];
        float m_length = 0.0f;
    };


    //! @brief What a drag starts from, captured when a handle is grabbed.
    struct GizmoDragStart final
    {
        int32_t m_handle = -1;
        //! The drag follows the handles where they were when it started; the entity moves under them as edits commit.
        GizmoFrame m_frame;
        Vector2 m_mouse;
        Transform m_local;
        //! The NonUniformScaleComponent of the entity, when m_hasScale is set.
        Vector3 m_scale;
        bool m_hasScale = false;
        //! Converts world directions to the parent space of the entity.
        Matrix4x4 m_worldToParent = Matrix4x4::kIdentity;
    };


    //! @brief A handle mesh, modeled along +X; until it is resident, handles are drawn with lines.
    struct GizmoMesh final
    {
        void Load(IO::AssetID id);
        void Release();

        //! @brief Draw the mesh along an axis of the frame; false when the mesh is not resident.
        bool Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, uint32_t axis,
                  const Graphics::DebugDraw::Style& style) const;

    private:
        IO::Asset<Graphics::MeshAsset> m_mesh;
    };


    //! @brief One kind of handles: picking, the edit a drag makes and drawing.
    struct GizmoTool
    {
        static constexpr int32_t kNoHandle = -1;
        //! Handles 0 to 2 are the axes.
        static constexpr int32_t kCenterHandle = 3;

        virtual void LoadMeshes() = 0;
        virtual void ReleaseMeshes() = 0;

        //! @brief Directions of the handles of an entity; the world axes unless the tool works along the entity's axes.
        virtual void GetAxes(const Framework::Entity& entity, const Matrix4x4& world, Vector3 (&axes)[3]) const;

        [[nodiscard]] virtual int32_t HitTest(const GizmoFrame& frame, const GizmoViewport& viewport, Vector2 mouse) const = 0;

        //! @brief Start a drag of drag.m_handle; false cancels it.
        virtual bool BeginDrag(const GizmoDragStart& drag, const GizmoViewport& viewport) = 0;

        //! @brief The edit for the current mouse position, applied to the values captured at the start of the drag; false
        //! when the result did not change.
        virtual bool UpdateDrag(const GizmoDragStart& drag, const GizmoViewport& viewport, Vector2 mouse, GizmoEdit& edit) = 0;

        virtual void Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, int32_t hotHandle) const = 0;

        //! @brief Feedback of the active drag, drawn over the handles.
        virtual void DrawDragFeedback(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoDragStart& drag) const;

    protected:
        ~GizmoTool() = default;
    };


    //! @brief Arrows along the world axes and a center handle that moves in the plane facing the camera.
    struct MoveGizmo final : public GizmoTool
    {
        void LoadMeshes() override;
        void ReleaseMeshes() override;
        [[nodiscard]] int32_t HitTest(const GizmoFrame& frame, const GizmoViewport& viewport, Vector2 mouse) const override;
        bool BeginDrag(const GizmoDragStart& drag, const GizmoViewport& viewport) override;
        bool UpdateDrag(const GizmoDragStart& drag, const GizmoViewport& viewport, Vector2 mouse, GizmoEdit& edit) override;
        void Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, int32_t hotHandle) const override;
        void DrawDragFeedback(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoDragStart& drag) const override;

    private:
        //! @brief The point of the dragged axis, or of the plane facing the camera, under the mouse.
        [[nodiscard]] static bool GetDragPoint(const GizmoDragStart& drag, const GizmoRay& ray, Vector3& result);

        GizmoMesh m_arrow;
        GizmoMesh m_center;
        Vector3 m_startPoint;
        Vector3 m_lastPoint;
    };


    //! @brief Rings around the world axes.
    //!
    //! A drag turns by the mouse motion along the ring where it was grabbed, so rings seen edge-on still turn.
    struct RotateGizmo final : public GizmoTool
    {
        void LoadMeshes() override;
        void ReleaseMeshes() override;
        [[nodiscard]] int32_t HitTest(const GizmoFrame& frame, const GizmoViewport& viewport, Vector2 mouse) const override;
        bool BeginDrag(const GizmoDragStart& drag, const GizmoViewport& viewport) override;
        bool UpdateDrag(const GizmoDragStart& drag, const GizmoViewport& viewport, Vector2 mouse, GizmoEdit& edit) override;
        void Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, int32_t hotHandle) const override;
        void DrawDragFeedback(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoDragStart& drag) const override;

    private:
        GizmoMesh m_ring;
        //! The direction of the grabbed point of the ring from the center.
        Vector3 m_grabDirection;
        //! The screen motion of the grabbed point per radian.
        Vector2 m_pixelsPerRadian;
        //! The world angle of the drag so far, drawn as feedback.
        float m_angle = 0.0f;
    };


    //! @brief Handles that scale the entity, and a center handle that scales it uniformly with the mouse motion.
    //!
    //! Entities with a NonUniformScaleComponent are scaled along their own axes. Other entities only have a uniform scale,
    //! so their handles follow the world axes like the move handles, and every handle scales uniformly.
    struct ScaleGizmo final : public GizmoTool
    {
        void LoadMeshes() override;
        void ReleaseMeshes() override;
        void GetAxes(const Framework::Entity& entity, const Matrix4x4& world, Vector3 (&axes)[3]) const override;
        [[nodiscard]] int32_t HitTest(const GizmoFrame& frame, const GizmoViewport& viewport, Vector2 mouse) const override;
        bool BeginDrag(const GizmoDragStart& drag, const GizmoViewport& viewport) override;
        bool UpdateDrag(const GizmoDragStart& drag, const GizmoViewport& viewport, Vector2 mouse, GizmoEdit& edit) override;
        void Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, int32_t hotHandle) const override;

    private:
        [[nodiscard]] bool GetFactor(const GizmoDragStart& drag, const GizmoViewport& viewport, Vector2 mouse,
                                     float& factor) const;

        GizmoMesh m_handle;
        GizmoMesh m_center;
        //! Where the dragged axis was grabbed.
        Vector3 m_startPoint;
        float m_lastFactor = 1.0f;
    };


    //! @brief Move, rotate and scale handles of one entity, drawn with the debug drawer of the view.
    //!
    //! Transform replacements commit at the next world update, so a drag applies its total change to the values captured
    //! when it started instead of accumulating per-frame deltas onto a stale value.
    struct TransformGizmo final
    {
        //! @brief Start loading the handle meshes; until they are resident, the handles are drawn with lines.
        void LoadMeshes();
        //! @brief Release the handle meshes, which must happen before the asset manager shuts down.
        void ReleaseMeshes();

        //! @brief Forget the entity, the drag and its pending edit, e.g. when the world they belong to unloads.
        void Reset();

        //! @brief Select the handles to show; a drag keeps the handles it started with.
        void SetMode(GizmoMode mode);

        [[nodiscard]] GizmoMode GetMode() const
        {
            return m_mode;
        }

        //! @brief Handle the mouse over the viewport in the current window and draw the handles; true while dragging.
        bool Draw(Framework::Entity& entity, Graphics::View& view, Vector2 origin, Vector2 size);

        //! @brief Take the latest drag result, if any; returns false when there is none.
        bool ConsumePendingEdit(GizmoEdit& edit);

        //! @brief Record the latest drag result once per world update; independent replacements of one target conflict.
        bool RecordPendingEdit(Framework::EntityWorld& world, Framework::EntityCommandList& commands);

        //! @brief World length of the handles of an entity at position, about the same size on screen at every distance.
        [[nodiscard]] static float GetHandleLength(const Graphics::View& view, Vector3 position);

    private:
        [[nodiscard]] GizmoTool& GetTool(GizmoMode mode);
        void BeginDrag(const Framework::Entity& entity, const GizmoFrame& frame, const GizmoViewport& viewport, Vector2 mouse,
                       int32_t handle);
        void UpdateDrag(const GizmoViewport& viewport, Vector2 mouse);

        MoveGizmo m_move;
        RotateGizmo m_rotate;
        ScaleGizmo m_scale;
        GizmoMode m_mode = GizmoMode::kTranslate;

        Framework::EntityID m_entity;
        GizmoEdit m_pendingEdit;
        bool m_hasPendingEdit = false;

        GizmoMode m_dragMode = GizmoMode::kTranslate;
        GizmoDragStart m_drag;
    };
} // namespace FE::Editor
