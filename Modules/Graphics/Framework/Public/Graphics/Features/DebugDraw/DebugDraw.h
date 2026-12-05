#pragma once
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4x4.h>
#include <Core/Threading/SpinLock.h>
#include <Graphics/Core/FrameGraph/FrameGraph.h>
#include <Graphics/Scene/View.h>
#include <Shaders/Passes/DebugDraw/DebugDraw.h>
#include <festd/vector.h>

namespace FE::Graphics
{
    struct MeshAsset;
}

namespace FE::Graphics::DebugDraw
{
    //! Debug meshes or lines over the view output, sharing a depth target; the constants declare the resources they read.
    struct DrawPassDesc final
    {
        Core::PassColorTarget m_colorTarget;
        Core::PassDepthTarget m_depthTarget;
        Core::PassGraphicsPipeline m_pipeline;
        DrawConstants m_constants;

        FE_RTTI_Reflect("4222D345-5467-4CC8-B9B6-C9488FE495F3");
    };


    //! @brief Appearance of a debug primitive.
    struct Style final
    {
        //! Color in the nonlinear color space of the output, as UI colors are authored.
        Color4F m_color = Color4F(1.0f, 1.0f, 1.0f, 1.0f);
        //! Width of lines in output pixels.
        float m_lineWidth = 1.5f;
        //! Opacity multiplier of the parts behind scene geometry: zero hides them, one draws over the scene.
        float m_occludedOpacity = 0.0f;
    };


    //! @brief Forward-rendered debug geometry of one View, drawn over its tonemapped output.
    //!
    //! Primitives are collected from any thread during a frame and drawn by the next render of the view, then discarded.
    //! Debug meshes write their own depth, so they occlude each other and debug lines but never the scene.
    struct ViewModule final : public ViewModuleBase
    {
        FE_RTTI("C390E32F-5BA4-4E43-93F5-FD10CD3E55D5");

        explicit ViewModule(View* view);
        ~ViewModule() override;
        void Update(Core::FrameGraphBlackboard& blackboard) override;

        void DrawLine(Vector3 start, Vector3 end, const Style& style);
        //! @brief Draw a circle around normal, approximated with segmentCount lines.
        void DrawCircle(Vector3 center, Vector3 normal, float radius, const Style& style, uint32_t segmentCount = 48);
        //! @brief Draw an arc around normal from the direction start, sweeping angle radians counter-clockwise.
        void DrawArc(Vector3 center, Vector3 normal, Vector3 start, float radius, float angle, const Style& style,
                     uint32_t segmentCount = 32);
        //! @brief Draw three great circles and the outline of the sphere seen from the view's camera.
        void DrawSphere(Vector3 center, float radius, const Style& style);
        //! @brief Draw the edges of a box with the given half extents, oriented by transform.
        void DrawBox(const Matrix4x4& transform, Vector3 halfExtents, const Style& style);
        //! @brief Draw a cone from apex along direction, ending in a spherical cap at length.
        void DrawCone(Vector3 apex, Vector3 direction, float length, float halfAngle, const Style& style);
        //! @brief Draw the finest resident LOD of every submesh of a mesh with a flat camera-facing shading.
        //!
        //! Meshes without resident geometry are skipped; m_lineWidth is ignored.
        void DrawMesh(const MeshAsset& mesh, const Matrix4x4& world, const Style& style);

    private:
        friend void AddPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);

        //! The layout of the shader's Line.
        struct PendingLine final
        {
            PackedVector3F m_start;
            uint32_t m_color = 0;
            PackedVector3F m_end;
            uint32_t m_widthAndOccludedOpacity = 0;
        };

        struct PendingMesh final
        {
            Matrix4x4 m_world;
            Rc<Core::Buffer> m_buffer;
            uint32_t m_geometryOffset = 0;
            uint32_t m_vertexCount = 0;
            uint32_t m_indexCount = 0;
            uint32_t m_meshletCount = 0;
            uint32_t m_color = 0;
            float m_occludedOpacity = 0.0f;
        };

        void DoRelease() override;

        Threading::SpinLock m_lock;
        festd::vector<PendingLine> m_lines;
        festd::vector<PendingMesh> m_meshes;
        //! Shader data of the meshes of the frame being set up; the frame allocator cannot align matrices.
        festd::vector<MeshDraw> m_meshDraws;
    };


    //! @brief Upload the primitives collected by the view's ViewModule since its previous render.
    void AddPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);

    //! @brief Draw the uploaded primitives over the acquired ViewOutput, testing them against the scene depth.
    void AddOutputPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);
} // namespace FE::Graphics::DebugDraw
