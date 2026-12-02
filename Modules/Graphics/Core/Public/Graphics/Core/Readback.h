#pragma once
#include <Graphics/Core/Buffer.h>
#include <Graphics/Core/Fence.h>
#include <Graphics/Core/Texture.h>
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

        //! Records a copy of a single 2D texture subresource with tightly packed rows. Returns false when no buffer is
        //! available.
        bool Schedule(FrameGraph& graph, TextureView source, Env::Name name);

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

        //! Releases the buffers, e.g. before the device shuts down; the GPU must have finished every copy.
        void Reset();

    private:
        struct Slot final
        {
            Rc<Buffer> m_buffer;
            FenceSyncPoint m_fence;
            uint32_t m_byteSize = 0;
            bool m_isPending = false;
        };

        [[nodiscard]] Slot* FindOldestCompleted();
        Slot* AcquireSlot(FrameGraph& graph, uint32_t byteSize, Env::Name name);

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


    //! The newest copy of a 2D texture subresource, e.g. a viewport for a screenshot; it arrives a few frames after the
    //! frame that recorded it.
    //!
    //! Schedule during frame graph setup. The results are read once that setup finished, e.g. on the main thread after
    //! Renderer::WaitForScene returned in a later frame.
    struct TextureReadback final
    {
        //! Records a copy of the subresource. Returns false while the previous copy has not been consumed.
        bool Schedule(FrameGraph& graph, TextureView source, Env::Name name);

        //! Copies the texels of the newest completed copy and drops older ones; false while none completed.
        bool TryGetLatest(festd::vector<std::byte>& texels, Vector2UInt& size, Format& format);

        [[nodiscard]] bool HasPending() const
        {
            return m_ring.HasPending();
        }

        [[nodiscard]] bool IsInFlight() const
        {
            return m_ring.IsInFlight();
        }

        //! Releases the buffer; the GPU must have finished the copy.
        void Reset()
        {
            m_ring.Reset();
        }

    private:
        ReadbackRing m_ring{ 1 };
        Vector2UInt m_size = Vector2UInt::kZero;
        Format m_format = Format::kUndefined;
    };
} // namespace FE::Graphics::Core
