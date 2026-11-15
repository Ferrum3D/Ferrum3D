#include <Shaders/Passes/Tonemap/Tonemap.hlsli>

PixelAttributes main(const uint32_t index : SV_VertexID)
{
    const InlineMeshes::Quad::Vertex vertex = InlineMeshes::Quad::GetVertex(index);

    PixelAttributes attributes;
    attributes.m_position = vertex.m_position;
    attributes.m_texCoord = vertex.m_texCoord;
    return attributes;
}
