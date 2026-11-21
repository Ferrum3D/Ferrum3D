#pragma once
#include <Core/Jobs/JobNode.h>
#include <Core/Memory/LinearAllocator.h>
#include <Core/Threading/Event.h>
#include <Core/Threading/SharedSpinLock.h>
#include <Core/Threading/Thread.h>
#include <Graphics/Core/AsyncCopyQueue.h>
#include <Graphics/Core/Fence.h>
#include <Graphics/Core/ResourcePool.h>
#include <Graphics/Core/Vulkan/Base/BaseTypes.h>
#include <Graphics/Core/Vulkan/CommandBuffer.h>
#include <Graphics/Core/Vulkan/Fence.h>
#include <Graphics/Core/Vulkan/GpuProfiler.h>
#include <festd/ring_buffer.h>

namespace FE::Graphics::Common
{
    struct ResourceBarrierBatcher;
    struct Texture;
} // namespace FE::Graphics::Common

namespace FE::Graphics::Vulkan
{
    struct AsyncCopyQueue final : public Core::AsyncCopyQueue
    {
        FE_RTTI("73A6B2DA-9BD1-421E-B27F-AA09DA277F42");

        explicit AsyncCopyQueue(Core::Device* device);
        ~AsyncCopyQueue() override;

        Core::FenceSyncPoint GetCurrentFence() const override;

        [[nodiscard]] uint64_t GetCompletedFenceValue() const
        {
            return m_fence->GetCompletedValue();
        }

        void ExecuteCommandList(Core::AsyncCopyCommandList* commandList) override;
        void Drain() override;

    private:
        static constexpr uint32_t kStagingAllocationAlignment = 256;
        static constexpr uint32_t kUploadBufferSize = 16 * 1024 * 1024;

        //! Larger mips are uploaded in bands of block rows, so they can use the ring while earlier uploads still occupy it.
        static constexpr uint32_t kMaxTextureUploadBandSize = kUploadBufferSize / 4;

        struct UploadedTexture final
        {
            Common::Texture* m_texture = nullptr;
            Core::TextureSubresource m_subresource;
        };

        struct ProcessingItem final
        {
            Core::AsyncCopyCommandList m_queueItem;
            Rc<CommandBuffer> m_commandBuffer;
            uint64_t m_fenceValue = 0;

            festd::inline_vector<Core::InternalAsyncCopyCommands::AsyncInvokeFunctorCommand, 4> m_completionCallbacks;
            festd::inline_vector<VmaVirtualAllocation> m_stagingAllocations;
        };

        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        void ThreadProc();
        bool FinalizeFinishedProcessors(bool wait = false);
        void ProcessCommandList(ProcessingItem* item);
        VkDeviceSize AllocateStagingMemory(ProcessingItem* item, size_t byteSize, size_t byteAlignment);

        //! Records the barriers of every texture that the command list writes, before its first command.
        void PrepareTextures(VkCommandBuffer commandBuffer, const ProcessingItem* item,
                             festd::pmr::vector<UploadedTexture>& uploadedTextures);
        void PrepareTexture(const Core::Texture* destination, Core::TextureSubresource subresource,
                            Common::ResourceBarrierBatcher& batcher, festd::pmr::vector<UploadedTexture>& uploadedTextures) const;
        void ReleaseUploadedTextures(VkCommandBuffer commandBuffer, const ProcessingItem* item,
                                     festd::span<const UploadedTexture> uploadedTextures);
        void CopyTexture(VkCommandBuffer commandBuffer, const Core::InternalAsyncCopyCommands::AsyncCopyTextureCommand& command);
        Rc<CommandBuffer> AcquireCommandBuffer();

        Threading::ThreadHandle m_thread;
        Threading::Event m_threadEvent;
        Threading::Event m_suspendEvent;
        std::atomic<bool> m_exitRequested = false;
        Threading::SharedSpinLock m_suspendLock;

        Rc<DeviceQueue> m_queue;
        GpuProfiler m_gpuProfiler;
        Rc<Core::Buffer> m_uploadBuffer;
        VmaVirtualBlock m_uploadRingBuffer = VK_NULL_HANDLE;
        std::atomic<uint64_t> m_fenceValue = 0;
        Rc<Fence> m_fence;

        uint32_t m_commandBufferCounter = 0;
        festd::inline_vector<Rc<CommandBuffer>> m_freeCommandBuffers;
        festd::inline_ring_buffer<ProcessingItem*, 32> m_processingItems;
        Memory::Pool<ProcessingItem> m_processingItemPool{ "Graphics/AsyncCopyProcessingItemPool" };

        ConcurrentOnceConsumedQueue m_requestQueue;
        festd::inline_vector<Core::AsyncCopyCommandList*> m_requestCache;
        Memory::LinearAllocator m_threadTempAllocator;
    };

    FE_ENABLE_IMPL_CAST(AsyncCopyQueue);
} // namespace FE::Graphics::Vulkan
