#pragma once
#include <Shaders/Base/Packing.hlsli>
#include <Shaders/Lighting/LocalLighting.h>

struct DecodedLocalLight
{
    float4 m_positionRange;
    float4 m_colorCandela;
    float4 m_directionOuterCos;
    float4 m_cone;
};


DecodedLocalLight DecodeLocalLight(const float4 positionRange, const LocalLightShading shading)
{
    const bool isPoint = shading.m_coneAngles == kLocalPointLightCone;
    const float innerAngle = float(shading.m_coneAngles & 65535u) / kLocalLightConeAngleScale;
    const float outerAngle = float(shading.m_coneAngles >> 16) / kLocalLightConeAngleScale;
    DecodedLocalLight light;
    light.m_positionRange = positionRange;
    light.m_colorCandela = float4(Math::Pack::R11G11B10FloatToRGB32Float(shading.m_color) * shading.m_colorMultiplier, 1);
    light.m_directionOuterCos = float4(Math::Pack::Octahedral16SnormToNormal(shading.m_direction), isPoint ? -1 : cos(outerAngle));
    light.m_cone = float4(isPoint ? -1 : cos(innerAngle), 0, 0, 0);
    return light;
}


DecodedLocalLight LoadLocalLight(LocalLightingBinding binding, uint index)
{
    const LocalLightTable::Row row = binding.m_lights.ReadRow(index);
    return DecodeLocalLight(row.m_positionRange.Get(), row.m_shading.Get());
}


//! LoadLocalLight for an index that is the same in every lane, e.g. in loops scalarized by light. Constants are read with
//! vector loads, which the compiler cannot prove uniform, so the light is moved to scalar registers explicitly.
DecodedLocalLight LoadUniformLocalLight(LocalLightingBinding binding, uint index)
{
    DecodedLocalLight light = LoadLocalLight(binding, index);
    light.m_positionRange = WaveReadLaneFirst(light.m_positionRange);
    light.m_colorCandela = WaveReadLaneFirst(light.m_colorCandela);
    light.m_directionOuterCos = WaveReadLaneFirst(light.m_directionOuterCos);
    light.m_cone = WaveReadLaneFirst(light.m_cone);
    return light;
}
