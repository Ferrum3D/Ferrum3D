#include <Shaders/Shadows/ShadowPages.hlsli>

[[vk::push_constant]] ShadowPageMaskConstants GConstants;
groupshared float Mask[kShadowBlockPageCount];

FE_NUM_THREADS(kShadowThreadCount, 1, 1)
void main(uint lane : SV_GroupThreadID, uint3 group : SV_GroupID)
{
    const ShadowPageMaskTarget target = GConstants.m_targets.LoadElement(group.x);
    uint size = target.m_pagesPerAxis;
    // NonUniform keeps the descriptor in scalar registers across the loop, see Descriptors.hlsli.
    for (uint index = lane; index < size * size; index += kShadowThreadCount)
    {
        const uint2 page = uint2(index % size, index / size);
        const uint entry = GConstants.m_pageTable.LoadNonUniform(Shadows::GetPageIndex(target.m_level, target.m_pageOrigin,
                                                                                       page * kShadowPageSize));
        const float value = (entry & target.m_requiredFlags) == target.m_requiredFlags ? 0.0f : 1.0f;
        Mask[index] = value;
        target.m_mips[0].StoreNonUniform(page, value);
    }

    GroupMemoryBarrierWithGroupSync();
    for (uint mip = 1; size > 1; ++mip)
    {
        const uint nextSize = size / 2;
        // Each iteration reads a disjoint 2x2 block before anyone overwrites LDS.
        float values[4];
        for (uint item = 0; item < 4; ++item)
        {
            const uint index = lane + item * kShadowThreadCount;
            float value = 1.0f;
            if (index < nextSize * nextSize)
            {
                const uint source = (index / nextSize * 2) * size + index % nextSize * 2;
                value = min(min(Mask[source], Mask[source + 1]), min(Mask[source + size], Mask[source + size + 1]));
                target.m_mips[mip].StoreNonUniform(uint2(index % nextSize, index / nextSize), value);
            }

            values[item] = value;
        }

        GroupMemoryBarrierWithGroupSync();
        for (uint item = 0; item < 4; ++item)
        {
            const uint index = lane + item * kShadowThreadCount;
            if (index < nextSize * nextSize)
                Mask[index] = values[item];
        }

        GroupMemoryBarrierWithGroupSync();
        size = nextSize;
    }
}
