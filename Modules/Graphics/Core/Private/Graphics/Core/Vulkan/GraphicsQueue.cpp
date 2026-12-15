#include <Core/Memory/FiberTempAllocator.h>
#include <Graphics/Core/Common/Buffer.h>
#include <Graphics/Core/Common/Texture.h>
#include <Graphics/Core/Vulkan/Barrier.h>
#include <Graphics/Core/Vulkan/Device.h>
#include <Graphics/Core/Vulkan/GraphicsQueue.h>
#include <Graphics/Core/Vulkan/ResourceInstance.h>
#include <Graphics/Core/Vulkan/Viewport.h>
#include <mutex>

namespace FE::Graphics::Vulkan
{
    GraphicsQueue::GraphicsQueue(Core::Device* device)
    {
        FE_PROFILER_ZONE();

        m_device = device;

        m_fence = Fence::Create(m_device, "GraphicsQueueFence", 0);
        ImplCast(device)->RegisterQueueTimeline(m_fence.Get(), &m_trackedFenceValue);

        const VkCommandPool commandPool = ImplCast(device)->GetCommandPool(Core::DeviceQueueType::kGraphics);
        const uint32_t queueFamilyIndex = ImplCast(device)->GetQueueFamilyIndex(Core::DeviceQueueType::kGraphics);
        m_queue = ImplCast(device)->GetQueue(queueFamilyIndex);

        m_gpuProfiler.Init(device, m_queue.Get(), "Vulkan Graphics");
        m_gpuTimings.Init(device, Core::DeviceQueueType::kGraphics);

        for (uint32_t i = 0; i < kMaxInFlightFrames; ++i)
        {
            CommandBufferDesc desc;
            desc.m_name = Fmt::FormatName("GraphicsCommandBuffer_{}", i);
            desc.m_level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            desc.m_queue = m_queue.Get();
            desc.m_commandPool = commandPool;
            desc.m_pageAllocator = &m_sharedPagePool;

            const Rc<CommandBuffer> commandBuffer = CommandBuffer::Create(m_device, desc);
            m_graphicsCommandBuffers.push_back(commandBuffer);
        }
    }


    GraphicsQueue::~GraphicsQueue()
    {
        // Command buffers, the fence and published resources are destroyed with the queue.
        Drain();
        ImplCast(m_device)->UnregisterQueueTimeline(m_fence.Get());

        m_gpuProfiler.Shutdown();
        m_gpuTimings.Shutdown();
    }


    CommandBuffer* GraphicsQueue::GetCurrentCommandBuffer()
    {
        CommandBuffer* commandBuffer = m_graphicsCommandBuffers[m_frameIndex % kMaxInFlightFrames].Get();
        if (!m_isRecording)
            BeginRecording();

        return commandBuffer;
    }


    void GraphicsQueue::BeginFrame()
    {
        FE_PROFILER_ZONE();

        FE_Assert(!m_isActive && !m_isRecording);
        m_isActive = true;
        std::lock_guard guard(m_publicationLock);
        m_trackedFenceValue = m_frameIndex.load();
        m_frameShaderReadBuffers.swap(m_pendingShaderReadBuffers);
        m_frameShaderReadTextures.swap(m_pendingShaderReadTextures);
    }


    void GraphicsQueue::BeginRecording()
    {
        FE_PROFILER_ZONE();
        FE_Assert(m_isActive && !m_isRecording);

        if (m_frameIndex > kMaxInFlightFrames)
            m_fence->Wait(m_frameIndex - kMaxInFlightFrames);

        CommandBuffer* commandBuffer = m_graphicsCommandBuffers[m_frameIndex % kMaxInFlightFrames].Get();
        commandBuffer->Begin();
        m_gpuProfiler.Collect(commandBuffer->GetNative());
        m_gpuTimings.BeginFrame(commandBuffer->GetNative(), m_frameIndex);
        m_isRecording = true;

        AcquirePublishedResources(commandBuffer);
    }


