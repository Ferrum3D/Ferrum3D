#include <Graphics/Core/Common/Buffer.h>
#include <Graphics/Core/Common/ResourceBarrierBatcher.h>
#include <Graphics/Core/Common/Texture.h>
#include <Graphics/Core/Vulkan/AsyncCopyQueue.h>
#include <Graphics/Core/Vulkan/Barrier.h>
#include <Graphics/Core/Vulkan/Device.h>
#include <Graphics/Core/Vulkan/Fence.h>
#include <Graphics/Core/Vulkan/Format.h>
#include <Graphics/Core/Vulkan/ResourceInstance.h>
#include <Graphics/Core/Vulkan/ResourcePool.h>
#include <shared_mutex>

namespace FE::Graphics::Vulkan
{
    namespace
    {
        void FlushResourceBarriers(std::pmr::memory_resource* allocator, const Device* device,
                                   const VkCommandBuffer commandBuffer, const Common::ResourceBarrierBatcher& batcher)
        {
            festd::pmr::vector<VkImageMemoryBarrier2> imageBarriers{ allocator };
            festd::pmr::vector<VkBufferMemoryBarrier2> bufferBarriers{ allocator };

            for (const Core::TextureBarrierDesc& barrier : batcher.m_textureBarriers)
                imageBarriers.push_back(TranslateBarrier(barrier, device));

            for (const Core::BufferBarrierDesc& barrier : batcher.m_bufferBarriers)
                bufferBarriers.push_back(TranslateBarrier(barrier, device));

            VkDependencyInfo dependencyInfo = {};
            dependencyInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dependencyInfo.imageMemoryBarrierCount = imageBarriers.size();
            dependencyInfo.pImageMemoryBarriers = imageBarriers.data();
            dependencyInfo.bufferMemoryBarrierCount = bufferBarriers.size();
            dependencyInfo.pBufferMemoryBarriers = bufferBarriers.data();
            vkCmdPipelineBarrier2(commandBuffer, &dependencyInfo);
        }


        //! Shared textures stay in the general layout, so the graphics queue can sample them during copies.
        Core::BarrierLayout GetUploadLayout(const Common::Texture* texture)
        {
            const bool isGeneral = GetInstance(texture)->StaysInGeneralLayout();
            return isGeneral ? Core::BarrierLayout::kShaderReadWrite : Core::BarrierLayout::kCopyDest;
        }


        void FlushBufferBarrier(const Device* device, const VkCommandBuffer commandBuffer, const Core::BufferBarrierDesc& barrier)
        {
            const VkBufferMemoryBarrier2 bufferBarrier = TranslateBarrier(barrier, device);

            VkDependencyInfo dependencyInfo = {};
            dependencyInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dependencyInfo.bufferMemoryBarrierCount = 1;
            dependencyInfo.pBufferMemoryBarriers = &bufferBarrier;
            vkCmdPipelineBarrier2(commandBuffer, &dependencyInfo);
        }


        struct CommandBatcher final
        {
            VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
            GpuProfiler& m_profiler;
            festd::pmr::vector<VkBufferCopy> m_bufferRegions;
            VkBuffer m_srcBuffer = VK_NULL_HANDLE;
            VkBuffer m_dstBuffer = VK_NULL_HANDLE;

            explicit CommandBatcher(std::pmr::memory_resource* allocator, const VkCommandBuffer commandBuffer,
                                    GpuProfiler& profiler)
                : m_commandBuffer(commandBuffer)
                , m_profiler(profiler)
                , m_bufferRegions(allocator)
            {
                m_bufferRegions.reserve(256);
            }

            void Flush()
            {
                if (!m_bufferRegions.empty())
                {
                    m_profiler.BeginZone(m_commandBuffer, "CopyBuffer");
                    vkCmdCopyBuffer(m_commandBuffer, m_srcBuffer, m_dstBuffer, m_bufferRegions.size(), m_bufferRegions.data());
                    m_profiler.EndZone();
                    m_bufferRegions.clear();
                }
            }
        };


        struct ScopedMapper final
        {
            Core::Buffer* m_buffer = nullptr;
            void* m_data = nullptr;

            std::byte* Map()
            {
                if (m_data == nullptr)
                    m_data = m_buffer->Map();

                return static_cast<std::byte*>(m_data);
            }

            ~ScopedMapper()
            {
                if (m_data != nullptr)
                    m_buffer->Unmap();
            }
        };


        struct TextureUploadBand final
        {
            uint32_t m_sourceOffset = 0;
            uint32_t m_byteSize = 0;
            VkOffset3D m_offset = {};
            VkExtent3D m_extent = {};
        };


