#include <Graphics/Core/FrameGraph/FrameGraph.h>
#include <Graphics/Core/GraphicsQueue.h>
#include <Graphics/Core/Readback.h>
#include <Graphics/Core/ResourcePool.h>

namespace FE::Graphics::Core
{
    ReadbackRing::ReadbackRing(const uint32_t bufferCount)
        : m_bufferCount(bufferCount)
    {
        FE_Assert(bufferCount > 0 && bufferCount <= kMaxBufferCount);
    }


    bool ReadbackRing::CanSchedule() const
    {
        for (uint32_t index = 0; index < m_bufferCount; ++index)
        {
            if (!m_slots[index].m_isPending)
                return true;
        }

        return false;
    }


    bool ReadbackRing::Schedule(FrameGraph& graph, const BufferView source, const Env::Name name)
    {
        Slot* slot = nullptr;
        for (uint32_t index = 0; index < m_bufferCount && slot == nullptr; ++index)
        {
            if (!m_slots[index].m_isPending)
                slot = &m_slots[index];
        }

        if (slot == nullptr)
            return false;

        const uint32_t byteSize = source.m_slice.m_size;
        if (!slot->m_buffer || slot->m_buffer->GetDesc().m_size < byteSize)
        {
            slot->m_buffer = Buffer::CreateByteAddress(graph.GetDevice(), name, byteSize);
            constexpr ResourceCommitParams params{ .m_bindFlags = BarrierAccessFlags::kCopyDest,
                                                   .m_memory = ResourceMemory::kHostRandomAccess };
            graph.GetResourcePool()->CommitBufferMemory(slot->m_buffer.Get(), params);
        }

        graph.AddCopyPass(BufferView(slot->m_buffer.Get(), BufferSlice{ 0, byteSize }), source);
        slot->m_fence = graph.GetGraphicsQueue()->GetCurrentFence();
        slot->m_byteSize = byteSize;
        slot->m_isPending = true;
        return true;
    }


    void ReadbackRing::Discard()
    {
        for (uint32_t index = 0; index < m_bufferCount; ++index)
        {
            const Slot& slot = m_slots[index];
            if (slot.m_isPending)
                m_discardedFenceValue = Math::Max(m_discardedFenceValue, slot.m_fence.m_value);
        }
    }


    bool ReadbackRing::HasPending() const
    {
        for (uint32_t index = 0; index < m_bufferCount; ++index)
        {
            if (m_slots[index].m_isPending)
                return true;
        }

        return false;
    }


    bool ReadbackRing::IsInFlight() const
    {
        for (uint32_t index = 0; index < m_bufferCount; ++index)
        {
            const Slot& slot = m_slots[index];
            if (slot.m_isPending && !slot.m_fence.IsReady())
                return true;
        }

        return false;
    }


    ReadbackRing::Slot* ReadbackRing::FindOldestCompleted()
    {
        Slot* oldest = nullptr;
        for (uint32_t index = 0; index < m_bufferCount; ++index)
        {
            Slot& slot = m_slots[index];
            if (!slot.m_isPending || !slot.m_fence.IsReady())
                continue;

            if (oldest == nullptr || slot.m_fence.m_value < oldest->m_fence.m_value)
                oldest = &slot;
        }

        return oldest;
    }
} // namespace FE::Graphics::Core
