#include <Shaders/Shadows/Shadows.h>

[[vk::push_constant]] ShadowClearAtlasConstants GConstants;

static const uint kTexelsPerThread = kShadowPageSize * kShadowPageSize / kShadowThreadCount;

// One group per atlas page; groups beyond the pages drawn this frame exit. Zero is the farthest reverse-Z depth.
FE_NUM_THREADS(kShadowThreadCount, 1, 1)
void main(uint lane : SV_GroupThreadID, uint3 group : SV_GroupID)
{
    if (group.x >= min(GConstants.m_counters.Load(kShadowAllocatedCounter), kShadowPhysicalPageCount))
        return;

    const uint physicalPage = GConstants.m_dirtyPages.Load(group.x);
    const uint2 pageOrigin = uint2(physicalPage % kShadowAtlasPagesPerAxis, physicalPage / kShadowAtlasPagesPerAxis);
    for (uint texelIndex = 0; texelIndex < kTexelsPerThread; ++texelIndex)
    {
        const uint linearIndex = texelIndex * kShadowThreadCount + lane;
        const uint2 texel = uint2(linearIndex % kShadowPageSize, linearIndex / kShadowPageSize);
        GConstants.m_atlas.Store(pageOrigin * kShadowPageSize + texel, 0);
    }
}