        //! Splits a tightly packed mip into bands of whole block rows that fit into maxByteSize.
        void SplitMipIntoBands(const Core::FormatInfo& formatInfo, const VkExtent3D mipExtent, const uint32_t maxByteSize,
                               festd::pmr::vector<TextureUploadBand>& bands)
        {
            const uint32_t blockSize = formatInfo.m_isBlockCompressed ? 4 : 1;
            const uint32_t rowBytes = Math::CeilDivide(mipExtent.width, blockSize) * formatInfo.m_texelByteSize;
            const uint32_t rowCount = Math::CeilDivide(mipExtent.height, blockSize);
            const uint32_t sliceBytes = rowBytes * rowCount;
            const uint32_t mipBytes = sliceBytes * mipExtent.depth;

            if (mipBytes <= maxByteSize)
            {
                bands.push_back({ .m_byteSize = mipBytes, .m_extent = mipExtent });
                return;
            }

            FE_Assert(rowBytes <= maxByteSize, "A single block row does not fit into the upload ring");

            const uint32_t bandRows = maxByteSize / rowBytes;
            for (uint32_t slice = 0; slice < mipExtent.depth; ++slice)
            {
                for (uint32_t row = 0; row < rowCount; row += bandRows)
                {
                    const uint32_t bandRowCount = Math::Min(bandRows, rowCount - row);
                    const uint32_t firstTexelRow = row * blockSize;

                    TextureUploadBand& band = bands.emplace_back();
                    band.m_sourceOffset = slice * sliceBytes + row * rowBytes;
                    band.m_byteSize = bandRowCount * rowBytes;
                    band.m_offset = { 0, static_cast<int32_t>(firstTexelRow), static_cast<int32_t>(slice) };
                    band.m_extent = { mipExtent.width, Math::Min(bandRowCount * blockSize, mipExtent.height - firstTexelRow), 1 };
                }
            }
        }
    } // namespace


    void AsyncCopyQueue::ThreadProc()
    {
        for (;;)
        {
            m_threadEvent.Wait();

            if (m_exitRequested)
                break;

            FE_PROFILER_ZONE_NAMED("AsyncCopyThread");

            FinalizeFinishedProcessors();
            if (m_processingItems.empty())
                m_gpuProfiler.CollectIdle();

            if (m_requestCache.empty())
            {
                auto* item = static_cast<Core::AsyncCopyCommandList*>(m_requestQueue.DequeueAll());
                while (item)
                {
                    m_requestCache.push_back(item);
                    item = static_cast<Core::AsyncCopyCommandList*>(item->m_next);
                }
            }

            Core::AsyncCopyCommandList* item = nullptr;
            if (!m_requestCache.empty())
            {
                item = m_requestCache.back();
                m_requestCache.pop_back();
            }

            if (item)
            {
                ProcessingItem* processingItem = m_processingItemPool.New();
                processingItem->m_queueItem = *item;
                processingItem->m_fenceValue = ++m_fenceValue;

                if (item->m_allocator)
                    Memory::Delete(item->m_allocator, item);

                if (m_processingItems.full())
                    m_processingItems.reserve(m_processingItems.capacity() * 2);

                ProcessCommandList(processingItem);
                m_processingItems.push_back(processingItem);
            }
            else if (m_requestCache.empty() && m_processingItems.empty())
            {
                // Block producers to ensure no one adds new requests before we go idle.
                std::unique_lock lock{ m_suspendLock };
                if (m_requestQueue.Empty())
                {
                    m_gpuProfiler.CollectIdle();
                    m_threadEvent.Reset();
                    m_suspendEvent.Send();
                }
            }
        }
    }


    bool AsyncCopyQueue::FinalizeFinishedProcessors(const bool wait)
    {
        FE_PROFILER_ZONE();

        bool loopedOnce = false;
        for (;;)
        {
            bool anyProgress = false;
            while (!m_processingItems.empty())
            {
                ProcessingItem* item = m_processingItems.front();
                if (item->m_fenceValue > m_fence->GetCompletedValue())
                    break;

                FE_Assert(item->m_fenceValue != 0);

                for (const Core::InternalAsyncCopyCommands::AsyncInvokeFunctorCommand& command : item->m_completionCallbacks)
                    command.m_functor(command.m_context);

                const Rc<WaitGroup> completion = item->m_queueItem.m_signalWaitGroup;
                item->m_queueItem.m_buffer.Free();
                m_freeCommandBuffers.push_back(item->m_commandBuffer);
                for (const VmaVirtualAllocation stagingAllocation : item->m_stagingAllocations)
                    vmaVirtualFree(m_uploadRingBuffer, stagingAllocation);

                m_processingItems.pop_front();
                m_processingItemPool.Delete(item);

                // Completion lets the producer destroy the command allocator and upload sources.
                if (completion)
                    completion->Signal();

                anyProgress = true;
            }

            if (!anyProgress && wait)
            {
                if (m_processingItems.empty())
                    return false;

                FE_Assert(!loopedOnce, "Infinite loop detected");
                m_fence->Wait(m_processingItems.front()->m_fenceValue);
                loopedOnce = true;
                continue;
            }

            return true;
        }
    }


