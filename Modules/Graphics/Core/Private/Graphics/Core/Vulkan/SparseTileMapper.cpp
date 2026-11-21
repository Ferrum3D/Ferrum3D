#include <Graphics/Core/Common/Texture.h>
#include <Graphics/Core/Vulkan/Device.h>
#include <Graphics/Core/Vulkan/Format.h>
#include <Graphics/Core/Vulkan/ResourceInstance.h>
#include <Graphics/Core/Vulkan/ResourcePool.h>
#include <Graphics/Core/Vulkan/SparseTileMapper.h>
#include <bit>
#include <mutex>

// Tile allocation follows "DX12 Memory Management in Snowdrop on PC" (Gauthier Viau, GDC 2024):
// - Memory only returns to the OS when a whole heap is destroyed, so every heap holds tiles of a single mip resolution.
//   The texture streamer drops the finest mips of the largest textures first, which drains whole heaps of those
//   resolutions instead of freeing scattered tiles everywhere.
// - Mip tails form a group of their own: they live exactly as long as their textures, unlike the streamed mips.
// - A tile is taken from the most occupied heap of its group, so tiles freed later concentrate in the emptier heaps,
//   which then drain and are destroyed as soon as their last tile is unmapped.
// - The talk uses 64 MiB heaps. The first heap of a group only holds a few mips of its resolution and every next heap
//   doubles up to 64 MiB, so resolutions used by a handful of textures do not reserve a full heap.
// - Textures stay committed until their resident mip chain is larger than one tile (see TextureStreamer), because a
//   reserved texture needs at least one tile for its mip tail.

namespace FE::Graphics::Vulkan
{
    namespace
    {
        constexpr uint32_t kMaxHeapPageCount = 64 * 1024 * 1024 / SparseTileMapper::kTileByteSize;
        constexpr uint32_t kMinHeapPageCount = 16;
        constexpr uint32_t kTailHeapPageCount = 64;
        constexpr VkImageUsageFlags kReservedTextureUsage =
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;


        Vector2UInt GetSparseMipSize(const Core::TextureDesc& desc, const uint32_t mip)
        {
            return { Math::Max(desc.m_width >> mip, 1u), Math::Max(desc.m_height >> mip, 1u) };
        }


        Vector2UInt GetTileGrid(const SparseImage& image, const Vector2UInt size)
        {
            return { Math::CeilDivide(size.x, uint32_t{ image.m_tileWidth }),
                     Math::CeilDivide(size.y, uint32_t{ image.m_tileHeight }) };
        }


        //! Index of the first page of a mip in SparseImage::m_pages; the mip tail pages follow the last mip.
        uint32_t GetFirstPage(const SparseImage& image, const Core::TextureDesc& desc, const uint32_t mip)
        {
            uint32_t page = 0;
            for (uint32_t previous = 0; previous < mip; ++previous)
            {
                const Vector2UInt grid = GetTileGrid(image, GetSparseMipSize(desc, previous));
                page += grid.x * grid.y;
            }

            return page;
        }


        bool IsTailBound(const SparseImage& image, const uint32_t firstTailPage)
        {
            return image.m_tailPageCount == 0 || (!image.m_pages.empty() && image.m_pages[firstTailPage].m_heap != nullptr);
        }


        bool IsMetadata(const VkSparseImageMemoryRequirements& requirement)
        {
            return (requirement.formatProperties.aspectMask & VK_IMAGE_ASPECT_METADATA_BIT) != 0;
        }


        bool ValidateRanges(const SparseImage& image, const Core::TextureDesc& desc,
                            const festd::span<const Core::TextureTileRange> ranges)
        {
            uint32_t previousMip = kInvalidIndex;
            uint32_t previousEnd = 0;
            for (const Core::TextureTileRange& range : ranges)
            {
                if (range.m_mip >= desc.m_mipSliceCount || range.m_mip >= image.m_tailFirstMip)
                    return false;

                const Vector2UInt grid = GetTileGrid(image, GetSparseMipSize(desc, range.m_mip));
                const uint32_t count = grid.x * grid.y;
                if (range.m_firstTile > count || range.m_tileCount > count - range.m_firstTile)
                    return false;

                if (previousMip == range.m_mip && range.m_firstTile < previousEnd)
                    return false;

                previousMip = range.m_mip;
                previousEnd = range.m_firstTile + range.m_tileCount;
            }

            return true;
        }
    } // namespace


