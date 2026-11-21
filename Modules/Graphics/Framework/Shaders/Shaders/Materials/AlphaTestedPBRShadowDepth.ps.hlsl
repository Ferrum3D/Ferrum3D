#include <Shaders/Materials/AlphaTestedPBR.hlsli>
#include <Shaders/Shadows/ShadowDepth.hlsli>

#if !MATERIAL_ATTRIBUTES
#    error The ShadowDepth technique must set MATERIAL_ATTRIBUTES=1
#endif

void main(const ShadowVertex input)
{
    // The mask is sampled before the divergent returns of the depth write, which would leave quads without derivatives.
    const MeshViewData view = GConstants.m_view.LoadElement(input.m_viewIndex);
    const MaterialParameters material = LoadMaterialParameters(view, input.m_materialRow).ReadNonUniform<MaterialParameters>(0);
    if (!AlphaTestedPBR::IsCovered(LoadTextureResidency(view), material, input.m_uv))
        return;

    ShadowDepth::Write(input.m_position, input.m_viewIndex);
}
