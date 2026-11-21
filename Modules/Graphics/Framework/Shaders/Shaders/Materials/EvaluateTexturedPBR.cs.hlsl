#include <Shaders/Materials/EvaluateMesh.hlsli>
#include <Shaders/Materials/TextureMapping.hlsli>

struct MaterialParameters
{
    Texture2DDescriptor<float4> Albedo;
    float4 Tint;
    //! x: roughness; y: metallic.
    float4 Properties;
};


struct InstanceParameters
{
    float4 UvScale;
};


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
    if (!LoadMeshEvaluation(view, id, pixel, GConstants.m_work.m_resolution, groupIndex, context, true, false))
    {
        GConstants.m_g0.Store(pixel, 0xffff00ffu);
        return;
    }

    MaterialParameters material = context.m_materialParameters.ReadNonUniform<MaterialParameters>(0);
    material.Albedo.m_index = SurfaceWaveUniform(material.Albedo.m_index);
    material.Tint = SurfaceWaveUniform(material.Tint);
    material.Properties = SurfaceWaveUniform(material.Properties);

    // Matches the UvScale mapping that the material declares for its textures, which texture feedback reconstructs.
    const float4 transform = context.m_instanceParameters.ReadNonUniform<InstanceParameters>(0).UvScale;
    const float2 uv = TextureMapping::Transform(context.m_attributes.m_uv, transform);
    const float2 uvDdx = TextureMapping::TransformGradient(context.m_attributes.m_uvDdx, transform);
    const float2 uvDdy = TextureMapping::TransformGradient(context.m_attributes.m_uvDdy, transform);
    const float3 texel =
        TextureStreaming::SampleGrad(context.m_textureResidency, material.Albedo, GLinearWrapSampler, uv, uvDdx, uvDdy).rgb;

    GBuffer::Unpacked surface = (GBuffer::Unpacked)0;
    surface.m_color = texel * material.Tint.rgb;
    surface.m_normal = context.m_attributes.m_normal;
    surface.m_shadingRoute = context.m_shadingRoute;
    surface.m_roughness = saturate(material.Properties.x);
    surface.m_metallic = saturate(material.Properties.y);
    surface.m_ambientOcclusion = 1.0f;
    StoreGBuffer(pixel, surface);
}
