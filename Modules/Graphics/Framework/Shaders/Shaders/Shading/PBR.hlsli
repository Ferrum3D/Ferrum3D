#pragma once
#include <Shaders/Lighting/Atmosphere.hlsli>
#include <Shaders/Lighting/LocalLighting.hlsli>
#include <Shaders/Shading/Exposure.hlsli>

namespace Shading
{
    struct MaterialEvaluation
    {
        Surface m_surface;

        float3 m_emissive;
        float m_ambientOcclusion;
    };


    float3 UnpackNormal(const float2 packedNormal)
    {
        const float2 xy = packedNormal * 2.0f - 1.0f;
        const float z = sqrt(saturate(1.0f - dot(xy, xy)));
        return normalize(float3(xy, z));
    }


    //! directionalLightVisibility scales the directional light, e.g. by its shadow; shadows holds the shadow maps of local
    //! lights, and trace the camera depth that their lookups trace through when the surface is in it.
    float4 ComputeShading(const MaterialEvaluation material, const float3 worldPosition, const float3 cameraPosition,
                          const GlobalLightingData lighting, const LocalLightingBinding localLighting,
                          const ShadowBinding shadows, const ScreenTrace::Context trace, const float2 pixel,
                          const float directionalLightVisibility = 1.0f)
    {
        // The directional light comes first, so that only its luminance stays in registers while local lights are evaluated.
        const Surface surface = material.m_surface;
        float3 luminance = material.m_emissive;
        if (lighting.m_directionIlluminance.w > 0)
        {
            const float3 viewDirection = normalize(cameraPosition - worldPosition);
            const float3 lightDirection = lighting.m_directionIlluminance.xyz;
            const float3 preExposedIlluminance =
                Atmosphere::DirectionalIlluminance(lighting, worldPosition) * directionalLightVisibility;
            const float3 brdf = EvaluateBRDF(surface.m_diffuseAlbedo,
                                             surface.m_f0,
                                             surface.m_perceptualRoughness,
                                             surface.m_worldSpaceNormal,
                                             viewDirection,
                                             lightDirection);
            luminance += brdf * preExposedIlluminance;
        }

        // AO belongs to indirect illumination, which is currently absent.
        luminance += ComputeLocalLighting(localLighting, shadows, trace, surface, worldPosition, cameraPosition, pixel);
        return float4(luminance, 1.0f);
    }


    //! ComputeShading for surfaces that are absent from the camera depth.
    float4 ComputeShading(const MaterialEvaluation material, const float3 worldPosition, const float3 cameraPosition,
                          const GlobalLightingData lighting, const LocalLightingBinding localLighting,
                          const ShadowBinding shadows, const float2 pixel, const float directionalLightVisibility = 1.0f)
    {
        return ComputeShading(material,
                              worldPosition,
                              cameraPosition,
                              lighting,
                              localLighting,
                              shadows,
                              ScreenTrace::None(),
                              pixel,
                              directionalLightVisibility);
    }
} // namespace Shading