    void AsyncCopyQueue::ProcessCommandList(ProcessingItem* item)
    {
        FE_PROFILER_ZONE();

        FE_Assert(item->m_commandBuffer == nullptr);

        Memory::LinearAllocator::Scope tempAllocatorScope{ m_threadTempAllocator };

        item->m_commandBuffer = AcquireCommandBuffer();
        item->m_commandBuffer->Begin();

        const VkCommandBuffer commandBuffer = item->m_commandBuffer->GetNative();
        m_gpuProfiler.Collect(commandBuffer);
        m_gpuProfiler.BeginZone(commandBuffer, "AsyncCopyBatch");

        CommandBatcher batcher{ &m_threadTempAllocator, commandBuffer, m_gpuProfiler };

        ScopedMapper mapper;
        mapper.m_buffer = m_uploadBuffer.Get();

        festd::pmr::vector<Common::Buffer*> uploadedBuffers{ &m_threadTempAllocator };
        festd::pmr::vector<UploadedTexture> uploadedTextures{ &m_threadTempAllocator };

        // Streaming records a command per mip or tile, so the barriers of the whole list are batched up front.
        PrepareTextures(commandBuffer, item, uploadedTextures);

        Memory::SegmentedBufferReader reader{ item->m_queueItem.m_buffer };
        for (;;)
        {
            using namespace Core::InternalAsyncCopyCommands;

            AsyncCopyCommandType commandType;
            if (!reader.ReadNoConsume(commandType))
                break;

            switch (commandType)
            {
            case AsyncCopyCommandType::kInvokeFunctor:
                {
                    FE_PROFILER_ZONE_NAMED("AsyncCopyQueue::InvokeFunctor");

                    AsyncInvokeFunctorCommand cmd;
                    FE_Verify(reader.Read(cmd));

                    item->m_completionCallbacks.push_back(cmd);
                    FE_Verify(reader.SkipBytes(cmd.m_functorSize));
                    break;
                }

            case AsyncCopyCommandType::kCopyBuffer:
                {
                    FE_PROFILER_ZONE_NAMED("AsyncCopyQueue::CopyBuffer");

                    batcher.Flush();

                    AsyncCopyBufferCommand cmd;
                    FE_Verify(reader.Read(cmd));

                    VkBufferCopy copy;
                    copy.srcOffset = cmd.m_sourceOffset;
                    copy.dstOffset = cmd.m_destinationOffset;
                    copy.size = cmd.m_size;
                    batcher.m_bufferRegions.push_back(copy);
                    batcher.m_srcBuffer = NativeCast(cmd.m_source);
                    batcher.m_dstBuffer = NativeCast(cmd.m_destination);
                    break;
                }

            case AsyncCopyCommandType::kCopyBufferContinuation:
                {
                    FE_PROFILER_ZONE_NAMED("AsyncCopyQueue::CopyBufferContinuation");

                    AsyncCopyBufferContinuationCommand cmd;
                    FE_Verify(reader.Read(cmd));

                    VkBufferCopy copy;
                    copy.srcOffset = cmd.m_sourceOffset;
                    copy.dstOffset = cmd.m_destinationOffset;
                    copy.size = cmd.m_size;
                    batcher.m_bufferRegions.push_back(copy);
                    break;
                }

            case AsyncCopyCommandType::kUploadBuffer:
                {
                    FE_PROFILER_ZONE_NAMED("AsyncCopyQueue::UploadBuffer");

                    batcher.Flush();

                    AsyncUploadBufferCommand cmd;
                    FE_Verify(reader.Read(cmd));

                    auto* buffer = const_cast<Common::Buffer*>(Common::ImplCast(cmd.m_buffer));

                    Common::SubresourceState subresourceState = buffer->GetState();

                    Core::BufferBarrierDesc barrierDesc;
                    barrierDesc.m_buffer = buffer;
                    barrierDesc.m_syncBefore = subresourceState.m_sync;
                    barrierDesc.m_syncAfter = Core::BarrierSyncFlags::kCopy;
                    barrierDesc.m_accessBefore = subresourceState.m_access;
                    barrierDesc.m_accessAfter = Core::BarrierAccessFlags::kCopyDest;
                    barrierDesc.m_queueBefore = Core::DeviceQueueType::kTransfer;
                    barrierDesc.m_queueAfter = Core::DeviceQueueType::kTransfer;

                    Common::ResourceBarrierBatcher beforeBarrierBatcher{ &m_threadTempAllocator };
                    beforeBarrierBatcher.AddBarrier(barrierDesc);
                    FlushResourceBarriers(&m_threadTempAllocator, ImplCast(m_device), commandBuffer, beforeBarrierBatcher);

                    uint32_t uploadedBytes = 0;
                    while (uploadedBytes < cmd.m_size)
                    {
                        const uint32_t allocationSize = Math::Min(cmd.m_size - uploadedBytes, kUploadBufferSize);

                        const VkDeviceSize allocationOffset =
                            AllocateStagingMemory(item, allocationSize, kStagingAllocationAlignment);

                        auto* data = mapper.Map();
                        auto* copyDestination = data + allocationOffset;
                        const auto* copySource = static_cast<const std::byte*>(cmd.m_data) + cmd.m_sourceOffset + uploadedBytes;
                        memcpy(copyDestination, copySource, allocationSize);
                        m_uploadBuffer->FlushMappedRange(static_cast<uint32_t>(allocationOffset), allocationSize);

                        VkBufferCopy copy;
                        copy.srcOffset = allocationOffset;
                        copy.dstOffset = cmd.m_destinationOffset + uploadedBytes;
                        copy.size = allocationSize;
                        m_gpuProfiler.BeginZone(commandBuffer, "UploadBuffer");
                        vkCmdCopyBuffer(commandBuffer, NativeCast(m_uploadBuffer.Get()), NativeCast(cmd.m_buffer), 1, &copy);
                        m_gpuProfiler.EndZone();

                        uploadedBytes += allocationSize;
                    }

                    if (festd::find(uploadedBuffers, buffer) == uploadedBuffers.end())
                        uploadedBuffers.push_back(buffer);

                    subresourceState.m_sync = Core::BarrierSyncFlags::kCopy;
                    subresourceState.m_access = Core::BarrierAccessFlags::kCopyDest;
                    subresourceState.m_queueType = Core::DeviceQueueType::kTransfer;
                    buffer->SetState(subresourceState);

                    break;
                }

            case AsyncCopyCommandType::kUploadTexture:
                {
                    FE_PROFILER_ZONE_NAMED("AsyncCopyQueue::UploadTexture");

                    batcher.Flush();

                    AsyncUploadTextureCommand cmd;
                    FE_Verify(reader.Read(cmd));
                    Memory::AssertPointerIsValid(cmd.m_data);

                    auto* texture = const_cast<Common::Texture*>(Common::ImplCast(cmd.m_texture));
                    const Core::TextureDesc imageDesc = texture->GetDesc();
                    const Core::FormatInfo formatInfo{ imageDesc.m_imageFormat };
                    const Core::TextureSubresource subresource = cmd.m_subresource;

                    FE_Assert(subresource.m_firstArraySlice + subresource.m_arraySize <= imageDesc.m_arraySize);
                    FE_Assert(subresource.m_mostDetailedMipSlice + subresource.m_mipSliceCount <= imageDesc.m_mipSliceCount);

                    const VkImageLayout layout = TranslateImageLayout(GetUploadLayout(texture));

                    festd::pmr::vector<TextureUploadBand> bands{ &m_threadTempAllocator };
                    uint32_t uploadedBytes = 0;
                    for (const auto [mipIndex, arrayIndex] : Core::TextureSubresourceIterator{ subresource })
                    {
                        const VkExtent3D mipExtent{ Math::Max(1u, imageDesc.m_width >> mipIndex),
                                                    Math::Max(1u, imageDesc.m_height >> mipIndex),
                                                    Math::Max(1u, imageDesc.m_depth >> mipIndex) };
                        const uint32_t mipByteSize = formatInfo.CalculateMipByteSize(imageDesc.GetSize(), mipIndex);
                        const auto* mipSource = static_cast<const std::byte*>(cmd.m_data) + cmd.m_sourceOffset + uploadedBytes;

                        bands.clear();
                        SplitMipIntoBands(formatInfo, mipExtent, kMaxTextureUploadBandSize, bands);

                        for (const TextureUploadBand& band : bands)
                        {
                            // Allocation may submit the command buffer and restart it, so profiler zones stay around the copy.
                            const VkDeviceSize allocationOffset =
                                AllocateStagingMemory(item, band.m_byteSize, kStagingAllocationAlignment);
                            memcpy(mapper.Map() + allocationOffset, mipSource + band.m_sourceOffset, band.m_byteSize);
                            m_uploadBuffer->FlushMappedRange(static_cast<uint32_t>(allocationOffset), band.m_byteSize);

                            VkBufferImageCopy copy = {};
                            copy.imageSubresource.aspectMask = TranslateImageAspectFlags(imageDesc.m_imageFormat);
                            copy.imageSubresource.mipLevel = mipIndex;
                            copy.imageSubresource.baseArrayLayer = arrayIndex;
                            copy.imageSubresource.layerCount = 1;
                            copy.imageOffset = band.m_offset;
                            copy.imageExtent = band.m_extent;
                            copy.bufferOffset = allocationOffset;

                            m_gpuProfiler.BeginZone(commandBuffer, "UploadTexture");
                            vkCmdCopyBufferToImage(commandBuffer,
                                                   NativeCast(m_uploadBuffer.Get()),
                                                   GetInstance(texture)->m_image,
                                                   layout,
                                                   1,
                                                   &copy);
                            m_gpuProfiler.EndZone();
                        }

                        uploadedBytes += mipByteSize;
                    }

                    break;
                }

            case AsyncCopyCommandType::kUploadTextureRegion:
                {
                    FE_PROFILER_ZONE_NAMED("AsyncCopyQueue::UploadTextureRegion");

                    batcher.Flush();

                    AsyncUploadTextureRegionCommand cmd;
                    FE_Verify(reader.Read(cmd));
                    Memory::AssertPointerIsValid(cmd.m_data);

                    auto* texture = const_cast<Common::Texture*>(Common::ImplCast(cmd.m_texture));
                    const Core::TextureDesc imageDesc = texture->GetDesc();
                    const Core::FormatInfo formatInfo{ imageDesc.m_imageFormat };
                    const uint32_t blockSize = formatInfo.m_isBlockCompressed ? 4 : 1;
                    const uint32_t rowCount = Math::CeilDivide(cmd.m_extent.y, blockSize);
                    const uint32_t rowBytes = Math::CeilDivide(cmd.m_extent.x, blockSize) * formatInfo.m_texelByteSize;
                    const uint32_t allocationSize = rowCount * rowBytes;
                    FE_Assert(allocationSize <= kUploadBufferSize);

                    const VkImageLayout layout = TranslateImageLayout(GetUploadLayout(texture));
                    const VkDeviceSize allocationOffset =
                        AllocateStagingMemory(item, allocationSize, kStagingAllocationAlignment);
                    const auto* source = static_cast<const std::byte*>(cmd.m_data) + cmd.m_sourceOffset;
                    std::byte* destination = mapper.Map() + allocationOffset;
                    for (uint32_t row = 0; row < rowCount; ++row)
                        memcpy(destination + row * rowBytes, source + row * cmd.m_sourceRowPitch, rowBytes);

                    m_uploadBuffer->FlushMappedRange(static_cast<uint32_t>(allocationOffset), allocationSize);

                    VkBufferImageCopy copy = {};
                    copy.imageSubresource.aspectMask = TranslateImageAspectFlags(imageDesc.m_imageFormat);
                    copy.imageSubresource.mipLevel = cmd.m_subresource.m_mostDetailedMipSlice;
                    copy.imageSubresource.baseArrayLayer = cmd.m_subresource.m_firstArraySlice;
                    copy.imageSubresource.layerCount = 1;
                    copy.imageOffset = { static_cast<int32_t>(cmd.m_offset.x), static_cast<int32_t>(cmd.m_offset.y), 0 };
                    copy.imageExtent = { cmd.m_extent.x, cmd.m_extent.y, 1 };
                    copy.bufferOffset = allocationOffset;
                    vkCmdCopyBufferToImage(commandBuffer,
                                           NativeCast(m_uploadBuffer.Get()),
                                           GetInstance(texture)->m_image,
                                           layout,
                                           1,
                                           &copy);
                    break;
                }

            case AsyncCopyCommandType::kCopyTexture:
                {
                    FE_PROFILER_ZONE_NAMED("AsyncCopyQueue::CopyTexture");

                    batcher.Flush();

                    AsyncCopyTextureCommand cmd;
                    FE_Verify(reader.Read(cmd));
                    CopyTexture(commandBuffer, cmd);
                    break;
                }

            case AsyncCopyCommandType::kInvalid:
            default:
                FE_DebugBreak();
                break;
            }
        }

        batcher.Flush();
        for (Common::Buffer* buffer : uploadedBuffers)
        {
            Core::BufferBarrierDesc barrier;
            barrier.m_buffer = buffer;
            barrier.m_syncBefore = Core::BarrierSyncFlags::kCopy;
            barrier.m_accessBefore = Core::BarrierAccessFlags::kCopyDest;
            barrier.m_queueBefore = Core::DeviceQueueType::kTransfer;
            barrier.m_queueAfter = Core::DeviceQueueType::kGraphics;
            FlushBufferBarrier(ImplCast(m_device), commandBuffer, barrier);
            buffer->AddQueueReleaseBarrier(barrier, { m_fence, item->m_fenceValue });
        }

        ReleaseUploadedTextures(commandBuffer, item, uploadedTextures);

        m_gpuProfiler.EndZone();
        item->m_commandBuffer->EnqueueFenceToSignal({ m_fence, item->m_fenceValue });
        item->m_commandBuffer->Submit();
    }