    SparseTileMapper::SparseTileMapper(Device* device)
        : m_device(device)
    {
        m_queue = device->GetQueue(device->GetSparseQueueFamily());
        const VkFenceCreateInfo fenceInfo{ .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        VerifyVk(vkCreateFence(device->GetNative(), &fenceInfo, nullptr, &m_fence));
        m_thread = Threading::CreateThread(
            "SparseTileMapper",
            [](const uintptr_t data) {
                reinterpret_cast<SparseTileMapper*>(data)->ThreadProc();
            },
            reinterpret_cast<uintptr_t>(this));
    }


    SparseTileMapper::~SparseTileMapper()
    {
        Drain();
        {
            std::lock_guard lock{ m_requestMutex };
            m_exit = true;
        }

        m_work.Send();
        Threading::CloseThread(m_thread);

        for (const auto& [key, group] : m_heapGroups)
            FE_Assert(group.m_heaps.empty(), "Reserved textures must be destroyed before their tile mapper");

        FE_Assert(GetAllocatedBytes() == 0);
        vkDestroyFence(m_device->GetNative(), m_fence, nullptr);
    }


    void SparseTileMapper::DoRelease()
    {
        Memory::DefaultDelete(this);
    }


    Core::TextureTileShape SparseTileMapper::GetTileShape(const Core::Format format) const
    {
        uint32_t count = 0;
        const VkPhysicalDevice adapter = m_device->GetNativeAdapter();
        const VkFormat nativeFormat = Translate(format);
        constexpr VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
        constexpr VkImageTiling tiling = VK_IMAGE_TILING_OPTIMAL;
        vkGetPhysicalDeviceSparseImageFormatProperties(adapter,
                                                       nativeFormat,
                                                       VK_IMAGE_TYPE_2D,
                                                       samples,
                                                       kReservedTextureUsage,
                                                       tiling,
                                                       &count,
                                                       nullptr);

        festd::inline_vector<VkSparseImageFormatProperties, 2> properties(count);
        vkGetPhysicalDeviceSparseImageFormatProperties(adapter,
                                                       nativeFormat,
                                                       VK_IMAGE_TYPE_2D,
                                                       samples,
                                                       kReservedTextureUsage,
                                                       tiling,
                                                       &count,
                                                       properties.data());
        for (const VkSparseImageFormatProperties& property : properties)
        {
            if ((property.aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) == 0)
                continue;

            if ((property.flags & VK_SPARSE_IMAGE_FORMAT_NONSTANDARD_BLOCK_SIZE_BIT) != 0)
                return {};

            return { property.imageGranularity.width, property.imageGranularity.height };
        }

        return {};
    }


    uint32_t SparseTileMapper::GetTileByteSize() const
    {
        return kTileByteSize;
    }


    bool SparseTileMapper::InitializeReservedTexture(Core::Texture* texture, Core::ResourcePool* pool)
    {
        return ImplCast(pool)->CommitSparseTexture(texture, this);
    }


    bool SparseTileMapper::AttachImage(TextureInstance* instance)
    {
        const VkDevice device = m_device->GetNative();
        VkMemoryRequirements memory;
        vkGetImageMemoryRequirements(device, instance->m_image, &memory);
        if (memory.alignment != kTileByteSize)
            return false;

        uint32_t count = 0;
        vkGetImageSparseMemoryRequirements(device, instance->m_image, &count, nullptr);
        festd::inline_vector<VkSparseImageMemoryRequirements, 2> requirements(count);
        vkGetImageSparseMemoryRequirements(device, instance->m_image, &count, requirements.data());

        const VkSparseImageMemoryRequirements* color = nullptr;
        for (const VkSparseImageMemoryRequirements& requirement : requirements)
        {
            if ((requirement.formatProperties.aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) != 0)
                color = &requirement;
        }

        if (color == nullptr || requirements.size() > 2)
            return false;

        auto* image = Memory::DefaultNew<SparseImage>();
        for (const VkSparseImageMemoryRequirements& requirement : requirements)
        {
            if (requirement.imageMipTailSize == 0)
                continue;

            SparseMipTail& tail = image->m_tails[image->m_tailCount++];
            tail.m_offset = requirement.imageMipTailOffset;
            tail.m_byteSize = static_cast<uint32_t>(requirement.imageMipTailSize);
            tail.m_isMetadata = IsMetadata(requirement);
            image->m_tailPageCount += static_cast<uint16_t>(Math::CeilDivide(tail.m_byteSize, kTileByteSize));
        }

        const VkExtent3D granularity = color->formatProperties.imageGranularity;
        const uint32_t mipCount = instance->m_textureDesc.m_mipSliceCount;
        image->m_mapper = this;
        image->m_memoryType = m_device->FindMemoryType(memory.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        image->m_tileWidth = static_cast<uint16_t>(granularity.width);
        image->m_tileHeight = static_cast<uint16_t>(granularity.height);
        image->m_tailFirstMip = static_cast<uint8_t>(Math::Min(color->imageMipTailFirstLod, mipCount));
        instance->m_sparse = image;
        return true;
    }


    uint32_t SparseTileMapper::GetMipTailFirstMip(const Core::Texture* texture) const
    {
        return GetInstance(texture)->m_sparse->m_tailFirstMip;
    }


    uint32_t SparseTileMapper::GetMipTailByteSize(const Core::Texture* texture) const
    {
        return uint32_t{ GetInstance(texture)->m_sparse->m_tailPageCount } * kTileByteSize;
    }


    uint32_t SparseTileMapper::GetMipTileCount(const Core::Texture* texture, const uint32_t mip) const
    {
        const SparseImage& image = *GetInstance(texture)->m_sparse;
        if (mip >= image.m_tailFirstMip)
            return 0;

        const Vector2UInt grid = GetTileGrid(image, GetSparseMipSize(texture->GetDesc(), mip));
        return grid.x * grid.y;
    }


    void SparseTileMapper::Execute(Core::Texture* texture, const festd::span<const Core::TextureTileRange> ranges, const bool map,
                                   Core::TextureMappingResult& result, WaitGroup* completion)
    {
        FE_Assert(texture && completion && !completion->IsSignaled());

        std::lock_guard lock{ m_requestMutex };
        Request& request = m_requests.push_back();
        request.m_texture = texture;
        request.m_ranges.assign(ranges.begin(), ranges.end());
        festd::sort(request.m_ranges, [](const Core::TextureTileRange& lhs, const Core::TextureTileRange& rhs) {
            if (lhs.m_mip != rhs.m_mip)
                return lhs.m_mip < rhs.m_mip;

            return lhs.m_firstTile < rhs.m_firstTile;
        });
        request.m_completion = completion;
        request.m_result = &result;
        request.m_map = map;

        m_idle.Reset();
        m_work.Send();
    }


    void SparseTileMapper::Drain()
    {
        m_idle.Wait();
    }


    uint64_t SparseTileMapper::GetAllocatedBytes() const
    {
        return m_allocatedBytes.load(std::memory_order_relaxed);
    }


    uint64_t SparseTileMapper::GetMappedBytes() const
    {
        return m_mappedBytes.load(std::memory_order_relaxed);
    }


    void SparseTileMapper::ThreadProc()
    {
        festd::vector<Request> requests;
        for (;;)
        {
            m_work.Wait();
            for (;;)
            {
                {
                    std::lock_guard lock{ m_requestMutex };
                    if (m_exit)
                        return;

                    if (m_requests.empty())
                    {
                        m_idle.Send();
                        break;
                    }

                    requests.swap(m_requests);
                }

                ProcessRequests(requests);
                requests.clear();
            }
        }
    }


    void SparseTileMapper::ProcessRequests(const festd::span<Request> requests)
    {
        FE_PROFILER_ZONE();

        // Every bind of a batch is submitted with a single vkQueueBindSparse, so each image appears at most once per batch.
        festd::vector<Request*> pending;
        pending.reserve(requests.size());
        for (Request& request : requests)
            pending.push_back(&request);

        while (!pending.empty())
        {
            Batch batch;
            festd::vector<Request*> deferred;
            {
                std::lock_guard lock{ m_allocatorMutex };
                for (Request* request : pending)
                {
                    const auto* instance = GetInstance(request->m_texture.Get());
                    const auto sameImage = festd::find_if(batch.m_requests, [instance](const PreparedRequest& prepared) {
                        return prepared.m_nativeImage == instance->m_image;
                    });
                    if (sameImage != batch.m_requests.end())
                    {
                        deferred.push_back(request);
                        continue;
                    }

                    *request->m_result = PrepareRequest(*request, batch);
                }
            }

            const VkResult bindResult = BindBatch(batch);
            {
                std::lock_guard lock{ m_allocatorMutex };
                for (const PreparedRequest& prepared : batch.m_requests)
                {
                    if (bindResult == VK_SUCCESS)
                    {
                        CommitRequest(prepared, batch);
                        continue;
                    }

                    RollbackRequest(prepared, batch);
                    const bool isOutOfMemory =
                        bindResult == VK_ERROR_OUT_OF_DEVICE_MEMORY || bindResult == VK_ERROR_OUT_OF_HOST_MEMORY;
                    *prepared.m_request->m_result =
                        isOutOfMemory ? Core::TextureMappingResult::kOutOfMemory : Core::TextureMappingResult::kFailed;
                }
            }

            for (Request* request : pending)
            {
                if (festd::find(deferred.begin(), deferred.end(), request) == deferred.end())
                    request->m_completion->Signal();
            }

            pending.swap(deferred);
        }
    }


    Core::TextureMappingResult SparseTileMapper::PrepareRequest(Request& request, Batch& batch)
    {
        FE_PROFILER_ZONE();

        auto* instance = GetInstance(request.m_texture.Get());
        SparseImage& image = *instance->m_sparse;
        const Core::TextureDesc& desc = instance->m_textureDesc;
        if (!ValidateRanges(image, desc, request.m_ranges))
            return Core::TextureMappingResult::kFailed;

        PreparedRequest prepared;
        prepared.m_request = &request;
        prepared.m_image = &image;
        prepared.m_nativeImage = instance->m_image;
        prepared.m_firstImageBind = batch.m_imageBinds.size();
        prepared.m_firstOpaqueBind = batch.m_opaqueBinds.size();
        prepared.m_firstUpdate = batch.m_updates.size();
        const uint32_t firstTailPage = GetFirstPage(image, desc, image.m_tailFirstMip);
        prepared.m_mapsTail = request.m_map && !IsTailBound(image, firstTailPage);
        if (image.m_pages.empty())
            image.m_pages.resize(firstTailPage + image.m_tailPageCount, SparsePage{});

        const auto fail = [&] {
            prepared.m_updateCount = batch.m_updates.size() - prepared.m_firstUpdate;
            RollbackRequest(prepared, batch);
            batch.m_imageBinds.resize(prepared.m_firstImageBind);
            batch.m_opaqueBinds.resize(prepared.m_firstOpaqueBind);
            batch.m_updates.resize(prepared.m_firstUpdate);
            return Core::TextureMappingResult::kOutOfMemory;
        };

        if (prepared.m_mapsTail)
        {
            const SparseHeapGroupKey tailGroup{ Vector2UInt{ 0, 0 }, image.m_memoryType };
            uint32_t tailPage = firstTailPage;
            for (uint32_t tailIndex = 0; tailIndex < image.m_tailCount; ++tailIndex)
            {
                const SparseMipTail& tail = image.m_tails[tailIndex];
                for (uint32_t offset = 0; offset < tail.m_byteSize; offset += kTileByteSize)
                {
                    const SparsePage page = AllocatePage(tailGroup, kTailHeapPageCount);
                    if (page.m_heap == nullptr)
                        return fail();

                    VkSparseMemoryBind& bind = batch.m_opaqueBinds.emplace_back();
                    bind.resourceOffset = tail.m_offset + offset;
                    bind.size = Math::Min(kTileByteSize, tail.m_byteSize - offset);
                    bind.memory = page.m_heap->m_memory;
                    bind.memoryOffset = page.m_heap->m_memoryOffset + VkDeviceSize{ page.m_page } * kTileByteSize;
                    bind.flags = tail.m_isMetadata ? VK_SPARSE_MEMORY_BIND_METADATA_BIT : VkSparseMemoryBindFlags{};
                    batch.m_updates.push_back({ tailPage++, page });
                }
            }
        }

        for (const Core::TextureTileRange& range : request.m_ranges)
        {
            const Vector2UInt mipSize = GetSparseMipSize(desc, range.m_mip);
            const Vector2UInt grid = GetTileGrid(image, mipSize);
            const uint32_t firstPage = GetFirstPage(image, desc, range.m_mip);

            const SparseHeapGroupKey group{ mipSize, image.m_memoryType };
            for (uint32_t tile = range.m_firstTile; tile < range.m_firstTile + range.m_tileCount; ++tile)
            {
                const SparsePage previous = image.m_pages[firstPage + tile];
                if ((previous.m_heap != nullptr) == request.m_map)
                    continue;

                SparsePage page = previous;
                if (request.m_map)
                {
                    page = AllocatePage(group, grid.x * grid.y);
                    if (page.m_heap == nullptr)
                        return fail();
                }

                const uint32_t x = tile % grid.x * image.m_tileWidth;
                const uint32_t y = tile / grid.x * image.m_tileHeight;
                VkSparseImageMemoryBind& bind = batch.m_imageBinds.emplace_back();
                bind.subresource = { VK_IMAGE_ASPECT_COLOR_BIT, range.m_mip, 0 };
                bind.offset = { static_cast<int32_t>(x), static_cast<int32_t>(y), 0 };
                bind.extent = { Math::Min(uint32_t{ image.m_tileWidth }, mipSize.x - x),
                                Math::Min(uint32_t{ image.m_tileHeight }, mipSize.y - y),
                                1 };
                bind.memory = request.m_map ? page.m_heap->m_memory : VK_NULL_HANDLE;
                bind.memoryOffset = request.m_map ? page.m_heap->m_memoryOffset + VkDeviceSize{ page.m_page } * kTileByteSize : 0;
                batch.m_updates.push_back({ firstPage + tile, page });
            }
        }

        prepared.m_imageBindCount = batch.m_imageBinds.size() - prepared.m_firstImageBind;
        prepared.m_opaqueBindCount = batch.m_opaqueBinds.size() - prepared.m_firstOpaqueBind;
        prepared.m_updateCount = batch.m_updates.size() - prepared.m_firstUpdate;
        batch.m_requests.push_back(prepared);
        return Core::TextureMappingResult::kSucceeded;
    }


    void SparseTileMapper::RollbackRequest(const PreparedRequest& prepared, const Batch& batch)
    {
        if (!prepared.m_request->m_map)
            return;

        for (uint32_t index = 0; index < prepared.m_updateCount; ++index)
            FreePage(batch.m_updates[prepared.m_firstUpdate + index].m_page);
    }


    void SparseTileMapper::CommitRequest(const PreparedRequest& prepared, const Batch& batch)
    {
        FE_PROFILER_ZONE();

        SparseImage& image = *prepared.m_image;
        const bool map = prepared.m_request->m_map;
        for (uint32_t index = 0; index < prepared.m_updateCount; ++index)
        {
            const TileUpdate& update = batch.m_updates[prepared.m_firstUpdate + index];
            SparsePage& page = image.m_pages[update.m_index];
            if (!map)
                FreePage(page);

            page = map ? update.m_page : SparsePage{};
        }
    }


    VkResult SparseTileMapper::BindBatch(const Batch& batch)
    {
        FE_PROFILER_ZONE();

        festd::inline_vector<VkSparseImageMemoryBindInfo, 8> imageInfos;
        festd::inline_vector<VkSparseImageOpaqueMemoryBindInfo, 8> opaqueInfos;
        for (const PreparedRequest& prepared : batch.m_requests)
        {
            if (prepared.m_imageBindCount != 0)
            {
                imageInfos.push_back(
                    { prepared.m_nativeImage, prepared.m_imageBindCount, batch.m_imageBinds.data() + prepared.m_firstImageBind });
            }

            if (prepared.m_opaqueBindCount != 0)
            {
                opaqueInfos.push_back({ prepared.m_nativeImage,
                                        prepared.m_opaqueBindCount,
                                        batch.m_opaqueBinds.data() + prepared.m_firstOpaqueBind });
            }
        }

        if (imageInfos.empty() && opaqueInfos.empty())
            return VK_SUCCESS;

        const VkBindSparseInfo info{ .sType = VK_STRUCTURE_TYPE_BIND_SPARSE_INFO,
                                     .imageOpaqueBindCount = opaqueInfos.size(),
                                     .pImageOpaqueBinds = opaqueInfos.data(),
                                     .imageBindCount = imageInfos.size(),
                                     .pImageBinds = imageInfos.data() };

        const VkDevice device = m_device->GetNative();
        VerifyVk(vkResetFences(device, 1, &m_fence));
        const VkResult result = m_queue->BindSparse(info, m_fence);
        if (result != VK_SUCCESS)
            return result;

        VerifyVk(vkWaitForFences(device, 1, &m_fence, VK_TRUE, std::numeric_limits<uint64_t>::max()));
        return VK_SUCCESS;
    }


    SparsePage SparseTileMapper::AllocatePage(const SparseHeapGroupKey& key, const uint32_t preferredPageCount)
    {
        FE_PROFILER_ZONE();

        SparseHeapGroup& group = m_heapGroups[key];
        SparseHeap* heap = nullptr;
        for (SparseHeap* candidate : group.m_heaps)
        {
            if (candidate->m_usedPageCount == candidate->m_pageCount)
                continue;

            if (heap == nullptr || candidate->m_usedPageCount > heap->m_usedPageCount)
                heap = candidate;
        }

        if (heap == nullptr)
        {
            const uint32_t firstPageCount = Math::Clamp(std::bit_ceil(preferredPageCount), kMinHeapPageCount, kMaxHeapPageCount);
            heap = CreateHeap(key, group.m_nextHeapPageCount != 0 ? group.m_nextHeapPageCount : firstPageCount);
            if (heap == nullptr)
                return {};

            group.m_heaps.push_back(heap);
            group.m_nextHeapPageCount = Math::Min(heap->m_pageCount * 2, kMaxHeapPageCount);
        }

        for (uint32_t word = 0; word < heap->m_usedPages.size(); ++word)
        {
            const uint32_t bit = std::countr_one(heap->m_usedPages[word]);
            const uint32_t page = word * 64 + bit;
            if (bit == 64 || page >= heap->m_pageCount)
                continue;

            heap->m_usedPages[word] |= uint64_t{ 1 } << bit;
            ++heap->m_usedPageCount;
            m_mappedBytes.fetch_add(kTileByteSize, std::memory_order_relaxed);
            return { heap, page };
        }

        FE_DebugBreak();
        return {};
    }


    void SparseTileMapper::FreePage(const SparsePage page)
    {
        SparseHeap* heap = page.m_heap;
        const uint64_t bit = uint64_t{ 1 } << (page.m_page % 64);
        FE_Assert(heap && (heap->m_usedPages[page.m_page / 64] & bit) != 0);
        heap->m_usedPages[page.m_page / 64] &= ~bit;
        --heap->m_usedPageCount;
        m_mappedBytes.fetch_sub(kTileByteSize, std::memory_order_relaxed);
        if (heap->m_usedPageCount != 0)
            return;

        // Destroying the heap is the only way to give its memory back.
        auto& heaps = m_heapGroups[heap->m_group].m_heaps;
        const auto it = festd::find(heaps.begin(), heaps.end(), heap);
        FE_Assert(it != heaps.end());
        *it = heaps.back();
        heaps.pop_back();
        DestroyHeap(heap);
    }


    SparseHeap* SparseTileMapper::CreateHeap(const SparseHeapGroupKey& key, uint32_t pageCount)
    {
        FE_PROFILER_ZONE();

        const VmaAllocator allocator = m_device->GetVmaInstance();
        VmaAllocationCreateInfo createInfo{};
        createInfo.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
        createInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        createInfo.memoryTypeBits = 1u << key.m_memoryType;

        // A smaller heap may still fit when the device cannot provide a large one.
        for (; pageCount != 0; pageCount /= 2)
        {
            const VkMemoryRequirements requirements{ .size = VkDeviceSize{ pageCount } * kTileByteSize,
                                                     .alignment = kTileByteSize,
                                                     .memoryTypeBits = createInfo.memoryTypeBits };
            VmaAllocation allocation = nullptr;
            VmaAllocationInfo allocationInfo;
            if (vmaAllocateMemory(allocator, &requirements, &createInfo, &allocation, &allocationInfo) != VK_SUCCESS)
                continue;

            auto* heap = Memory::DefaultNew<SparseHeap>();
            heap->m_allocation = allocation;
            heap->m_memory = allocationInfo.deviceMemory;
            heap->m_memoryOffset = allocationInfo.offset;
            heap->m_group = key;
            heap->m_pageCount = pageCount;
            heap->m_usedPages.resize(Math::CeilDivide(pageCount, 64u), 0);
            m_allocatedBytes.fetch_add(requirements.size, std::memory_order_relaxed);
            return heap;
        }

        return nullptr;
    }


    void SparseTileMapper::DestroyHeap(SparseHeap* heap)
    {
        vmaFreeMemory(m_device->GetVmaInstance(), heap->m_allocation);
        m_allocatedBytes.fetch_sub(VkDeviceSize{ heap->m_pageCount } * kTileByteSize, std::memory_order_relaxed);
        Memory::DefaultDelete(heap);
    }


    void SparseTileMapper::DestroyImage(SparseImage* image)
    {
        std::unique_lock lock{ m_allocatorMutex };
        for (const SparsePage page : image->m_pages)
        {
            if (page.m_heap)
                FreePage(page);
        }

        Memory::DefaultDelete(image);
    }
} // namespace FE::Graphics::Vulkan
