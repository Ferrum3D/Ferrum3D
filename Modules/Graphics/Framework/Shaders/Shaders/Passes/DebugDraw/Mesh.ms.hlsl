#include <Shaders/Base/Packing.hlsli>
#include <Shaders/Core/Meshlet.hlsli>
#include <Shaders/Passes/DebugDraw/Mesh.hlsli>

//! The draw that owns a meshlet: the last one whose first meshlet is not past it.
uint32_t FindDrawIndex(const uint32_t meshletIndex)
{
    uint32_t first = 0;
    uint32_t count = GConstants.m_meshDrawCount;
    while (count > 1)
    {
        const uint32_t half = count / 2;
        const uint32_t middle = first + half;
        if (GConstants.m_meshDraws.LoadElement(middle).m_firstMeshlet <= meshletIndex)
        {
            first = middle;
            count -= half;
        }
        else
        {
            count = half;
        }
    }

    return first;
}


//! One work group per meshlet of all draws, one thread per meshlet vertex and triangle.
FE_NUM_THREADS(kMaxMeshletVertexCount, 1, 1)
FE_OUTPUT_TOPOLOGY("triangle")
void main(const uint32_t lane : SV_GroupThreadID, const uint3 group : SV_GroupID,
          out vertices PixelAttributes verts[kMaxMeshletVertexCount],
          out indices uint3 tris[kMaxMeshletPrimitiveCount])
{
    // The last row of the dispatch can extend past the meshlets.
    const uint32_t meshletIndex = group.y * kMeshletDispatchWidth + group.x;
    if (meshletIndex >= GConstants.m_meshletCount)
    {
        SetMeshOutputCounts(0, 0);
        return;
    }

    const uint32_t drawIndex = FindDrawIndex(meshletIndex);
    const MeshDraw draw = GConstants.m_meshDraws.LoadElement(drawIndex);
    const uint32_t headerOffset = draw.m_headerOffset + (meshletIndex - draw.m_firstMeshlet) * sizeof(Core::MeshletHeader);
    const Core::MeshletHeader header = draw.m_geometry.Read<Core::MeshletHeader>(headerOffset);
    SetMeshOutputCounts(header.m_vertexCount, header.m_primitiveCount);

    if (lane < header.m_vertexCount)
    {
        const uint32_t remapOffset = draw.m_remapOffset + (header.m_vertexOffset + lane) * sizeof(uint32_t);
        const uint32_t vertexOffset = draw.m_geometry.Read<uint32_t>(remapOffset) * kVertexStride;
        const float3 position = draw.m_geometry.Read<float3>(vertexOffset);
        const uint32_t packedNormal = draw.m_geometry.Read<uint32_t>(vertexOffset + kVertexNormalOffset);
        const float3 normal = Math::Pack::A2R10G10B10UnormToRGBA32Float(packedNormal).xyz * 2.0f - 1.0f;

        const PassData pass = GConstants.m_pass.Load();
        const float4 worldPosition = mul(float4(position, 1.0f), draw.m_world);
        verts[lane].m_position = mul(worldPosition, pass.m_viewProjection);
        verts[lane].m_worldPosition = worldPosition.xyz;
        verts[lane].m_normal = mul(normal, (float3x3)draw.m_world);
        verts[lane].m_drawIndex = drawIndex;
    }

    if (lane < header.m_primitiveCount)
    {
        const uint32_t triangleIndex = header.m_primitiveOffset + lane;
        const uint32_t triangleOffset = draw.m_triangleOffset + triangleIndex * sizeof(Core::PackedTriangle);
        const Core::PackedTriangle packedTriangle = draw.m_geometry.Read<Core::PackedTriangle>(triangleOffset);
        tris[lane] = uint3(packedTriangle.m_index0, packedTriangle.m_index1, packedTriangle.m_index2);
    }
}