    VkDeviceSize AsyncCopyQueue::AllocateStagingMemory(ProcessingItem* item, const size_t byteSize, const size_t byteAlignment)
    {
        VmaVirtualAllocationCreateInfo stagingAllocationCI = {};
        stagingAllocationCI.size = byteSize;
        stagingAllocationCI.alignment = byteAlignment;

        item->m_stagingAllocations.push_back(VK_NULL_HANDLE);

        VkDeviceSize allocationOffset;
        for (;;)
        {
            const VkResult allocationResult = vmaVirtualAllocate(m_uploadRingBuffer,
                                                                 &stagingAllocationCI,
                                                                 &item->m_stagingAllocations.back(),
                                                                 &allocationOffset);

            if (allocationResult == VK_SUCCESS)
                break;

            FE_PROFILER_ZONE_NAMED("Stall");
            if (!FinalizeFinishedProcessors(true))
            {
                //
                // We could not free any staging memory by waiting for already submitted commands to finish.
                // We can try to submit the current command buffer and wait for it to finish.
                //

                if (item->m_stagingAllocations.size() == 1)
                {
                    // We did not allocate any staging memory for the current submit, there is nothing we can do.
                    FE_DebugBreak();
                    break;
                }

                m_gpuProfiler.EndZone();
                item->m_commandBuffer->EnqueueFenceToSignal({ m_fence, item->m_fenceValue });
                item->m_commandBuffer->Submit();
                m_fence->Wait(item->m_fenceValue);
                m_gpuProfiler.CollectIdle();

                item->m_stagingAllocations.pop_back();
                for (const VmaVirtualAllocation stagingAllocation : item->m_stagingAllocations)
                    vmaVirtualFree(m_uploadRingBuffer, stagingAllocation);

                item->m_stagingAllocations.clear();
                item->m_stagingAllocations.push_back(VK_NULL_HANDLE);
                item->m_fenceValue = ++m_fenceValue;

                // We can use the same command buffer since we have waited for it to finish.
                item->m_commandBuffer->Begin();
                m_gpuProfiler.Collect(item->m_commandBuffer->GetNative());
                m_gpuProfiler.BeginZone(item->m_commandBuffer->GetNative(), "AsyncCopyBatch");
            }
        }

        return allocationOffset;
    }


