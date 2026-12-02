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
        const uint32_t byteSize = source.m_slice.m_size;
        Slot* slot = AcquireSlot(graph, byteSize, name);
        if (slot == nullptr)
            return false;

        graph.AddCopyPass(BufferView(slot->m_buffer.Get(), BufferSlice{ 0, byteSize }), source);
        return true;
    }


    bool ReadbackRing::Schedule(FrameGraph& graph, const TextureView source, const Env::Name name)
    {
        const TextureDesc& desc = source.GetBaseDesc();
        const FormatInfo formatInfo{ desc.m_imageFormat };
        FE_Assert(!formatInfo.m_isBlockCompressed, "Texture readbacks do not support block compressed formats");

        const uint32_t byteSize = formatInfo.CalculateMipByteSize(desc.GetSize2D(), source.m_subresource.m_mostDetailedMipSlice);
        Slot* slot = AcquireSlot(graph, byteSize, name);
        if (slot == nullptr)
            return false;

        graph.AddCopyPass(BufferView(slot->m_buffer.Get(), BufferSlice{ 0, byteSize }), source);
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


    void ReadbackRing::Reset()
    {
        FE_Assert(!IsInFlight(), "Readback buffers are released while the GPU may still write them");
        for (Slot& slot : m_slots)
            slot = {};
    }


    ReadbackRing::Slot* ReadbackRing::AcquireSlot(FrameGraph& graph, const uint32_t byteSize, const Env::Name name)
    {
        Slot* slot = nullptr;
        for (uint32_t index = 0; index < m_bufferCount && slot == nullptr; ++index)
        {
            if (!m_slots[index].m_isPending)
                slot = &m_slots[index];
        }

        if (slot == nullptr)
            return nullptr;

        if (!slot->m_buffer || slot->m_buffer->GetDesc().m_size < byteSize)
        {
            slot->m_buffer = Buffer::CreateByteAddress(graph.GetDevice(), name, byteSize);
            constexpr ResourceCommitParams params{ .m_bindFlags = BarrierAccessFlags::kCopyDest,
                                                   .m_memory = ResourceMemory::kHostRandomAccess };
            graph.GetResourcePool()->CommitBufferMemory(slot->m_buffer.Get(), params);
        }

        slot->m_fence = graph.GetGraphicsQueue()->GetCurrentFence();
        slot->m_byteSize = byteSize;
        slot->m_isPending = true;
        return slot;
    }


    bool TextureReadback::Schedule(FrameGraph& graph, const TextureView source, const Env::Name name)
    {
        if (m_ring.HasPending() || !m_ring.Schedule(graph, source, name))
            return false;

        const TextureDesc& desc = source.GetBaseDesc();
        const uint32_t mipIndex = source.m_subresource.m_mostDetailedMipSlice;
        m_size = Vector2UInt(Math::Max(1u, desc.m_width >> mipIndex), Math::Max(1u, desc.m_height >> mipIndex));
        m_format = desc.m_imageFormat;
        return true;
    }


    bool TextureReadback::TryGetLatest(festd::vector<std::byte>& texels, Vector2UInt& size, Format& format)
    {
        bool hasCopy = false;
        m_ring.ConsumeCompleted([&](const festd::span<const std::byte> data, uint64_t) {
            texels.assign(data.begin(), data.end());
            hasCopy = true;
        });

        size = m_size;
        format = m_format;
        return hasCopy;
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
