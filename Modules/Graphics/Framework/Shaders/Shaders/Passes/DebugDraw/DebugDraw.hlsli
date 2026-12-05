#pragma once
#include <Shaders/Passes/DebugDraw/DebugDraw.h>

[[vk::push_constant]] DrawConstants GConstants;


float4 UnpackColor(const uint32_t color)
{
    return float4(color & 0xff, (color >> 8) & 0xff, (color >> 16) & 0xff, color >> 24) / 255.0f;
}


//! Opacity multiplier of a fragment at the given framebuffer position: occludedOpacity when scene geometry is in front.
float GetSceneVisibility(const float4 position, const float occludedOpacity)
{
    if (!GConstants.m_sceneDepth.IsValid())
        return 1.0f;

    const PassData pass = GConstants.m_pass.Load();
    const uint2 scenePixel = uint2(position.xy * pass.m_sceneDepthScale);
    const float sceneDepth = GConstants.m_sceneDepth.Load(uint3(scenePixel, 0));

    // Reverse-Z: the scene is in front when its depth is greater; the tolerance keeps lines on surfaces visible.
    const bool isOccluded = position.z < sceneDepth * 0.999f;
    return isOccluded ? occludedOpacity : 1.0f;
}
