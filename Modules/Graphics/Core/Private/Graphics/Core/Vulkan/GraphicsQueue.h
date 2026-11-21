#pragma once
#include <Core/Memory/PoolAllocator.h>
#include <Core/Threading/SpinLock.h>
#include <Graphics/Core/GraphicsQueue.h>
#include <Graphics/Core/Texture.h>
#include <Graphics/Core/Vulkan/CommandBuffer.h>
#include <Graphics/Core/Vulkan/Fence.h>
#include <Graphics/Core/Vulkan/GpuProfiler.h>
#include <Graphics/Core/Vulkan/GpuTimings.h>
#include <festd/vector.h>

namespace FE::Graphics::Vulkan
{
    struct GraphicsQueue final : public Core::GraphicsQueue
    {
        FE_RTTI("3830A626-8EEE-4FFE-8F17-0195DDE01262");

        explicit GraphicsQueue(Core::Device* device);
        ~GraphicsQueue() override;

        [[nodiscard]] GpuProfiler& GetGpuProfiler()
        {
            return m_gpuProfiler;
        }

        [[nodiscard]] GpuTimings& GetGpuTimings()
        {
            return m_gpuTimings;
        }


        CommandBuffer* GetCurrentCommandBuffer();

        [[nodiscard]] uint64_t GetFrameIndex() const
        {
            return m_frameIndex;
        }

        [[nodiscard]] DeviceQueue* GetDeviceQueue() const
        {
            return m_queue.Get();
        }

        [[nodiscard]] uint64_t GetTrackedFenceValue() const
        {
            return m_trackedFenceValue.load();
        }

        [[nodiscard]] uint64_t GetCompletedFenceValue() const
        {
            return m_fence->GetCompletedValue();
        }

        Core::FenceSyncPoint GetCurrentFence() const override;

        void PublishShaderRead(Core::Buffer* buffer) override;
        Core::FenceSyncPoint PublishShaderRead(Core::TextureView texture) override;
        Core::FenceSyncPoint GetLatestFrameFence() const override;

        void BeginFrame() override;
        void SubmitFrame(festd::span<Core::Viewport* const> presentedViewports) override;
        Core::FenceSyncPoint CloseFrame() override;
        void Drain() override;

    private:
        struct PublishedTexture final
        {
            Rc<Core::Texture> m_texture;
            Core::TextureSubresource m_subresource;
        };

        void BeginRecording();
        void AcquirePublishedResources(CommandBuffer* commandBuffer);

        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        std::atomic<uint64_t> m_frameIndex = 1;
        std::atomic<uint64_t> m_trackedFenceValue = 0;
        Rc<Fence> m_fence;

        bool m_isActive = false;
        bool m_isRecording = false;

        Rc<DeviceQueue> m_queue;
        GpuProfiler m_gpuProfiler;
        GpuTimings m_gpuTimings;

        Memory::SpinLockedPoolAllocator m_sharedPagePool{ "Graphics/GraphicsCommandBufferPagePool", 8096 };
        festd::inline_vector<Rc<CommandBuffer>> m_graphicsCommandBuffers;
        Threading::SpinLock m_publicationLock;
        festd::vector<Rc<Core::Buffer>> m_frameShaderReadBuffers;
        festd::vector<PublishedTexture> m_frameShaderReadTextures;
        festd::vector<Rc<Core::Buffer>> m_pendingShaderReadBuffers;
        festd::vector<PublishedTexture> m_pendingShaderReadTextures;
    };

    FE_ENABLE_IMPL_CAST(GraphicsQueue);
} // namespace FE::Graphics::Vulkan
