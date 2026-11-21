#include <Shaders/Shadows/Shadows.h>

[[vk::push_constant]] ShadowAllocateConstants GConstants;
groupshared uint2 Prefix[kShadowBlockPageCount];

uint GetBlockPriority(const uint block)
{
    if (block < GConstants.m_levelCount)
        return block;

    const uint local = block - GConstants.m_levelCount;
    return GConstants.m_levelCount + (local % kLocalShadowMipCount) * kLocalShadowMaxMapCount + local / kLocalShadowMipCount;
}


// Deterministic ranks reserve coarse coverage first, then fine directional light levels and local mips from near to far.
void RankRequests(const uint lane, const uint block)
{
    const uint first = block * kShadowBlockPageCount;
    for (uint item = lane; item < kShadowBlockPageCount; item += kShadowThreadCount)
    {
        const uint entry = GConstants.m_pageTable.Load(first + item);
        const bool isRequested = (entry & kShadowPageRequested) != 0;
        const bool needsBacking = GConstants.m_phase == 0 ? isRequested
            : isRequested && (entry & (kShadowPageAllocated | kShadowPageAdmitted)) == kShadowPageAdmitted;
        const bool isCoarse = (entry & kShadowPageCoarse) != 0;
        Prefix[item] = uint2(needsBacking && isCoarse ? 1 : 0, needsBacking && !isCoarse ? 1 : 0);
    }

    GroupMemoryBarrierWithGroupSync();
    for (uint offset = 1; offset < kShadowBlockPageCount; offset *= 2)
    {
        uint2 values[4];
        for (uint item = 0; item < 4; ++item)
        {
            const uint index = lane + item * kShadowThreadCount;
            values[item] = Prefix[index] + (index >= offset ? Prefix[index - offset] : uint2(0, 0));
        }

        GroupMemoryBarrierWithGroupSync();
        for (uint item = 0; item < 4; ++item)
            Prefix[lane + item * kShadowThreadCount] = values[item];

        GroupMemoryBarrierWithGroupSync();
    }

    const uint order = GetBlockPriority(block);
    if (lane == 0)
    {
        const uint2 counts = Prefix[kShadowBlockPageCount - 1];
        GConstants.m_counters.Store(kShadowPendingCounter + order, counts.x);
        GConstants.m_counters.Store(kShadowPendingCounter + kShadowMaxBlockCount + order, counts.y);
    }

    for (uint item = lane; item < kShadowBlockPageCount; item += kShadowThreadCount)
    {
        const uint entry = GConstants.m_pageTable.Load(first + item);
        const bool isCoarse = (entry & kShadowPageCoarse) != 0;
        const uint slot = order + (isCoarse ? 0 : kShadowMaxBlockCount);
        const uint rank = isCoarse ? Prefix[item].x : Prefix[item].y;
        GConstants.m_requestRanks.Store(first + item, (slot << 16) | (rank - 1));
    }
}


uint GetRequestRank(const uint index)
{
    const uint packed = GConstants.m_requestRanks.Load(index);
    uint rank = packed & 0xffffu;
    for (uint slot = 0; slot < (packed >> 16); ++slot)
        rank += GConstants.m_counters.Load(kShadowPendingCounter + slot);

    return rank;
}


uint AllocateEntry(RWStructuredBuffer<uint> counters, const uint index, const uint entry)
{
    const uint rank = GetRequestRank(index);
    const uint freeCount = counters[kShadowFreeCounter];
    uint physicalPage;
    if (rank < freeCount)
    {
        physicalPage = GConstants.m_freePages.Load(rank);
    }
    else
    {
        const uint evictableIndex = rank - freeCount;
        if (evictableIndex >= counters[kShadowEvictableCounter])
        {
            InterlockedAdd(counters[kShadowOverflowCounter], 1);
            return entry;
        }

        physicalPage = GConstants.m_evictablePages.Load(evictableIndex);
        GConstants.m_pageTable.Store(GConstants.m_owners.Load(physicalPage), 0);
    }

    const uint allocated = entry | kShadowPageAllocated | kShadowPageDirty | physicalPage;
    GConstants.m_owners.Store(physicalPage, index);
    GConstants.m_pageTable.Store(index, allocated);

    uint dirtyIndex;
    InterlockedAdd(counters[kShadowAllocatedCounter], 1, dirtyIndex);
    GConstants.m_dirtyPages.Store(dirtyIndex, physicalPage);
    return allocated;
}


FE_NUM_THREADS(kShadowThreadCount, 1, 1)
void main(uint lane : SV_GroupThreadID, uint3 group : SV_GroupID, uint3 thread : SV_DispatchThreadID)
{
    if (GConstants.m_phase == 0 || GConstants.m_phase == 2)
    {
        RankRequests(lane, group.x);
        return;
    }

    const uint index = thread.x;
    if (index >= GConstants.m_pageCount)
        return;

    RWStructuredBuffer<uint> counters = GConstants.m_counters.Get();
    const uint entry = GConstants.m_pageTable.Load(index);
    const bool isRequested = (entry & kShadowPageRequested) != 0;
    if (GConstants.m_phase == 1)
    {
        if (!isRequested)
            return;

        if (GetRequestRank(index) < kShadowPhysicalPageCount)
        {
            GConstants.m_pageTable.Store(index, entry | kShadowPageAdmitted);
        }
        else
        {
            if ((entry & kShadowPageAllocated) != 0)
                GConstants.m_owners.Store(entry & kShadowPhysicalPageMask, kShadowNoOwner);

            GConstants.m_pageTable.Store(index, entry & (kShadowPageRequested | kShadowPageCoarse | kShadowPageDynamic));
        }

        return;
    }

    const bool needsBacking = isRequested && (entry & kShadowPageAllocated) == 0;
    const bool isAdmitted = (entry & kShadowPageAdmitted) != 0;
    const uint result = needsBacking && isAdmitted ? AllocateEntry(counters, index, entry) : entry;
    if (needsBacking && !isAdmitted)
        InterlockedAdd(counters[kShadowOverflowCounter], 1);

    const uint block = index / kShadowBlockPageCount;
    const bool isDirty = (result & (kShadowPageAllocated | kShadowPageDirty)) == (kShadowPageAllocated | kShadowPageDirty);

    // Requested entries are never evicted by this pass, so only this thread stores them. The views of a skipped block draw
    // again once these counts are read back.
    const ShadowScroll scroll = GConstants.m_scroll.Load(block);
    if (isRequested && isDirty && scroll.m_skipsStatic != 0)
        GConstants.m_pageTable.Store(index, result | kShadowPageUndrawn);

    // Groups cover a quarter of a block, so the entries of a wave belong to one block.
    const uint dirtyCount = WaveActiveCountBits(isDirty);
    if (WaveIsFirstLane() && dirtyCount != 0)
        InterlockedAdd(counters[kShadowBlockDirtyCounter + block], dirtyCount);
}
