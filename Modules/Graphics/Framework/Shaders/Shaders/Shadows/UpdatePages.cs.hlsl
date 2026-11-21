#include <Shaders/Shadows/ShadowPages.hlsli>

[[vk::push_constant]] ShadowUpdateConstants GConstants;
groupshared uint Feedback[kShadowThreadCount / 32];

// The world page an entry addresses while its level starts at the origin page.
int2 GetEntryWorldPage(const uint2 slot, const int2 pageOrigin)
{
    const int2 levelOrigin = int2(pageOrigin.x, -pageOrigin.y);
    return levelOrigin + ((int2(slot) - levelOrigin) & int2(kShadowBlockPagesPerAxis - 1, kShadowBlockPagesPerAxis - 1));
}


FE_NUM_THREADS(kShadowThreadCount, 1, 1)
void main(uint3 thread : SV_DispatchThreadID, uint lane : SV_GroupThreadID)
{
    const uint index = thread.x;
    if (lane < kShadowThreadCount / 32)
    {
        const uint word = (index - lane) / 32 + lane;
        Feedback[lane] = GConstants.m_isReset != 0 ? 0 : GConstants.m_feedback.Load(word);
        GConstants.m_feedback.Store(word, 0);
    }

    GroupMemoryBarrierWithGroupSync();
    const bool wasRequested = GConstants.m_forceCoarsePages == 0 && (Feedback[lane / 32] & (1u << (index % 32))) != 0;
    if (index < kShadowCounterCount)
        GConstants.m_counters.Store(index, 0);

    if (GConstants.m_isReset != 0 && index < kShadowPhysicalPageCount)
        GConstants.m_owners.Store(index, kShadowNoOwner);

    if (index >= GConstants.m_pageCount)
        return;

    if (GConstants.m_isReset != 0)
    {
        GConstants.m_pageTable.Store(index, 0);
        return;
    }

    // Entries whose world page left the block when it scrolled, and the entries of discarded blocks, release their atlas page.
    const uint entry = GConstants.m_pageTable.Load(index);
    const uint block = index / kShadowBlockPageCount;
    const uint slotIndex = index % kShadowBlockPageCount;
    const uint2 slot = uint2(slotIndex % kShadowBlockPagesPerAxis, slotIndex / kShadowBlockPagesPerAxis);
    const ShadowScroll scroll = GConstants.m_scroll.Load(block);
    const bool isMoved = any(GetEntryWorldPage(slot, scroll.m_previousOrigin) != GetEntryWorldPage(slot, scroll.m_currentOrigin));
    if (isMoved || scroll.m_isReset != 0)
    {
        if ((entry & kShadowPageAllocated) != 0)
            GConstants.m_owners.Store(entry & kShadowPhysicalPageMask, kShadowNoOwner);

        GConstants.m_pageTable.Store(index, 0);
        return;
    }

    const uint clearedFlags = kShadowPageRequested | kShadowPageDynamic | kShadowPageCoarse | kShadowPageAdmitted
        | kShadowPageUndrawn | (scroll.m_keepsDirty != 0 ? 0 : kShadowPageDirty);
    GConstants.m_pageTable.Store(index, (entry & ~clearedFlags) | (wasRequested ? kShadowPageRequested : 0));
}
