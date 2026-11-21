#include <Shaders/Lighting/ForwardTransparency.h>
#include <Shaders/Lighting/GlobalLighting.hlsli>
#include <Shaders/Passes/MeshPass/Common.hlsli>
#include <Shaders/Shading/PBR.hlsli>
#include <Shaders/Shadows/DirectionalShadows.hlsli>
#include <Shaders/Streaming/TextureFeedback.hlsli>
#include <Shaders/Streaming/TextureStreaming.hlsli>

struct MaterialParameters
{
    float4 BaseColor;
    float4 Properties;
    Texture2DDescriptor<float4> BaseColorTexture;
};


[earlydepthstencil]
void main(PixelAttributes input, out float4 accumulation : SV_Target0, out float4 revealage : SV_Target1,
          out float reactive : SV_Target2)
{
    const MeshSceneData scene = LoadMeshScene(GView.m_scene);
    const MaterialInstanceTable::Row row = scene.m_materials.ReadRow(input.m_materialRow);
    const MaterialParameters parameters = row.m_materialParameters.Get().ReadNonUniform<MaterialParameters>(0);
    const TransparencyLighting pass = GPass.m_passData.As<TransparencyLighting>().Load();
    const float lodScale = exp2(GView.m_view.m_jitterAndLodBias.z);
    const float2 uvDx = ddx(input.m_uv) * lodScale;
    const float2 uvDy = ddy(input.m_uv) * lodScale;
    float4 baseColor = parameters.BaseColor;
    if (parameters.BaseColorTexture.IsValid())
    {
        if (TextureFeedback::IsRecordingPixel(uint2(input.m_pos.xy), pass.m_textureFeedbackPhase) && !IsHelperLane())
        {
            TextureFeedback::RecordSample(pass.m_textureFeedback,
                                          scene.m_materialTextures,
                                          row.m_textures.Get(),
                                          parameters.BaseColorTexture.m_index,
                                          input.m_uv,
                                          uvDx,
                                          uvDy);
        }

        TextureStreaming::Residency residency;
        residency.m_textures = scene.m_textureResidency;
        residency.m_maps = scene.m_textureResidencyMaps;
        baseColor *=
            TextureStreaming::SampleGrad(residency, parameters.BaseColorTexture, GLinearWrapSampler, input.m_uv, uvDx, uvDy);
    }

    ViewLighting lighting = pass.m_lighting.Load();
    lighting.m_shadow.m_feedback = pass.m_shadowFeedback;
    Shading::MaterialEvaluation material;
    material.m_surface.m_diffuseAlbedo = baseColor.rgb * (1 - parameters.Properties.y);
    material.m_surface.m_f0 = lerp((float3)0.04f, baseColor.rgb, parameters.Properties.y);
    material.m_surface.m_perceptualRoughness = max(0.04f, parameters.Properties.x);
    material.m_surface.m_worldSpaceNormal = normalize(input.m_normal);
    material.m_ambientOcclusion = 1;
    material.m_emissive = 0;
    const float directionalLightVisibility = Shadows::Directional::SampleVisibility(
        lighting.m_shadow, input.m_worldPos, material.m_surface.m_worldSpaceNormal, input.m_pos.xy);
    const float3 color = Shading::ComputeShading(material,
                                                 input.m_worldPos,
                                                 GView.m_view.m_cameraPosition.xyz,
                                                 LoadGlobalLighting(lighting.m_global),
                                                 lighting.m_local,
                                                 lighting.m_shadow,
                                                 input.m_pos.xy,
                                                 directionalLightVisibility)
                             .rgb;
    const float alpha = saturate(baseColor.a);
    // Bounded weights avoid half-float overflow while favoring closer layers in reversed Z.
    const float weight = clamp(pow(alpha + 0.01f, 3) * (0.1f + input.m_pos.z * input.m_pos.z * 100), 0.01f, 10.0f);
    accumulation = float4(color * alpha, alpha) * weight;
    revealage = alpha;
    reactive = min(alpha, 0.9f);
}
