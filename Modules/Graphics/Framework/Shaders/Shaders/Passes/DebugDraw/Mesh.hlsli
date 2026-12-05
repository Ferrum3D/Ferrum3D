#pragma once
#include <Shaders/Passes/DebugDraw/DebugDraw.hlsli>

struct PixelAttributes
{
    float4 m_position : SV_Position;
    float3 m_worldPosition : TEXCOORD0;
    float3 m_normal : NORMAL0;
    nointerpolation uint32_t m_drawIndex : TEXCOORD1;
};
