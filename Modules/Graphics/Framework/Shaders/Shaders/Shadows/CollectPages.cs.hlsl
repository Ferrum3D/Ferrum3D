#include <Shaders/Shadows/Shadows.h>

[[vk::push_constant]] ShadowCollectConstants GConstants;

uint AppendIndex(const uint counter)
{
    RWStructuredBuffer<uint> counters = GConstants.m_counters.Get();
    uint listIndex;
    InterlockedAdd(counters[counter], 1, listIndex);
    return listIndex;
}


FE_NUM_THREADS(kShadowThreadCount, 1, 1)
void main(uint3 thread : SV_DispatchThreadID)
{
    const uint physicalPage = thread.x;
    if (physicalPage >= kShadowPhysicalPageCount)
        return;

    const uint owner = GConstants.m_owners.Load(physicalPage);
    if (owner == kShadowNoOwner)
    {
        GConstants.m_freePages.Store(AppendIndex(kShadowFreeCounter), physicalPage);
        return;
    }

    if ((GConstants.m_pageTable.Load(owner) & kShadowPageRequested) == 0)
        GConstants.m_evictablePages.Store(AppendIndex(kShadowEvictableCounter), physicalPage);
}
