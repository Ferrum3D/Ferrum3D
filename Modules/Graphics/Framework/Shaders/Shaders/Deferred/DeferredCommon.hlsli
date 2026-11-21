#pragma once
#include <Shaders/Deferred/Deferred.h>
#include <Shaders/Deferred/GBuffer.hlsli>
#include <Shaders/Deferred/PixelWork.hlsli>
#include <Shaders/Shadows/DirectionalShadows.hlsli>

[[vk::push_constant]] DeferredConstants GConstants;

bool LoadShadingPixel(uint3 dispatch, uint lane, out uint2 pixel)
{
    PixelWork work;
    const bool valid =
        LoadPixelWork(GConstants.m_work, dispatch.x * kSurfaceWavesPerGroup + lane / EVALUATION_LANES, lane % EVALUATION_LANES, work);
    pixel = work.m_pixel;
    return valid;
}


GBuffer::Unpacked LoadGBuffer(const uint2 pixel)
{
    const uint3 location = uint3(pixel, 0);
    GBuffer::Packed packed;
    packed.m_g0 = GConstants.m_g0.Load(location);
    packed.m_g1 = GConstants.m_g1.Load(location);
    packed.m_g2 = GConstants.m_g2.Load(location);
    packed.m_g3 = 0;
    if (GBuffer::HasExtendedPayload(packed.m_g2))
        packed.m_g3 = GConstants.m_g3.Load(location);

    return GBuffer::Decode(packed);
}


//! Fraction of the directional light visible from the surface at the pixel. Views with a screen space shadow read it; others
//! trace a ray through the camera depth.
float SampleDirectionalLightVisibility(const uint2 pixel, const ViewData view, const ShadowBinding shadows,
                                       const float3 worldPosition, const float3 normal, const float3 directionToLight)
{
    if (!GConstants.m_directionalLightScreenShadow.IsValid())
    {
        const ScreenTrace::Context trace = ScreenTrace::CreateContext(GConstants.m_depth, GConstants.m_view);
        return Shadows::Directional::SampleVisibility(shadows, trace, worldPosition, normal, directionToLight, float2(pixel));
    }

    const float screenVisibility = GConstants.m_directionalLightScreenShadow.Load(uint3(pixel, 0));
    return Shadows::Directional::SampleVisibility(
        shadows, screenVisibility, worldPosition, normal, directionToLight, float2(pixel));
}
