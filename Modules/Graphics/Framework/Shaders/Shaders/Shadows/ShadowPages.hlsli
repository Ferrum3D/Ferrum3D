#pragma once
#include <Shaders/Shadows/Shadows.h>

//! Page table and atlas of the virtual shadow maps, shared by the sun clip levels and the local light mips.
namespace Shadows
{
    //! World page shown at a page of a level; it stays the same while the level scrolls by whole pages.
    int2 GetWorldPage(const int2 pageOrigin, const uint2 levelPage)
    {
        return int2(levelPage) + int2(pageOrigin.x, -pageOrigin.y);
    }


    //! Entries are addressed toroidally by world page, so scrolling keeps the entries of pages that remain in the level.
    uint GetEntryIndex(const uint block, const int2 worldPage)
    {
        const uint2 slot = uint2(worldPage & int2(kShadowBlockPagesPerAxis - 1, kShadowBlockPagesPerAxis - 1));
        return block * kShadowBlockPageCount + slot.y * kShadowBlockPagesPerAxis + slot.x;
    }


    uint GetPageIndex(const uint block, const int2 pageOrigin, const uint2 texel)
    {
        return GetEntryIndex(block, GetWorldPage(pageOrigin, texel / kShadowPageSize));
    }


    uint2 GetAtlasTexel(const uint pageEntry, const uint2 texel)
    {
        const uint physicalPage = pageEntry & kShadowPhysicalPageMask;
        const uint2 pageOrigin = uint2(physicalPage % kShadowAtlasPagesPerAxis, physicalPage / kShadowAtlasPagesPerAxis);
        return pageOrigin * kShadowPageSize + texel % kShadowPageSize;
    }


    //! Whether the page holds this frame's casters and may be sampled.
    bool IsBacked(const uint entry)
    {
        const uint flags = kShadowPageAllocated | kShadowPageRequested;
        return (entry & (flags | kShadowPageUndrawn)) == flags;
    }


    //! Depth of one texel in the page of the entry, or zero, which occludes nothing, when the page is not backed.
    uint LoadTexelBits(const ShadowBinding binding, const uint entry, const uint2 texel)
    {
        if (!IsBacked(entry))
            return 0;

        // Shadow rays read texels in loops, where NonUniform keeps the descriptors in scalar registers; see Descriptors.hlsli.
        const uint3 atlasTexel = uint3(GetAtlasTexel(entry, texel), 0);
        [branch] if ((entry & kShadowPageDynamic) != 0)
            return binding.m_atlas.LoadNonUniform(atlasTexel);

        return binding.m_staticAtlas.LoadNonUniform(atlasTexel);
    }


    void RequestEntry(RWStructuredBuffer<uint> requests, const uint index, const uint flags, const bool isFeedback)
    {
        const uint address = isFeedback ? index / 32 : index;
        const uint bits = isFeedback ? 1u << (index % 32) : flags;
        if ((requests[address] & bits) != bits)
            InterlockedOr(requests[address], bits);
    }


    //! Request the pages of a block of size texels per axis within the radius in texels around the texel.
    void RequestTexels(RWStructuredBuffer<uint> requests, const uint block, const int2 pageOrigin, const float2 texel,
                       const float radius, const uint size, const uint flags, const bool isFeedback)
    {
        const int2 center = int2(floor(texel));
        const int footprint = int(ceil(radius));
        const uint2 firstPage = uint2(clamp(center - footprint, 0, int(size) - 1)) / kShadowPageSize;
        const uint2 lastPage = uint2(clamp(center + footprint, 0, int(size) - 1)) / kShadowPageSize;
        for (uint y = firstPage.y; y <= lastPage.y; ++y)
        {
            for (uint x = firstPage.x; x <= lastPage.x; ++x)
                RequestEntry(requests, GetEntryIndex(block, GetWorldPage(pageOrigin, uint2(x, y))), flags, isFeedback);
        }
    }


    //! World size of a camera pixel at the position.
    float GetCameraPixelSize(const float4 cameraPositionFootprint, const bool isOrthographic, const float3 worldPosition)
    {
        const float distance = length(worldPosition - cameraPositionFootprint.xyz);
        return cameraPositionFootprint.w * (isOrthographic ? 1.0f : distance);
    }


    //! Continuous level of a camera pixel relative to texels of the first level. Pixels finer than those texels have
    //! negative levels, which do not blend.
    float GetPixelLevel(const float pixelSize, const float firstTexelSize, const float levelBias)
    {
        return log2(max(pixelSize / firstTexelSize, 1e-6f)) + levelBias;
    }


    //! World size of the texels at the continuous level, which changes smoothly across the levels that receivers select.
    float GetContinuousTexelSize(const float firstTexelSize, const float pixelLevel, const uint level)
    {
        return firstTexelSize * exp2(max(pixelLevel, float(level) - 1.0f));
    }


    //! Integer level of a receiver, no finer than minLevel, and the weight of the next coarser level in the upper part of
    //! the range of its continuous level, so that resolution does not change abruptly where receivers switch levels.
    struct LevelBlend
    {
        uint m_level;
        float m_coarserWeight;
    };


    LevelBlend GetLevelBlend(const float pixelLevel, const uint minLevel, const uint levelCount)
    {
        LevelBlend result;
        const uint level = (uint)max(ceil(pixelLevel), 0.0f);
        result.m_level = min(max(level, minLevel), levelCount - 1);
        const float position = pixelLevel - (float(level) - 1.0f);
        result.m_coarserWeight = saturate((position - kShadowLevelBlendStart) / (1.0f - kShadowLevelBlendStart));
        if (result.m_level != level || result.m_level + 1 >= levelCount)
            result.m_coarserWeight = 0.0f;

        return result;
    }


    //! The level that a receiver reads: the selected one, or the next coarser one with its blend weight. Temporal filtering
    //! resolves the blend.
    uint SelectBlendedLevel(const float pixelLevel, const uint level, const uint levelCount, const float noise)
    {
        return level + (noise < GetLevelBlend(pixelLevel, level, levelCount).m_coarserWeight ? 1 : 0);
    }
} // namespace Shadows