    void AsyncCopyQueue::PrepareTextures(const VkCommandBuffer commandBuffer, const ProcessingItem* item,
                                         festd::pmr::vector<UploadedTexture>& uploadedTextures)
    {
        FE_PROFILER_ZONE();

        using namespace Core::InternalAsyncCopyCommands;

        Common::ResourceBarrierBatcher batcher{ &m_threadTempAllocator };
        Memory::SegmentedBufferReader reader{ item->m_queueItem.m_buffer };

        AsyncCopyCommandType commandType;
        while (reader.ReadNoConsume(commandType))
        {
            switch (commandType)
            {
            case AsyncCopyCommandType::kInvokeFunctor:
                {
                    AsyncInvokeFunctorCommand cmd;
                    FE_Verify(reader.Read(cmd));
                    FE_Verify(reader.SkipBytes(cmd.m_functorSize));
                    break;
                }

            case AsyncCopyCommandType::kCopyBuffer:
                FE_Verify(reader.SkipBytes(sizeof(AsyncCopyBufferCommand)));
                break;

            case AsyncCopyCommandType::kCopyBufferContinuation:
                FE_Verify(reader.SkipBytes(sizeof(AsyncCopyBufferContinuationCommand)));
                break;

            case AsyncCopyCommandType::kUploadBuffer:
                FE_Verify(reader.SkipBytes(sizeof(AsyncUploadBufferCommand)));
                break;

            case AsyncCopyCommandType::kUploadTexture:
                {
                    AsyncUploadTextureCommand cmd;
                    FE_Verify(reader.Read(cmd));
                    PrepareTexture(cmd.m_texture, cmd.m_subresource, batcher, uploadedTextures);
                    break;
                }

            case AsyncCopyCommandType::kUploadTextureRegion:
                {
                    AsyncUploadTextureRegionCommand cmd;
                    FE_Verify(reader.Read(cmd));
                    PrepareTexture(cmd.m_texture, cmd.m_subresource, batcher, uploadedTextures);
                    break;
                }

            case AsyncCopyCommandType::kCopyTexture:
                {
                    AsyncCopyTextureCommand cmd;
                    FE_Verify(reader.Read(cmd));
                    PrepareTexture(cmd.m_destination, cmd.m_destinationSubresource, batcher, uploadedTextures);
                    break;
                }

            case AsyncCopyCommandType::kInvalid:
            default:
                FE_DebugBreak();
                return;
            }
        }

        if (!batcher.m_textureBarriers.empty())
            FlushResourceBarriers(&m_threadTempAllocator, ImplCast(m_device), commandBuffer, batcher);
    }


