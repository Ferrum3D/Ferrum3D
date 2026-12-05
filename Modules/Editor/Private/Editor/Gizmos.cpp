#include <Core/IO/AssetManager.h>
#include <Editor/Gizmos.h>
#include <Editor/Gizmos/GizmoMath.h>
#include <Framework/Entities/EntityWorld.h>
#include <GameFramework/Components/TransformComponents.h>
#include <Graphics/Assets/Assets.h>
#include <imgui.h>

namespace FE::Editor
{
    namespace
    {
        //! Handles span about this fraction of the distance to the camera.
        constexpr float kHandleScreenFraction = 0.15f;


        Matrix4x4 GetWorldToParent(const Framework::Entity& entity)
        {
            const auto* parent = entity.GetParent();
            const auto* parentWorld = parent ? parent->FindComponent<const GameFramework::WorldTransformComponent>() : nullptr;
            if (parentWorld == nullptr)
                return Matrix4x4::kIdentity;

            return Math::Invert(Matrix3x4::ToMatrix4x4(parentWorld->m_world));
        }
    } // namespace


    void GizmoMesh::Load(const IO::AssetID id)
    {
        m_request = IO::AssetManager::LoadAsset(id, Rtti::GetTypeID<Graphics::MeshAsset>());
    }


    void GizmoMesh::Release()
    {
        m_request.Reset();
    }


    bool GizmoMesh::Draw(Graphics::DebugDraw::ViewModule& debugDraw, const GizmoFrame& frame, const uint32_t axis,
                         const Graphics::DebugDraw::Style& style) const
    {
        if (!m_request.IsValid() || m_request.GetResult() != IO::AssetLoadResult::kSucceeded)
            return false;

        const auto mesh = IO::AssetHandle<Graphics::MeshAsset>(m_request.GetAssetSlot()).Read();
        if (!mesh)
            return false;

        debugDraw.DrawMesh(*mesh.Get(), Gizmos::GetHandleMatrix(frame, axis), style);
        return true;
    }


    void GizmoTool::GetAxes(const Framework::Entity&, const Matrix4x4&, Vector3 (&axes)[3]) const
    {
        for (uint32_t axis = 0; axis < 3; ++axis)
            axes[axis] = Vector4::GetXYZ(Matrix4x4::kIdentity.m_rows[axis]);
    }


    void GizmoTool::DrawDragFeedback(Graphics::DebugDraw::ViewModule&, const GizmoDragStart&) const {}


    void TransformGizmo::LoadMeshes()
    {
        m_move.LoadMeshes();
        m_rotate.LoadMeshes();
        m_scale.LoadMeshes();
    }


    void TransformGizmo::ReleaseMeshes()
    {
        m_move.ReleaseMeshes();
        m_rotate.ReleaseMeshes();
        m_scale.ReleaseMeshes();
    }


    void TransformGizmo::Reset()
    {
        m_entity = {};
        m_drag.m_handle = GizmoTool::kNoHandle;
        m_hasPendingEdit = false;
    }


    void TransformGizmo::SetMode(const GizmoMode mode)
    {
        m_mode = mode;
    }


    float TransformGizmo::GetHandleLength(const Graphics::View& view, const Vector3 position)
    {
        const float distance = Math::Length(position - view.GetCameraTransform().Translation());
        return Math::Max(0.05f, distance * kHandleScreenFraction);
    }


    bool TransformGizmo::Draw(Framework::Entity& entity, Graphics::View& view, const Vector2 origin, const Vector2 size)
    {
        if (m_entity != entity.GetID())
        {
            m_entity = entity.GetID();
            m_drag.m_handle = GizmoTool::kNoHandle;
        }

        const auto* world = entity.FindComponent<const GameFramework::WorldTransformComponent>();
        if (!world || !entity.FindComponent<const GameFramework::TransformComponent>())
        {
            m_drag.m_handle = GizmoTool::kNoHandle;
            return false;
        }

        const bool wasDragging = m_drag.m_handle != GizmoTool::kNoHandle;
        GizmoTool& tool = GetTool(wasDragging ? m_dragMode : m_mode);
        const GizmoViewport viewport{ &view, origin, size };

        GizmoFrame frame;
        frame.m_center = world->m_world.GetTranslation();
        frame.m_length = GetHandleLength(view, frame.m_center);
        tool.GetAxes(entity, Matrix3x4::ToMatrix4x4(world->m_world), frame.m_axes);

        Vector2 centerScreen;
        if (!Gizmos::Project(frame.m_center, viewport, centerScreen))
        {
            m_drag.m_handle = GizmoTool::kNoHandle;
            return false;
        }

        const ImVec2 mousePosition = ImGui::GetMousePos();
        const Vector2 mouse(mousePosition.x, mousePosition.y);
        int32_t hotHandle = m_drag.m_handle;
        if (hotHandle == GizmoTool::kNoHandle && ImGui::IsWindowHovered())
            hotHandle = tool.HitTest(frame, viewport, mouse);

        // A button over the viewport owns the mouse while a handle is hovered or dragged, so clicks do not select or pan.
        bool isActive = false;
        if (hotHandle != GizmoTool::kNoHandle)
        {
            const ImVec2 cursor = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y));
            ImGui::InvisibleButton("##TransformGizmo", ImVec2(size.x, size.y));
            if (ImGui::IsItemActivated())
                BeginDrag(entity, frame, viewport, mouse, hotHandle);