    void GraphicsQueue::AcquirePublishedResources(CommandBuffer* commandBuffer)
    {
        FE_PROFILER_ZONE();

        Memory::FiberTempAllocator temp;
        festd::pmr::vector<VkBufferMemoryBarrier2> bufferBarriers{ &temp };
        festd::pmr::vector<VkImageMemoryBarrier2> imageBarriers{ &temp };
        bufferBarriers.reserve(m_frameShaderReadBuffers.size());

        for (const Rc<Core::Buffer>& resource : m_frameShaderReadBuffers)
        {
            auto* buffer = Common::ImplCast(resource.Get());
            const auto release = buffer->RetrieveQueueReleaseBarrier(Core::DeviceQueueType::kGraphics);
            FE_Assert(release.has_value(), "Published buffer has no transfer release");
            commandBuffer->EnqueueFenceToWait(release->m_completionFence);

            Core::BufferBarrierDesc barrier = release->m_barrier;
            barrier.m_syncBefore = Core::BarrierSyncFlags::kNone;
            barrier.m_accessBefore = Core::BarrierAccessFlags::kNone;
            barrier.m_syncAfter = Core::BarrierSyncFlags::kAllShading;
            barrier.m_accessAfter = Core::BarrierAccessFlags::kShaderRead;
            bufferBarriers.push_back(TranslateBarrier(barrier, ImplCast(m_device)));

            Common::SubresourceState state = buffer->GetState();
            state.m_sync = Core::BarrierSyncFlags::kAllShading;
            state.m_access = Core::BarrierAccessFlags::kShaderRead;
            state.m_queueType = Core::DeviceQueueType::kGraphics;
            buffer->SetState(state);
        }

        for (const PublishedTexture& resource : m_frameShaderReadTextures)
        {
            auto* texture = Common::ImplCast(resource.m_texture.Get());
            const bool needsOwnershipTransfer = !GetInstance(texture)->m_concurrentSharing;
            const Core::TextureDesc desc = texture->GetDesc();
            for (const auto [mipIndex, arrayIndex] : Core::TextureSubresourceIterator{ resource.m_subresource })
            {
                const auto subresource = Core::TextureSubresource::Create(desc, mipIndex, arrayIndex);
                const auto release = texture->RetrieveQueueReleaseBarrier(Core::DeviceQueueType::kGraphics, subresource);
                FE_Assert(release.has_value(), "Published texture subresource has no transfer release");
                commandBuffer->EnqueueFenceToWait(release->m_completionFence);

                Core::TextureBarrierDesc barrier = release->m_barrier;
                barrier.m_syncBefore = Core::BarrierSyncFlags::kNone;
                barrier.m_accessBefore = Core::BarrierAccessFlags::kNone;
                barrier.m_syncAfter = Core::BarrierSyncFlags::kAllShading;
                barrier.m_accessAfter = Core::BarrierAccessFlags::kShaderRead;

                // An acquire must have the same range and layouts as its release, so acquires of several subresources
                // cannot be merged. Concurrently shared images need none: their layout never changes and waiting for
                // the copy queue already makes the uploads visible to this command buffer.
                if (needsOwnershipTransfer)
                    imageBarriers.push_back(TranslateBarrier(barrier, ImplCast(m_device)));
                else
                    FE_AssertDebug(barrier.m_layoutBefore == barrier.m_layoutAfter);

                Common::SubresourceState state = texture->GetState(subresource);
                state.m_sync = barrier.m_syncAfter;
                state.m_access = barrier.m_accessAfter;
                state.m_layout = barrier.m_layoutAfter;
                state.m_queueType = Core::DeviceQueueType::kGraphics;
                texture->SetState(subresource, state);
            }
        }

        m_frameShaderReadBuffers.clear();
        m_frameShaderReadTextures.clear();

        if (bufferBarriers.empty() && imageBarriers.empty())
            return;

        VkDependencyInfo dependencyInfo = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dependencyInfo.bufferMemoryBarrierCount = bufferBarriers.size();
        dependencyInfo.pBufferMemoryBarriers = bufferBarriers.data();
        dependencyInfo.imageMemoryBarrierCount = imageBarriers.size();
        dependencyInfo.pImageMemoryBarriers = imageBarriers.data();
        vkCmdPipelineBarrier2(commandBuffer->GetNative(), &dependencyInfo);
    }


    Core::FenceSyncPoint GraphicsQueue::GetCurrentFence() const
    {
        FE_Assert(m_isActive);
        return { .m_fence = m_fence, .m_value = m_frameIndex };
    }


    void GraphicsQueue::PublishShaderRead(Core::Buffer* buffer)
    {
        FE_Assert(buffer);
        std::lock_guard guard(m_publicationLock);
        m_pendingShaderReadBuffers.push_back(buffer);
    }


    Core::FenceSyncPoint GraphicsQueue::GetLatestFrameFence() const
    {
        return { m_fence, m_trackedFenceValue.load() };
    }


    Core::FenceSyncPoint GraphicsQueue::PublishShaderRead(const Core::TextureView texture)
    {
        FE_Assert(texture.m_resource);
        std::lock_guard guard(m_publicationLock);
        m_pendingShaderReadTextures.push_back({ texture.m_resource, texture.m_subresource });
        return { m_fence, m_trackedFenceValue.load() + 1 };
    }


    Core::FenceSyncPoint GraphicsQueue::CloseFrame()
    {
        FE_Assert(m_isActive);
        const Core::FenceSyncPoint syncPoint{ .m_fence = m_fence, .m_value = m_frameIndex };
        ++m_frameIndex;
        m_isActive = false;
        m_isRecording = false;
        return syncPoint;
    }


    void GraphicsQueue::SubmitFrame(const festd::span<Core::Viewport* const> presentedViewports)
    {
        FE_PROFILER_ZONE();

        CommandBuffer* commandBuffer = GetCurrentCommandBuffer();
        for (Core::Viewport* viewport : presentedViewports)
            ImplCast(viewport)->RecordPresent(commandBuffer);

        const Core::FenceSyncPoint completion = CloseFrame();
        commandBuffer->EnqueueFenceToSignal(completion);
        commandBuffer->Submit();

        for (Core::Viewport* viewport : presentedViewports)
            ImplCast(viewport)->QueuePresent(completion);
    }


    void GraphicsQueue::Drain()
    {
        FE_PROFILER_ZONE();
        m_queue->WaitIdle();
    }
} // namespace FE::Graphics::Vulkan
