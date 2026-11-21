#pragma once
#include <Graphics/Core/Buffer.h>
#include <Graphics/Core/Fence.h>
#include <festd/base.h>
#include <festd/span.h>
#include <type_traits>

namespace FE::Graphics::Core
{
    struct FrameGraph;


    //! Host-visible copies of GPU buffers, read once the frames that recorded them complete. Each buffer of the ring
    //! holds one copy, so several copies can be in flight; completed copies are reported oldest first.
    struct ReadbackRing final
    {
        static constexpr uint32_t kMaxBufferCount = 4;

        explicit ReadbackRing(uint32_t bufferCount = 3);

        //! False while every buffer holds a copy that has not been consumed.
        [[nodiscard]] bool CanSchedule() const;

        //! Records a copy of the source in the graph. Returns false when no buffer is available.
        bool Schedule(FrameGraph& graph, BufferView source, Env::Name name);

        //! Calls consume(festd::span<const std::byte> data, uint64_t fenceValue) for every completed copy, oldest first,
        //! and makes its buffer available again.
        template<class TFunction>
        void ConsumeCompleted(TFunction&& consume);

        //! Copies scheduled so far are dropped when they complete instead of being reported.
        void Discard();

        //! Some copy has not been consumed yet.
        [[nodiscard]] bool HasPending() const;

        //! Some copy has not completed on the GPU, which may still write its buffer.
        [[nodiscard]] bool IsInFlight() const;

    private:
        struct Slot final
        {
            Rc<Buffer> m_buffer;
            FenceSyncPoint m_fence;
            uint32_t m_byteSize = 0;
            bool m_isPending = false;
        };

        [[nodiscard]] Slot* FindOldestCompleted();

        festd::array<Slot, kMaxBufferCount> m_slots;
        uint32_t m_bufferCount = 0;
        uint64_t m_discardedFenceValue = 0;
    };


    template<class TFunction>
    void ReadbackRing::ConsumeCompleted(TFunction&& consume)
    {
        while (Slot* slot = FindOldestCompleted())
        {
            if (slot->m_fence.m_value > m_discardedFenceValue)
            {
                const auto* data = static_cast<const std::byte*>(slot->m_buffer->Map());
                slot->m_buffer->InvalidateMappedRange(0, slot->m_byteSize);
                consume(festd::span<const std::byte>(data, slot->m_byteSize), slot->m_fence.m_value);
                slot->m_buffer->Unmap();
            }

            slot->m_isPending = false;
        }
    }


    //! The latest value of a GPU structure, which arrives a few frames after the frame that wrote it.
    template<class T, uint32_t TBufferCount = 3>
    struct Readback final
    {
        static_assert(std::is_trivially_copyable_v<T>);

        //! Records a copy of the first sizeof(T) bytes of the source. Returns false while every copy is in flight.
        bool Schedule(FrameGraph& graph, const BufferView source, const Env::Name name)
        {
            FE_Assert(source.m_slice.m_size >= sizeof(T));
            return m_ring.Schedule(graph, source.Slice(0, sizeof(T)), name);
        }

        //! Stores the newest value that arrived since the last call and drops older ones.
        bool TryGetLatestValue(T& value)
        {
            bool hasValue = false;
            m_ring.ConsumeCompleted([&](const festd::span<const std::byte> data, uint64_t) {
                memcpy(&value, data.data(), sizeof(T));
                hasValue = true;
            });

            return hasValue;
        }

        [[nodiscard]] bool CanSchedule() const
        {
            return m_ring.CanSchedule();
        }

        //! Values of copies scheduled so far are never reported.
        void Discard()
        {
            m_ring.Discard();
        }

        [[nodiscard]] bool HasPending() const
        {
            return m_ring.HasPending();
        }

        [[nodiscard]] bool IsInFlight() const
        {
            return m_ring.IsInFlight();
        }

    private:
        ReadbackRing m_ring{ TBufferCount };
    };
} // namespace FE::Graphics::Core