            isActive = ImGui::IsItemActive() && m_drag.m_handle != GizmoTool::kNoHandle;
            if (isActive)
                UpdateDrag(viewport, mouse);

            ImGui::SetCursorScreenPos(ImVec2(cursor.x, cursor.y - ImGui::GetStyle().ItemSpacing.y));
            ImGui::Dummy(ImVec2(0, 0));
        }

        if (!isActive)
            m_drag.m_handle = GizmoTool::kNoHandle;

        auto* debugDraw = view.GetModules().TryFind<Graphics::DebugDraw::ViewModule>();
        if (debugDraw == nullptr)
            return isActive;

        GizmoTool& drawnTool = GetTool(isActive ? m_dragMode : m_mode);
        drawnTool.Draw(*debugDraw, frame, isActive ? m_drag.m_handle : hotHandle);
        if (isActive)
            drawnTool.DrawDragFeedback(*debugDraw, m_drag);

        return isActive;
    }


    bool TransformGizmo::ConsumePendingEdit(GizmoEdit& edit)
    {
        if (!m_hasPendingEdit)
            return false;

        m_hasPendingEdit = false;
        edit = m_pendingEdit;
        return true;
    }


    bool TransformGizmo::RecordPendingEdit(Framework::EntityWorld& world, Framework::EntityCommandList& commands)
    {
        GizmoEdit edit;
        if (!ConsumePendingEdit(edit) || !world.Find(edit.m_entity))
            return false;

        if (edit.m_hasScale)
            return commands.ReplaceComponent(edit.m_entity, GameFramework::NonUniformScaleComponent{ edit.m_scale });

        return commands.ReplaceComponent(edit.m_entity, GameFramework::TransformComponent{ edit.m_local });
    }


    GizmoTool& TransformGizmo::GetTool(const GizmoMode mode)
    {
        switch (mode)
        {
        case GizmoMode::kRotate:
            return m_rotate;
        case GizmoMode::kScale:
            return m_scale;
        case GizmoMode::kTranslate:
        default:
            return m_move;
        }
    }


    void TransformGizmo::BeginDrag(const Framework::Entity& entity, const GizmoFrame& frame, const GizmoViewport& viewport,
                                   const Vector2 mouse, const int32_t handle)
    {
        const auto* scale = entity.FindComponent<const GameFramework::NonUniformScaleComponent>();

        m_dragMode = m_mode;
        m_drag = {};
        m_drag.m_handle = handle;
        m_drag.m_frame = frame;
        m_drag.m_mouse = mouse;
        m_drag.m_local = entity.FindComponent<const GameFramework::TransformComponent>()->m_local;
        m_drag.m_hasScale = scale != nullptr;
        m_drag.m_scale = scale ? scale->m_scale : Vector3(1.0f, 1.0f, 1.0f);
        m_drag.m_worldToParent = GetWorldToParent(entity);

        if (!GetTool(m_dragMode).BeginDrag(m_drag, viewport))
            m_drag.m_handle = GizmoTool::kNoHandle;
    }


    void TransformGizmo::UpdateDrag(const GizmoViewport& viewport, const Vector2 mouse)
    {
        GizmoEdit edit;
        edit.m_entity = m_entity;
        edit.m_local = m_drag.m_local;
        if (!GetTool(m_dragMode).UpdateDrag(m_drag, viewport, mouse, edit))
            return;

        m_pendingEdit = edit;
        m_hasPendingEdit = true;
    }
} // namespace FE::Editor