    void AsyncCopyQueue::PrepareTexture(const Core::Texture* destination, const Core::TextureSubresource subresource,
                                        Common::ResourceBarrierBatcher& batcher,
                                        festd::pmr::vector<UploadedTexture>& uploadedTextures) const
    {
        auto* texture = const_cast<Common::Texture*>(Common::ImplCast(destination));
        const Core::BarrierLayout uploadLayout = GetUploadLayout(texture);
        const Core::TextureDesc desc = texture->GetDesc();
        for (const auto [mipIndex, arrayIndex] : Core::TextureSubresourceIterator{ subresource })
        {
            const auto single = Core::TextureSubresource::Create(desc, mipIndex, arrayIndex);
            const auto pending = festd::find_if(uploadedTextures, [&](const UploadedTexture& uploaded) {
                return uploaded.m_texture == texture && uploaded.m_subresource == single;
            });
            if (pending != uploadedTextures.end())
                continue;

            // Uploads only write texels that no other queue uses, so work of other queues needs no barrier here.
            Common::SubresourceState state = texture->GetState(single);
            if (state.m_queueType != Core::DeviceQueueType::kTransfer)
            {
                state.m_sync = Core::BarrierSyncFlags::kNone;
                state.m_access = Core::BarrierAccessFlags::kNone;
            }

            // New tiles of a mip that the graphics queue already samples have nothing to wait for.
            if (state.m_layout != uploadLayout || state.m_sync != Core::BarrierSyncFlags::kNone)
            {
                Core::TextureBarrierDesc barrier;
                barrier.m_texture = texture;
                barrier.m_subresource = single;
                barrier.m_syncBefore = state.m_sync;
                barrier.m_accessBefore = state.m_access;
                barrier.m_layoutBefore = state.m_layout;
                barrier.m_syncAfter = Core::BarrierSyncFlags::kCopy;
                barrier.m_accessAfter = Core::BarrierAccessFlags::kCopyDest;
                barrier.m_layoutAfter = uploadLayout;
                barrier.m_queueBefore = Core::DeviceQueueType::kTransfer;
                barrier.m_queueAfter = Core::DeviceQueueType::kTransfer;
                batcher.AddBarrier(barrier);
            }

            state.m_sync = Core::BarrierSyncFlags::kCopy;
            state.m_access = Core::BarrierAccessFlags::kCopyDest;
            state.m_layout = uploadLayout;
            state.m_queueType = Core::DeviceQueueType::kTransfer;
            texture->SetState(single, state);
            uploadedTextures.push_back({ texture, single });
        }
    }


