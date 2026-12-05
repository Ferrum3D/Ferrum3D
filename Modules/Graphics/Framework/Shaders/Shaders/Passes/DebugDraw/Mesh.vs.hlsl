#include <Shaders/Base/Packing.hlsli>
#include <Shaders/Core/Meshlet.hlsli>
#include <Shaders/Passes/DebugDraw/Mesh.hlsli>

//! One instance per meshlet, kMaxMeshletPrimitiveCount triangles per instance.
PixelAttributes main(const uint32_t vertexID : SV_VertexID, const uint32_t meshletIndex : SV_InstanceID)
{
    const MeshDraw draw = GConstants.m_meshDraws.LoadElement(GConstants.m_drawIndex);
    const Core::MeshletHeader header =
        draw.m_geometry.Read<Core::MeshletHeader>(draw.m_headerOffset + meshletIndex * sizeof(Core::MeshletHeader));

    PixelAttributes attributes;
    const uint32_t primitiveIndex = vertexID / 3;
    if (primitiveIndex >= header.m_primitiveCount)
    {
        // Every corner of a missing triangle lands on the same point, so it covers no pixels.
        attributes.m_position = float4(0.0f, 0.0f, -1.0f, 1.0f);
        attributes.m_worldPosition = 0.0f;
        attributes.m_normal = 0.0f;
        return attributes;
    }

    const uint32_t triangleIndex = header.m_primitiveOffset + primitiveIndex;
    const uint32_t triangleOffset = draw.m_triangleOffset + triangleIndex * sizeof(Core::PackedTriangle);
    const Core::PackedTriangle packedTriangle = draw.m_geometry.Read<Core::PackedTriangle>(triangleOffset);
    const uint3 indices = uint3(packedTriangle.m_index0, packedTriangle.m_index1, packedTriangle.m_index2);
    const uint32_t localIndex = indices[vertexID % 3];

    const uint32_t remapOffset = draw.m_remapOffset + (header.m_vertexOffset + localIndex) * sizeof(uint32_t);
    const uint32_t vertexOffset = draw.m_geometry.Read<uint32_t>(remapOffset) * kVertexStride;
    const float3 position = draw.m_geometry.Read<float3>(vertexOffset);
    const uint32_t packedNormal = draw.m_geometry.Read<uint32_t>(vertexOffset + kVertexNormalOffset);
    const float3 normal = Math::Pack::A2R10G10B10UnormToRGBA32Float(packedNormal).xyz * 2.0f - 1.0f;

    const PassData pass = GConstants.m_pass.Load();
    const float4 worldPosition = mul(float4(position, 1.0f), draw.m_world);
    attributes.m_position = mul(worldPosition, pass.m_viewProjection);
    attributes.m_worldPosition = worldPosition.xyz;
    attributes.m_normal = mul(normal, (float3x3)draw.m_world);
    return attributes;
}
