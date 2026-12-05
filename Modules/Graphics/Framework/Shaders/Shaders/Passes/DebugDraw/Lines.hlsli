#pragma once
#include <Shaders/Passes/DebugDraw/DebugDraw.hlsli>

struct PixelAttributes
{
    float4 m_position : SV_Position;
    float4 m_color : COLOR0;
    //! Distance from the line center in output pixels across the quad.
    noperspective float m_edgeDistance : TEXCOORD0;
    nointerpolation float m_halfWidth : TEXCOORD1;
    nointerpolation float m_occludedOpacity : TEXCOORD2;
};