    void AsyncCopyQueue::ReleaseUploadedTextures(const VkCommandBuffer commandBuffer, const ProcessingItem* item,
                                                 const festd::span<const UploadedTexture> uploadedTextures)
    {
        if (uploadedTextures.empty())
            return;

        festd::pmr::vector<Core::TextureBarrierDesc> releases{ &m_threadTempAllocator };
        festd::pmr::vector<VkImageMemoryBarrier2> barriers{ &m_threadTempAllocator };
        for (const UploadedTexture& uploaded : uploadedTextures)
        {
            const Core::BarrierLayout uploadLayout = GetUploadLayout(uploaded.m_texture);
            const bool isGeneral = uploadLayout == Core::BarrierLayout::kShaderReadWrite;
            Core::TextureBarrierDesc& barrier = releases.emplace_back();
            barrier.m_texture = uploaded.m_texture;
            barrier.m_subresource = uploaded.m_subresource;
            barrier.m_syncBefore = Core::BarrierSyncFlags::kCopy;
            barrier.m_accessBefore = Core::BarrierAccessFlags::kCopyDest;
            barrier.m_layoutBefore = uploadLayout;
            barrier.m_syncAfter = Core::BarrierSyncFlags::kNone;
            barrier.m_accessAfter = Core::BarrierAccessFlags::kNone;
            barrier.m_layoutAfter = isGeneral ? uploadLayout : Core::BarrierLayout::kShaderRead;
            barrier.m_queueBefore = Core::DeviceQueueType::kTransfer;
            barrier.m_queueAfter = Core::DeviceQueueType::kGraphics;

            // Concurrently shared images need neither a release nor an acquire: their layout never changes and the
            // signal of the fence makes the uploads available to the queue that waits for it.
            if (!GetInstance(uploaded.m_texture)->m_concurrentSharing)
                barriers.push_back(TranslateBarrier(barrier, ImplCast(m_device)));
        }

        if (!barriers.empty())
        {
            VkDependencyInfo dependencyInfo = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
            dependencyInfo.imageMemoryBarrierCount = barriers.size();
            dependencyInfo.pImageMemoryBarriers = barriers.data();
            vkCmdPipelineBarrier2(commandBuffer, &dependencyInfo);
        }

        for (const Core::TextureBarrierDesc& barrier : releases)
        {
            auto* texture = const_cast<Common::Texture*>(Common::ImplCast(barrier.m_texture));

            // The copy queue timeline is monotonic, so a newer release supersedes one the graphics queue has not acquired.
            [[maybe_unused]] const auto superseded =
                texture->RetrieveQueueReleaseBarrier(barrier.m_queueAfter, barrier.m_subresource);
            texture->AddQueueReleaseBarrier(barrier, { m_fence, item->m_fenceValue });

            Common::SubresourceState state = texture->GetState(barrier.m_subresource);
            state.m_layout = barrier.m_layoutAfter;
            texture->SetState(barrier.m_subresource, state);
        }
    }


    void AsyncCopyQueue::CopyTexture(const VkCommandBuffer commandBuffer,
                                     const Core::InternalAsyncCopyCommands::AsyncCopyTextureCommand& command)
    {
        auto* source = const_cast<Common::Texture*>(Common::ImplCast(command.m_source));
        auto* destination = const_cast<Common::Texture*>(Common::ImplCast(command.m_destination));
        const Core::TextureDesc sourceDesc = source->GetDesc();
        const Core::TextureDesc destinationDesc = destination->GetDesc();
        FE_Assert(Bit::AllSet(GetInstance(source)->m_sharedQueues, Core::DeviceQueueFlags::kTransfer),
                  "Other queues may sample the source during the copy");
        FE_Assert(sourceDesc.m_imageFormat == destinationDesc.m_imageFormat);

        // Only earlier submissions of this queue wrote the source and the graphics queue only reads it, so making those
        // writes visible is enough. The state of the source belongs to the graphics queue and stays unchanged.
        const VkMemoryBarrier2 sourceBarrier{ .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                              .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
                                              .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                              .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
                                              .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT };
        const VkDependencyInfo dependency{ .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                           .memoryBarrierCount = 1,
                                           .pMemoryBarriers = &sourceBarrier };
        vkCmdPipelineBarrier2(commandBuffer, &dependency);

        const Core::TextureSubresource src = command.m_sourceSubresource;
        const Core::TextureSubresource dst = command.m_destinationSubresource;
        const VkImageLayout destinationLayout = TranslateImageLayout(GetUploadLayout(destination));

        const VkImageAspectFlags aspect = TranslateImageAspectFlags(sourceDesc.m_imageFormat);
        festd::pmr::vector<VkImageCopy> regions{ &m_threadTempAllocator };
        for (uint32_t mip = 0; mip < src.m_mipSliceCount; ++mip)
        {
            const uint32_t sourceMip = src.m_mostDetailedMipSlice + mip;
            const uint32_t destinationMip = dst.m_mostDetailedMipSlice + mip;
            VkImageCopy& region = regions.emplace_back();
            region.srcSubresource = { aspect, sourceMip, uint32_t{ src.m_firstArraySlice }, uint32_t{ src.m_arraySize } };
            region.dstSubresource = { aspect, destinationMip, uint32_t{ dst.m_firstArraySlice }, uint32_t{ dst.m_arraySize } };
            region.extent = { Math::Max(sourceDesc.m_width >> sourceMip, 1u),
                              Math::Max(sourceDesc.m_height >> sourceMip, 1u),
                              Math::Max(sourceDesc.m_depth >> sourceMip, 1u) };
            FE_Assert(region.extent.width == Math::Max(destinationDesc.m_width >> destinationMip, 1u));
            FE_Assert(region.extent.height == Math::Max(destinationDesc.m_height >> destinationMip, 1u));
        }

        m_gpuProfiler.BeginZone(commandBuffer, "CopyTexture");
        vkCmdCopyImage(commandBuffer,
                       GetInstance(source)->m_image,
                       VK_IMAGE_LAYOUT_GENERAL,
                       GetInstance(destination)->m_image,
                       destinationLayout,
                       regions.size(),
                       regions.data());
        m_gpuProfiler.EndZone();
    }


