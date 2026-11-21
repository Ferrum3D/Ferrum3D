#pragma once
#include <Shaders/Streaming/TextureFeedback.h>
#include <Shaders/Tables/TextureResidencyMapTable.hlsli>
#include <Shaders/Tables/TextureResidencyTable.hlsli>

namespace TextureStreaming
{
    //! Tables of the texture streamer that limit sampling of partially resident textures to their resident tiles.
    struct Residency
    {
        TextureResidencyTable m_textures;
        TextureResidencyMapTable m_maps;
    };


    //! Returns the most detailed mip that is resident around the coordinate, and 0 for textures that are not partially
    //! resident. The streamer keeps the neighbors of every resident tile resident, so filtering stays inside them.
    float GetMinLod(const Residency residency, const uint descriptor, const float2 uv)
    {
        if (descriptor >= kTextureResidencyRowCount || residency.m_textures.m_pageTableAddress.GetDeviceAddress() == 0)
            return 0.0f;

        // Rows are 16-byte aligned, which lets the compiler issue one load for the whole layout.
        const BufferPointer row = residency.m_textures.ReadRow(descriptor).m_layout.m_ptr;
        const uint4 layout = vk::RawBufferLoad<uint4>(NonUniformResourceIndex(row.GetDeviceAddress()), 16);
        if (layout.x == kInvalidIndex)
            return 0.0f;

        const uint2 grid = uint2(layout.y & 0xffff, layout.y >> 16);
        const uint2 region = min(uint2(frac(uv) * asfloat(layout.zw)), grid - 1);
        const uint index = region.y * grid.x + region.x;
        const uint word = residency.m_maps.ReadRow(layout.x + (index >> 2)).m_regions.Get();
        return float(word >> ((index & 3) * 8) & 0xff);
    }


    //! The MinLod operand keeps isotropic and anisotropic filtering inside the resident mips.
    template<typename T>
    T SampleGrad(const Residency residency, const Texture2DDescriptor<T> texture, const SamplerState samplerState,
                 const float2 uv, const float2 dx, const float2 dy)
    {
        const float minLod = GetMinLod(residency, texture.m_index, uv);
        return texture.SampleGradNonUniform(samplerState, uv, dx, dy, minLod);
    }


    //! Uses implicit derivatives, so call it from a pixel shader before any divergent return.
    template<typename T>
    T SampleBias(const Residency residency, const Texture2DDescriptor<T> texture, const SamplerState samplerState,
                 const float2 uv, const float lodBias)
    {
        const float minLod = GetMinLod(residency, texture.m_index, uv);
        return texture.SampleBiasNonUniform(samplerState, uv, lodBias, minLod);
    }
} // namespace TextureStreaming
