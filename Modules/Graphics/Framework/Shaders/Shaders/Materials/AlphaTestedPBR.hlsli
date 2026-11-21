#pragma once
#include <Shaders/Base/Base.h>
#include <Shaders/Base/StaticSamplers.hlsli>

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
    //! Uses implicit derivatives, so call it from a pixel shader before any divergent return.
    bool IsCovered(const MaterialParameters material, const float2 uv)
    {
        return material.BaseColor.Sample(GLinearWrapSampler, uv).a >= material.AlphaCutoff;
    }
} // namespace AlphaTestedPBR
