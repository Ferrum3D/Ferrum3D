#pragma once
#include <Shaders/Passes/MeshPass/Geometry.hlsli>

// With MATERIAL_ATTRIBUTES, the depth-only mesh shaders also output the vertex UV and the material instance row, so that
// a material's own pixel shader can sample its parameters, e.g. to discard pixels outside an alpha mask.
#ifndef MATERIAL_ATTRIBUTES
#    define MATERIAL_ATTRIBUTES 0
#endif

float2 LoadVertexUV(const MeshDrawData draw, const uint vertexIndex)
{
    return Math::Pack::RG16FloatToRG32Float(draw.m_geometry.Read<uint>(vertexIndex * sizeof(VertexInput) + 12));
}


uint GetMaterialRow(const MeshDrawData draw)
{
    return draw.m_group.m_materialInstance.Get().m_rowIndex;
}


//! The material parameter block, which the pixel shader reads with the material's own MaterialParameters struct.
BufferPointer LoadMaterialParameters(const MeshViewData view, const uint materialRow)
{
    return view.m_scene.Load().m_materials.ReadRow(materialRow).m_materialParameters.Get();
}
