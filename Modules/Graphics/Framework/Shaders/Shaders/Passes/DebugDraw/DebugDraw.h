#pragma once
#include <Shaders/Base/Base.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics::DebugDraw)

    //! Mesh vertices of the asset layout: position, then the packed normal at kVertexNormalOffset.
    FE_CONSTEXPR uint32_t kVertexStride = 40;
    FE_CONSTEXPR uint32_t kVertexNormalOffset = 20;

    //! Every meshlet instance draws this many triangles; triangles past the meshlet's count collapse to a point.
    FE_CONSTEXPR uint32_t kMaxMeshletPrimitiveCount = 64;

    //! Lines are expanded into two triangles in the vertex shader.
    FE_CONSTEXPR uint32_t kLineVertexCount = 6;


    //! A screen-space line segment in world space.
    struct Line final
    {
        float3 m_start;
        //! RGBA8 color in the nonlinear color space of the output.
        uint32_t m_color;
        float3 m_end;
        //! Fixed point: width in 1/16 output pixels in the low half, the opacity of parts behind the scene in the high half.
        uint32_t m_widthAndOccludedOpacity;
    };


    //! The finest resident LOD of one submesh of a mesh asset.
    struct MeshDraw final
    {
        float4x4 m_world;
        //! Start of the submesh's vertices in the mesh buffer.
        BufferPointer m_geometry;
        //! Byte offsets from m_geometry of the meshlet vertex remap, the meshlet headers and the packed triangles.
        uint32_t m_remapOffset;
        uint32_t m_headerOffset;
        uint32_t m_triangleOffset;
        uint32_t m_color;
        float m_occludedOpacity;
        uint32_t m_padding;

        FE_RTTI_Reflect("16A2B6A3-0530-4CCF-8A5C-318D0F695568");
    };


    struct PassData final
    {
        float4x4 m_viewProjection;
        float4 m_cameraPosition;
        //! Output pixels to pixels of the scene depth, which may have a lower resolution.
        float2 m_sceneDepthScale;
        float2 m_outputSize;

        FE_RTTI_Reflect("EC9F1525-D848-47C5-A39C-AF3B73EB841A");
    };


    struct DrawConstants final
    {
        ConstantsPtr<PassData> m_pass;
        ConstantsPtr<MeshDraw> m_meshDraws;
        StructuredBufferDescriptor<Line> m_lines;
        Texture2DDescriptor<float> m_sceneDepth;
        uint32_t m_drawIndex;

        FE_RTTI_Reflect("9C10B0FC-CFDF-45BA-A752-B4CD1F1C8617");
    };

FE_HOST_END_NAMESPACE
