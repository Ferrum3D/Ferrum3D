#include <Shaders/Materials/AlphaTestedPBR.hlsli>
#include <Shaders/Materials/EvaluateMesh.hlsli>
#include <Shaders/Shading/PBR.hlsli>

FE_NUM_THREADS(EVALUATION_LANES * kSurfaceWavesPerGroup, 1, 1)
void main(uint lane : SV_GroupThreadID, uint3 dispatch : SV_GroupID)
{
    uint2 pixel;
    uint groupIndex;
    if (!LoadEvaluationPixel(dispatch, lane, pixel, groupIndex))
        return;

    const MeshViewData view = LoadMeshView(GConstants.m_view);
    const uint2 id = GConstants.m_visibility.Load(uint3(pixel, 0));
    MeshEvaluationContext context;
    if (!LoadMeshEvaluation(view, id, pixel, GConstants.m_work.m_resolution, groupIndex, context))
    {
        GConstants.m_g0.Store(pixel, 0xffff00ffu);
        return;
    }

    MaterialParameters material = context.m_materialParameters.ReadNonUniform<MaterialParameters>(0);
    material.BaseColor.m_index = SurfaceWaveUniform(material.BaseColor.m_index);
    material.Normal.m_index = SurfaceWaveUniform(material.Normal.m_index);
    material.Roughness.m_index = SurfaceWaveUniform(material.Roughness.m_index);

    const float2 uv = context.m_attributes.m_uv;
    const float2 dx = context.m_attributes.m_uvDdx;
    const float2 dy = context.m_attributes.m_uvDdy;
    const TextureStreaming::Residency residency = context.m_textureResidency;
    const float3 color = TextureStreaming::SampleGrad(residency, material.BaseColor, GLinearWrapSampler, uv, dx, dy).rgb;
    const float2 map = TextureStreaming::SampleGrad(residency, material.Normal, GLinearWrapSampler, uv, dx, dy);
    const float roughness = TextureStreaming::SampleGrad(residency, material.Roughness, GLinearWrapSampler, uv, dx, dy);

    PixelAttributes frame = (PixelAttributes)0;
    frame.m_normal = context.m_attributes.m_normal;
    frame.m_tangent = context.m_attributes.m_tangent;

    // Thin two-sided surfaces share one height field, so the back face shades with the mirrored normal.
    const float3 toCamera = view.m_view.m_cameraPosition.xyz - context.m_attributes.m_worldPosition;
    const bool isBackFace = dot(frame.m_normal, toCamera) < 0.0f;
    const float3 normal = TangentNormalToWorld(frame, Shading::UnpackNormal(map));

    GBuffer::Unpacked surface = (GBuffer::Unpacked)0;
    surface.m_color = color;
    surface.m_normal = isBackFace ? -normal : normal;
    surface.m_shadingRoute = context.m_shadingRoute;
    surface.m_roughness = roughness;
    surface.m_metallic = 0.0f;
    surface.m_ambientOcclusion = 1.0f;
    surface.m_emissive = 0.0f;
    StoreGBuffer(pixel, surface);
}