    Rc<CommandBuffer> AsyncCopyQueue::AcquireCommandBuffer()
    {
        if (!m_freeCommandBuffers.empty())
        {
            const auto commandBuffer = m_freeCommandBuffers.back();
            m_freeCommandBuffers.pop_back();
            return commandBuffer;
        }

        CommandBufferDesc desc;
        desc.m_level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        desc.m_commandPool = ImplCast(m_device)->GetCommandPool(Core::DeviceQueueType::kTransfer);
        desc.m_name = Fmt::FormatName("AsyncCopyCommandBuffer_{}", m_commandBufferCounter++);
        desc.m_pageAllocator = std::pmr::get_default_resource();
        desc.m_queue = m_queue.Get();

        return CommandBuffer::Create(m_device, desc);
    }


    AsyncCopyQueue::AsyncCopyQueue(Core::Device* device)
    {
        m_device = device;

        m_processingItems.reserve(m_processingItems.get_container().capacity());

        m_threadEvent = Threading::Event::CreateManualReset();
        m_suspendEvent = Threading::Event::CreateManualReset();

        constexpr Core::BufferDesc uploadBufferDesc{ .m_size = kUploadBufferSize, .m_format = Core::Format::kUndefined };
        m_uploadBuffer = Core::Buffer::Create(m_device, "AsyncUploadBuffer", uploadBufferDesc);

        constexpr Core::ResourceCommitParams commitParams{ .m_bindFlags = Core::BarrierAccessFlags::kCopySourceAndDest,
                                                           .m_memory = Core::ResourceMemory::kHostWriteThrough };
        auto* bufferInstance = BufferInstance::Create(uploadBufferDesc, commitParams);
        bufferInstance->Allocate(m_device);

        Common::ImplCast(m_uploadBuffer.Get())->AssignInstance(bufferInstance);

        m_fence = Fence::Create(m_device, "AsyncCopyQueueFence", 0);
        ImplCast(m_device)->RegisterQueueTimeline(m_fence.Get(), &m_fenceValue);

        VmaVirtualBlockCreateInfo virtualBlockCI = {};
        virtualBlockCI.size = kUploadBufferSize;
        virtualBlockCI.flags = VMA_VIRTUAL_BLOCK_CREATE_LINEAR_ALGORITHM_BIT;
        VerifyVk(vmaCreateVirtualBlock(&virtualBlockCI, &m_uploadRingBuffer));

        const Device* vkDevice = ImplCast(m_device);
        const uint32_t transferQueueFamilyIndex = vkDevice->GetQueueFamilyIndex(Core::DeviceQueueType::kTransfer);
        m_queue = vkDevice->GetQueue(transferQueueFamilyIndex);

        m_gpuProfiler.Init(device, m_queue.Get(), "Vulkan Async Copy");

        // The worker must not observe partially initialized events or queue resources.
        m_thread = Threading::CreateThread(
            "AsyncCopyThread",
            [](const uintptr_t data) {
                reinterpret_cast<AsyncCopyQueue*>(data)->ThreadProc();
            },
            reinterpret_cast<uintptr_t>(this));
    }


    AsyncCopyQueue::~AsyncCopyQueue()
    {
        {
            std::unique_lock lock{ m_suspendLock };
            m_exitRequested = true;
            m_suspendEvent.Reset();
            m_threadEvent.Send();
        }

        Threading::CloseThread(m_thread);

        // The worker exits without waiting for submitted batches; finish them before releasing their resources.
        m_fence->Wait(m_fenceValue.load());
        FinalizeFinishedProcessors();
        FE_Assert(m_processingItems.empty());
        ImplCast(m_device)->UnregisterQueueTimeline(m_fence.Get());

        m_gpuProfiler.Shutdown();

        {
            const auto detached = Common::ImplCast(m_uploadBuffer.Get())->DetachInstance();
            auto* instance = Rtti::AssertCast<BufferInstance*>(detached.m_instance);
            instance->Invalidate(m_device);
            BufferInstance::Delete(instance);
        }
    }


    Core::FenceSyncPoint AsyncCopyQueue::GetCurrentFence() const
    {
        return { .m_fence = m_fence, .m_value = m_fenceValue };
    }


    void AsyncCopyQueue::ExecuteCommandList(Core::AsyncCopyCommandList* commandList)
    {
        std::shared_lock lock{ m_suspendLock };

        m_requestQueue.Enqueue(commandList);
        m_threadEvent.Send();
    }


    void AsyncCopyQueue::Drain()
    {
        {
            std::unique_lock lock{ m_suspendLock };
            m_suspendEvent.Reset();
            m_threadEvent.Send();
        }

        m_suspendEvent.Wait();
        FE_Assert(m_requestQueue.Empty());
        FE_Assert(m_requestCache.empty());
        m_queue->WaitIdle();
    }
} // namespace FE::Graphics::Vulkan
