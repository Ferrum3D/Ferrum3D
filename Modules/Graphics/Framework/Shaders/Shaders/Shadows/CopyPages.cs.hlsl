#include <Shaders/Shadows/Shadows.h>

[[vk::push_constant]] ShadowCopyPagesConstants GConstants;

//! The threads of a group cover a block of 16x16 texels, and each wave of 64 threads an 8x8 tile of it: textures are stored
//! in small 2D tiles, so rows of texels would touch a sliver of many tiles per wave.
static const uint kBlockSize = 16;
static const uint kBlocksPerPage = (kShadowPageSize / kBlockSize) * (kShadowPageSize / kBlockSize);
//! Blocks whose loads are issued before their stores: a store may alias a later load, so the compiler keeps them in order.
static const uint kBlocksPerBatch = 4;


uint2 GetBlockTexel(const uint lane)
{
    const uint x = (lane & 7) | (((lane >> 6) & 1) << 3);
    const uint y = ((lane >> 3) & 7) | (((lane >> 7) & 1) << 3);
    return uint2(x, y);
}


// One group per atlas page copies the static depth of requested entries; dynamic casters are added on top.
FE_NUM_THREADS(kShadowThreadCount, 1, 1)
void main(uint lane : SV_GroupThreadID, uint3 group : SV_GroupID)
{
    const uint physicalPage = group.x;
    const uint owner = GConstants.m_owners.Load(physicalPage);
    if (owner == kShadowNoOwner)
        return;

    if (GConstants.m_block != kShadowNoOwner && owner / kShadowBlockPageCount != GConstants.m_block)
        return;

    const uint flags = kShadowPageRequested | kShadowPageDynamic;
    if ((GConstants.m_pageTable.Load(owner) & flags) != flags)
        return;

    const uint2 pageOrigin = uint2(physicalPage % kShadowAtlasPagesPerAxis, physicalPage / kShadowAtlasPagesPerAxis);
    const uint2 laneTexel = pageOrigin * kShadowPageSize + GetBlockTexel(lane);
    const uint blocksPerRow = kShadowPageSize / kBlockSize;
    // NonUniform keeps the descriptor in scalar registers across the loop, see Descriptors.hlsli.
    [loop] for (uint firstBlock = 0; firstBlock < kBlocksPerPage; firstBlock += kBlocksPerBatch)
    {
        uint2 texels[kBlocksPerBatch];
        uint depths[kBlocksPerBatch];
        [unroll] for (uint index = 0; index < kBlocksPerBatch; ++index)
        {
            const uint block = firstBlock + index;
            texels[index] = laneTexel + uint2(block % blocksPerRow, block / blocksPerRow) * kBlockSize;
            depths[index] = GConstants.m_source.LoadNonUniform(uint3(texels[index], 0));
        }

        [unroll] for (uint index = 0; index < kBlocksPerBatch; ++index)
            GConstants.m_target.StoreNonUniform(texels[index], depths[index]);
    }
}
