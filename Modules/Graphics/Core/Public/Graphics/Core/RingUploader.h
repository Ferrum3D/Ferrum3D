#pragma once
#include <Core/Memory/RefCount.h>
#include <Core/Memory/RingBufferAllocator.h>
#include <Graphics/Core/Buffer.h>
#include <Graphics/Core/Fence.h>
#include <Graphics/Core/FrameGraph/FrameGraphPass.h>
#include <festd/fixed_function.h>
#include <festd/ring_buffer.h>

namespace FE::Graphics::Core
{
    struct RingUploader final
    {
        ~RingUploader();

        void Setup(Env::Name name, ResourcePool* resourcePool, uint32_t capacity);
        void Shutdown();

        [[nodiscard]] bool UploadBytes(FrameGraph& graph, BufferView destination, const void* source, uint32_t byteSize,
                                       UploadReaders readers = UploadReaders::kDeclared);

        //! Fill a single reserved upload range, optionally using workers. The writer must join before returning.
        //! Reservation, flush and graph registration remain on the calling fiber.
        [[nodiscard]] bool UploadGenerated(FrameGraph& graph, BufferView destination, uint32_t byteSize,
                                           const festd::fixed_function<48, void(void*)>& writer,
                                           UploadReaders readers = UploadReaders::kDeclared);

        template<class T>
            requires(std::is_trivially_copyable_v<T>)
        [[nodiscard]] bool UploadArray(FrameGraph& graph, const BufferView destination, const festd::span<const T> source,
                                       const UploadReaders readers = UploadReaders::kDeclared)
        {
            return UploadBytes(graph, destination, source.data(), source.size_bytes(), readers);
        }

        template<class T>
            requires(std::is_trivially_copyable_v<T>)
        [[nodiscard]] bool UploadArray(FrameGraph& graph, const BufferView destination, const festd::span<T> source,
                                       const UploadReaders readers = UploadReaders::kDeclared)
        {
            return UploadBytes(graph, destination, source.data(), source.size_bytes(), readers);
        }

        template<class T>
            requires(std::is_trivially_copyable_v<T>)
        [[nodiscard]] bool Upload(FrameGraph& graph, const BufferView destination, const T& source,
                                  const UploadReaders readers = UploadReaders::kDeclared)
        {
            return UploadBytes(graph, destination, &source, sizeof(T), readers);
        }

        void CloseFrame(const FenceSyncPoint& fence);

    private:
        static constexpr uint32_t kAlignment = 256;

        struct FrameData final
        {
            FenceSyncPoint m_fence;
            uint32_t m_bytesAllocated = 0;
        };

        void CheckPendingFrames();

        uint32_t m_currentFrameBytes = 0;

        Rc<Buffer> m_buffer;
        std::byte* m_mappedMemory = nullptr;

        Memory::RingBufferAllocator m_ringBuffer;
        festd::ring_buffer<FrameData> m_pendingUploads;
    };
} // namespace FE::Graphics::Core
