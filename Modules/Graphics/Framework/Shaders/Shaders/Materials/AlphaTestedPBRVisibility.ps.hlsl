#include <Shaders/Materials/AlphaTestedPBR.hlsli>
#include <Shaders/Passes/MeshPass/Common.hlsli>
#include <Shaders/Passes/Visibility/Coverage.hlsli>

#if !MATERIAL_ATTRIBUTES
#    error The DepthVisibility technique must set MATERIAL_ATTRIBUTES=1
#endif

FE_COVERAGE_PIXEL_SHADER
void main(CoverageInput input, out uint2 output : SV_Target0)
{
    const MaterialParameters material = LoadMaterialParameters(GView, input.m_materialRow).ReadNonUniform<MaterialParameters>(0);
    if (!AlphaTestedPBR::IsCovered(LoadTextureResidency(GView), material, input.m_uv, GView.m_view.m_jitterAndLodBias.z))
        discard;

    output = input.m_visibility;
}
