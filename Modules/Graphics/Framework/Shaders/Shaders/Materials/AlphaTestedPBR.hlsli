#pragma once
#include <Shaders/Base/Base.h>
#include <Shaders/Base/StaticSamplers.hlsli>
#include <Shaders/Streaming/TextureStreaming.hlsli>

//! Shared by every technique of the material, so their reflected parameter layouts match.
struct MaterialParameters
{
    //! Coverage is in alpha; its mips must preserve coverage at AlphaCutoff.
    Texture2DDescriptor<float4> BaseColor;
    float AlphaCutoff;
    Texture2DDescriptor<float2> Normal;
    Texture2DDescriptor<float> Roughness;
};


namespace AlphaTestedPBR
{
    //! Uses implicit derivatives, so call it from a pixel shader before any divergent return. lodBias is the texture LOD
    //! bias of the view, e.g. for temporal upscaling, which shading applies to the same texture.
    bool IsCovered(const TextureStreaming::Residency residency, const MaterialParameters material, const float2 uv,
                   const float lodBias = 0.0f)
    {
        return TextureStreaming::SampleBias(residency, material.BaseColor, GLinearWrapSampler, uv, lodBias).a
            >= material.AlphaCutoff;
    }
} // namespace AlphaTestedPBR
