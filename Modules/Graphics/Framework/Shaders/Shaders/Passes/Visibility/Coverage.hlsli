#pragma once
#include <Shaders/Passes/MeshPass/MaterialAttributes.hlsli>

struct CoverageVertex
{
    float4 m_position : SV_Position;
#if MATERIAL_ATTRIBUTES
    float2 m_uv : TEXCOORD1;
    nointerpolation uint m_materialRow : TEXCOORD2;
#endif
};


struct CoveragePrimitive
{
    nointerpolation uint2 m_visibility : TEXCOORD0;
};


struct CoverageInput
{
    [[vk::ext_decorate(5271)]] nointerpolation uint2 m_visibility : TEXCOORD0;
#if MATERIAL_ATTRIBUTES
    float2 m_uv : TEXCOORD1;
    nointerpolation uint m_materialRow : TEXCOORD2;
#endif
};

// DXC exposes the mesh per-primitive decoration through SPIR-V attributes; coverage pixel shaders declare it on main.
#define FE_COVERAGE_PIXEL_SHADER [[vk::ext_extension("SPV_EXT_mesh_shader")]] [[vk::ext_capability(5283)]]
