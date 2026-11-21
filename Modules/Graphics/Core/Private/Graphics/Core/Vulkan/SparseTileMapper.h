#pragma once
#include <Core/Threading/Event.h>
#include <Core/Threading/Mutex.h>
#include <Core/Threading/Thread.h>
#include <Graphics/Core/SparseTileMapper.h>
#include <Graphics/Core/Vulkan/Base/Config.h>
#include <Graphics/Core/Vulkan/DeviceQueue.h>
#include <festd/unordered_map.h>
#include <festd/vector.h>

namespace FE::Graphics::Vulkan
{
    struct Device;
    struct TextureInstance;

    //! Tiles of one mip resolution share heaps. The mip tails of all textures form one more group, keyed by a zero size.
    struct SparseHeapGroupKey final
    {
        Vector2UInt m_mipSize;
        uint32_t m_memoryType = 0;

        friend bool operator==(const SparseHeapGroupKey&, const SparseHeapGroupKey&) = default;
    };


    struct SparseHeapGroupHash final
    {
        size_t operator()(const SparseHeapGroupKey& key) const
        {
            return HashCombine(HashCombine(key.m_mipSize.x, key.m_mipSize.y), key.m_memoryType);
        }
    };


    struct SparseHeap final
    {
        VmaAllocation m_allocation = nullptr;
        VkDeviceMemory m_memory = VK_NULL_HANDLE;
        VkDeviceSize m_memoryOffset = 0;
        SparseHeapGroupKey m_group;
        uint32_t m_pageCount = 0;
        uint32_t m_usedPageCount = 0;
        festd::inline_vector<uint64_t, 1> m_usedPages;
    };


    struct SparseHeapGroup final
    {
        festd::inline_vector<SparseHeap*, 4> m_heaps;
        uint32_t m_nextHeapPageCount = 0;
    };


    struct SparsePage final
    {
        SparseHeap* m_heap = nullptr;
        uint32_t m_page = 0;
    };


    //! The opaque mip tail region of the color or metadata aspect.
    struct SparseMipTail final
    {
        VkDeviceSize m_offset = 0;
        uint32_t m_byteSize = 0;
        bool m_isMetadata = false;
    };


    //! Sparse state of a reserved image. Images are created and destroyed by streaming, so only what binding needs is kept.
    struct SparseImage final
    {
        Rc<Core::SparseTileMapper> m_mapper;

        //! Pages of the tiles of each mip before the mip tail in mip order, then the pages of the mip tails. It is
        //! allocated when the image is mapped first.
        festd::vector<SparsePage> m_pages;

        festd::array<SparseMipTail, 2> m_tails;
        uint16_t m_tileWidth = 0;
        uint16_t m_tileHeight = 0;
        uint16_t m_tailPageCount = 0;
        uint8_t m_tailCount = 0;
        uint8_t m_tailFirstMip = 0;
        uint32_t m_memoryType = 0;
    };


    struct SparseTileMapper final : public Core::SparseTileMapper
    {
        //! Standard sparse block shapes of 2D images are 64 KiB; other block sizes are not supported.
        static constexpr uint32_t kTileByteSize = 64 * 1024;

        explicit SparseTileMapper(Device* device);
        ~SparseTileMapper() override;

        Core::TextureTileShape GetTileShape(Core::Format format) const override;
        uint32_t GetTileByteSize() const override;
        bool InitializeReservedTexture(Core::Texture* texture, Core::ResourcePool* pool) override;
        uint32_t GetMipTailFirstMip(const Core::Texture* texture) const override;
        uint32_t GetMipTailByteSize(const Core::Texture* texture) const override;
        uint32_t GetMipTileCount(const Core::Texture* texture, uint32_t mip) const override;
        void Execute(Core::Texture* texture, festd::span<const Core::TextureTileRange> ranges, bool map,
                     Core::TextureMappingResult& result, WaitGroup* completion) override;
        void Drain() override;
        uint64_t GetAllocatedBytes() const override;
        uint64_t GetMappedBytes() const override;

        //! Reads the sparse memory requirements of a new image. Called while the resource pool commits the texture.
        bool AttachImage(TextureInstance* instance);
        void DestroyImage(SparseImage* image);

    private:
        struct Request final
        {
            Rc<Core::Texture> m_texture;
            festd::vector<Core::TextureTileRange> m_ranges;
            Rc<WaitGroup> m_completion;
            Core::TextureMappingResult* m_result = nullptr;
            bool m_map = false;
        };

        struct TileUpdate final
        {
            //! Index into SparseImage::m_pages.
            uint32_t m_index = 0;
            SparsePage m_page;
        };

        //! Binds of one request recorded into the shared bind arrays of a batch.
        struct PreparedRequest final
        {
            Request* m_request = nullptr;
            SparseImage* m_image = nullptr;
            VkImage m_nativeImage = VK_NULL_HANDLE;
            uint32_t m_firstImageBind = 0;
            uint32_t m_imageBindCount = 0;
            uint32_t m_firstOpaqueBind = 0;
            uint32_t m_opaqueBindCount = 0;
            uint32_t m_firstUpdate = 0;
            uint32_t m_updateCount = 0;
            bool m_mapsTail = false;
        };

        struct Batch final
        {
            festd::vector<PreparedRequest> m_requests;
            festd::vector<VkSparseImageMemoryBind> m_imageBinds;
            festd::vector<VkSparseMemoryBind> m_opaqueBinds;
            festd::vector<TileUpdate> m_updates;
        };

        void DoRelease() override;
        void ThreadProc();
        void ProcessRequests(festd::span<Request> requests);
        Core::TextureMappingResult PrepareRequest(Request& request, Batch& batch);
        void RollbackRequest(const PreparedRequest& prepared, const Batch& batch);
        void CommitRequest(const PreparedRequest& prepared, const Batch& batch);
        VkResult BindBatch(const Batch& batch);

        SparsePage AllocatePage(const SparseHeapGroupKey& key, uint32_t preferredPageCount);
        void FreePage(SparsePage page);
        SparseHeap* CreateHeap(const SparseHeapGroupKey& key, uint32_t pageCount);
        void DestroyHeap(SparseHeap* heap);

        Device* m_device;
        Rc<DeviceQueue> m_queue;
        VkFence m_fence = VK_NULL_HANDLE;
        Threading::ThreadHandle m_thread;
        Threading::Event m_work = Threading::Event::CreateAutoReset();
        Threading::Event m_idle = Threading::Event::CreateManualReset(true);
        Threading::Mutex m_requestMutex;
        festd::vector<Request> m_requests;
        bool m_exit = false;

        Threading::Mutex m_allocatorMutex;
        festd::unordered_dense_map<SparseHeapGroupKey, SparseHeapGroup, SparseHeapGroupHash> m_heapGroups;
        std::atomic<uint64_t> m_allocatedBytes = 0;
        std::atomic<uint64_t> m_mappedBytes = 0;
    };
} // namespace FE::Graphics::Vulkan
