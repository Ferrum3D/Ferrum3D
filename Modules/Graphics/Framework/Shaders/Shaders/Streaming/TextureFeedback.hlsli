#pragma once
#include <Shaders/Streaming/TextureFeedback.h>
#include <Shaders/Tables/MaterialTextureTable.hlsli>

namespace TextureFeedback
{
#if FE_TEXTURE_FEEDBACK_GROUP_SIZE
    groupshared uint GFeedbackKeys[FE_TEXTURE_FEEDBACK_GROUP_SIZE];
    groupshared uint GFeedbackBits[FE_TEXTURE_FEEDBACK_GROUP_SIZE];
#endif

    //! The pixel of a 4x4 block that records feedback in a frame. Phases follow a Bayer matrix, so consecutive frames
    //! sample far apart pixels and every pixel is visited once per kTextureFeedbackPhaseCount frames.
    uint2 GetPhaseOffset(const uint phase)
    {
        const uint kOffsets[kTextureFeedbackPhaseCount] = { 0, 10, 2, 8, 5, 15, 7, 13, 1, 11, 3, 9, 4, 14, 6, 12 };
        const uint offset = kOffsets[phase % kTextureFeedbackPhaseCount];
        return uint2(offset & 3, offset >> 2);
    }


    bool IsRecordingPixel(const uint2 pixel, const uint phase)
    {
        return all(pixel % kTextureFeedbackBlockSize == GetPhaseOffset(phase));
    }


    uint2 GetTileGrid(const uint2 size, const uint2 shift)
    {
        return (size + (1u << shift) - 1) >> shift;
    }


    void StoreTileWord(const RWStructuredBufferDescriptor<uint> output, const uint word, const uint bits)
    {
#if FE_TEXTURE_FEEDBACK_GROUP_SIZE
        const uint slot = (word * 0x9e3779b9u) >> (32 - firstbithigh(FE_TEXTURE_FEEDBACK_GROUP_SIZE));
        uint previous;
        InterlockedCompareExchange(GFeedbackKeys[slot], kInvalidIndex, word, previous);
        if (previous == kInvalidIndex || previous == word)
        {
            InterlockedOr(GFeedbackBits[slot], bits);
            return;
        }
#endif
        InterlockedOr(output.Get()[word], bits);
    }


    void MarkTile(const RWStructuredBufferDescriptor<uint> output, const uint word, const uint bit)
    {
        if (WaveActiveAllEqual(word))
        {
            const uint bits = WaveActiveBitOr(bit);
            if (WaveIsFirstLane())
                StoreTileWord(output, WaveReadLaneFirst(word), bits);
        }
        else
        {
            StoreTileWord(output, word, bit);
        }
    }


    //! Marks the tile of the mip that the sample reads first: the floor of its LOD, as trilinear filtering also reads the
    //! next mip, which the streamer requests as a parent tile.
    void Record(const RWStructuredBufferDescriptor<uint> output, const MaterialTextureTable::Row texture, const float2 uv,
                const float2 uvDx, const float2 uvDy)
    {
        const uint start = texture.m_feedbackOffset.Get();
        if (start == kInvalidIndex)
            return;

        const uint2 size = texture.m_size.Get();
        const uint packedShift = texture.m_tileShift.Get();
        const uint2 shift = uint2(packedShift & 0xff, packedShift >> 8 & 0xff);
        const float2 dx = uvDx * float2(size);
        const float2 dy = uvDy * float2(size);
        const float footprint = max(dot(dx, dx), dot(dy, dy));
        const uint mip = uint(clamp(0.5f * log2(max(footprint, 1.0f)), 0.0f, float(texture.m_mipCount.Get() - 1)));
        uint word = start;
        uint2 mipSize = size;
        for (uint level = 0; level < mip; ++level)
        {
            const uint2 grid = GetTileGrid(mipSize, shift);
            word += (grid.x * grid.y + 31) >> 5;
            mipSize = max(mipSize >> 1, 1u);
        }

        const uint2 texel = min(uint2(frac(uv) * float2(mipSize)), mipSize - 1);
        const uint2 tile = texel >> shift;
        const uint index = tile.y * GetTileGrid(mipSize, shift).x + tile.x;
        MarkTile(output, word + (index >> 5), 1u << (index & 31));
    }


    //! Records a sample of a material texture whose descriptor is listed in the material texture rows.
    void RecordSample(const RWStructuredBufferDescriptor<uint> output, const MaterialTextureTable table,
                      const DB::Slice<MaterialTextureTable> textures, const uint descriptor, const float2 uv, const float2 uvDx,
                      const float2 uvDy)
    {
        if (!output.IsValid())
            return;

        for (uint index = 0; index < textures.m_count; ++index)
        {
            const MaterialTextureTable::Row row = table.ReadRow(textures.At(index));
            if (row.m_descriptor.Get() == descriptor)
            {
                Record(output, row, uv, uvDx, uvDy);
                return;
            }
        }
    }
} // namespace TextureFeedback
