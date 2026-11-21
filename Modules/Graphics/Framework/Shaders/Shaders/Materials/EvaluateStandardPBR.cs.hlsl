#include <Shaders/Materials/EvaluateMesh.hlsli>
#include <Shaders/Materials/TextureMapping.hlsli>
#include <Shaders/Shading/PBR.hlsli>

struct MaterialParameters
{
    Texture2DDescriptor<float3> BaseColor;
    Texture2DDescriptor<float3> AORoughnessMetallic;
    Texture2DDescriptor<float2> Normal;
    Texture2DDescriptor<float3> Emissive;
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
    if (!LoadMeshEvaluation(view, id, pixel, GConstants.m_work.m_resolution, groupIndex, context))
    {
        GConstants.m_g0.Store(pixel, 0xffff00ffu);
        return;
    }

    MaterialParameters material = context.m_materialParameters.ReadNonUniform<MaterialParameters>(0);
    material.BaseColor.m_index = SurfaceWaveUniform(material.BaseColor.m_index);
    material.AORoughnessMetallic.m_index = SurfaceWaveUniform(material.AORoughnessMetallic.m_index);
    material.Normal.m_index = SurfaceWaveUniform(material.Normal.m_index);
    material.Emissive.m_index = SurfaceWaveUniform(material.Emissive.m_index);

    // Matches the UvScale mapping that the material declares for its textures, which texture feedback reconstructs.
    const float4 transform = context.m_instanceParameters.ReadNonUniform<InstanceParameters>(0).UvScale;
    const float2 uv = TextureMapping::Transform(context.m_attributes.m_uv, transform);
    const float2 dx = TextureMapping::TransformGradient(context.m_attributes.m_uvDdx, transform);
    const float2 dy = TextureMapping::TransformGradient(context.m_attributes.m_uvDdy, transform);
    const TextureStreaming::Residency residency = context.m_textureResidency;
    const float3 color = TextureStreaming::SampleGrad(residency, material.BaseColor, GLinearWrapSampler, uv, dx, dy);
    const float3 orm = TextureStreaming::SampleGrad(residency, material.AORoughnessMetallic, GLinearWrapSampler, uv, dx, dy);
    const float2 map = TextureStreaming::SampleGrad(residency, material.Normal, GLinearWrapSampler, uv, dx, dy);
    const float3 emissive = TextureStreaming::SampleGrad(residency, material.Emissive, GLinearWrapSampler, uv, dx, dy) * 1000.0f;

    PixelAttributes frame = (PixelAttributes)0;
    frame.m_normal = context.m_attributes.m_normal;
    frame.m_tangent = context.m_attributes.m_tangent;

    const float3 tangentNormal = Shading::UnpackNormal(map);
    const float3 normal = TangentNormalToWorld(frame, tangentNormal);

    GBuffer::Unpacked surface = (GBuffer::Unpacked)0;
    surface.m_color = color;
    surface.m_normal = normal;
    surface.m_shadingRoute = context.m_shadingRoute;
    surface.m_roughness = orm.g;
    surface.m_metallic = orm.b;
    surface.m_ambientOcclusion = orm.r;
    surface.m_emissive = emissive;
    StoreGBuffer(pixel, surface);
}
