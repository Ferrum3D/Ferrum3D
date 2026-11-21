#include <Core/Memory/BuddyAllocator.h>
#include <Core/Threading/Thread.h>
#include <Graphics/Assets/TextureStreamer.h>
#include <Graphics/Assets/TextureStreamingOperation.h>
#include <Graphics/Core/DescriptorManager.h>
#include <Graphics/Core/Device.h>
#include <Graphics/Core/FrameGraph/FrameGraph.h>
#include <Graphics/Core/GraphicsQueue.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Core/Readback.h>
#include <Graphics/Core/ResourcePool.h>
#include <Graphics/Core/SparseTileMapper.h>
#include <Graphics/Tables/TextureResidencyMapTable.h>
#include <Graphics/Tables/TextureResidencyTable.h>
#include <Shaders/Streaming/TextureFeedback.h>
#include <bit>
#include <festd/vector.h>

namespace FE::Graphics
{
    namespace
    {
        constexpr uint64_t kDefaultCopyBudget = 32 * 1024 * 1024;
        constexpr uint32_t kDefaultTileBudget = 512;
        constexpr uint32_t kFeedbackArenaWords = 1 << 20;

        //! A tile stays requested until a whole epoch passed without feedback seeing it, so for one to two epochs. Feedback
        //! visits every pixel once per kTextureFeedbackPhaseCount frames, so an epoch covers several passes over the screen.
        constexpr uint32_t kFeedbackEpochTicks = 80;

        //! Textures that no feedback consumer registered within this many ticks after loading become fully resident.
        constexpr uint32_t kFeedbackRegistrationTicks = 30;

        //! Without feedback buffers for this many ticks every texture is treated as having no consumer.
        constexpr uint32_t kFeedbackInactiveTicks = 8;

        //! The budget is re-queried when the OS reports a change, and at this interval for the usage of other memory.
        constexpr uint32_t kVideoMemoryRefreshTicks = 30;
        constexpr uint64_t kVideoMemorySafetyMargin = 128ull * 1024 * 1024;
        constexpr uint32_t kOutOfMemoryHoldTicks = 300;

        //! The first budget stage only drops mips of textures whose budgeted resolution is above this one.
        constexpr uint32_t kLargeMipResolution = 2048;
        constexpr uint32_t kLargeMipDropIterations = 2;

        //! Bounds the payload bytes an operation holds and lets other textures interleave with large requests.
        constexpr uint32_t kMaxTilesPerOperation = 256;

        FE_COMPUTE_PIPELINE_SET(ClearTextureFeedbackPipeline, "Shaders/Streaming/ClearTextureFeedback.cs.hlsl");

        static_assert(kTextureResidencyRowCount == Core::DescriptorManager::kPersistentDescriptorCount);


        enum class ResidencyPolicy : uint8_t
        {
            kFeedback,
            kExplicit,
            kFull,
        };


        struct MipTiles final
        {
            Vector2UInt m_size;
            uint32_t m_gridWidth = 0;
            uint32_t m_gridHeight = 0;
            uint32_t m_firstBitWord = 0;
            uint32_t m_firstFeedbackWord = 0;
            uint64_t m_byteSize = 0;

            //! Bytes of this and every less detailed mip.
            uint64_t m_chainByteSize = 0;

            [[nodiscard]] uint32_t GetTileCount() const
            {
                return m_gridWidth * m_gridHeight;
            }

            [[nodiscard]] uint32_t GetBitWordCount() const
            {
                return Math::CeilDivide(GetTileCount(), 64u);
            }

            [[nodiscard]] uint32_t GetFeedbackWordCount() const
            {
                return Math::CeilDivide(GetTileCount(), 32u);
            }
        };


        //! The tile layout of all textures with the same description.
        struct TextureLayout final
        {
            Core::TextureDesc m_desc;

            //! Invalid for textures that cannot be partially resident.
            Core::TextureTileShape m_tileShape;
            festd::vector<MipTiles> m_mips;
            uint32_t m_bitWordCount = 0;
            uint32_t m_feedbackWordCount = 0;
            uint32_t m_tileShift = 0;

            //! The first mip smaller than a tile. Images report the exact first mip of their tail once they exist.
            uint32_t m_tailMip = 0;
        };


        Vector2UInt GetMipSize(const Core::TextureDesc& desc, const uint32_t mip)
        {
            return { Math::Max(desc.m_width >> mip, 1u), Math::Max(desc.m_height >> mip, 1u) };
        }


        bool TestBit(const festd::span<const uint64_t> bits, const MipTiles& mip, const uint32_t tile)
        {
            return (bits[mip.m_firstBitWord + tile / 64] >> (tile % 64) & 1) != 0;
        }


        void SetBit(const festd::span<uint64_t> bits, const MipTiles& mip, const uint32_t tile)
        {
            bits[mip.m_firstBitWord + tile / 64] |= UINT64_C(1) << (tile % 64);
        }


        void ClearBit(const festd::span<uint64_t> bits, const MipTiles& mip, const uint32_t tile)
        {
            bits[mip.m_firstBitWord + tile / 64] &= ~(UINT64_C(1) << (tile % 64));
        }


        uint32_t CountBits(const festd::span<const uint64_t> bits, const MipTiles& mip)
        {
            uint32_t count = 0;
            for (uint32_t word = 0; word < mip.GetBitWordCount(); ++word)
                count += std::popcount(bits[mip.m_firstBitWord + word]);

            return count;
        }


        //! Calls the function with the index of every set tile of the mip.
        template<class TFunction>
        void ForEachTile(const festd::span<const uint64_t> bits, const MipTiles& mip, const TFunction& function)
        {
            for (uint32_t word = 0; word < mip.GetBitWordCount(); ++word)
            {
                uint64_t remaining = bits[mip.m_firstBitWord + word];
                while (remaining != 0)
                {
                    const uint32_t tile = word * 64 + std::countr_zero(remaining);
                    remaining &= remaining - 1;
                    function(tile);
                }
            }
        }


        //! Wrapping matches the addressing of material samplers, so filtering across texture edges stays resident.
        uint32_t WrapTile(const int32_t coordinate, const uint32_t size)
        {
            const int32_t extent = static_cast<int32_t>(size);
            return static_cast<uint32_t>((coordinate % extent + extent) % extent);
        }
    } // namespace


    struct TextureStreamer::Impl final
    {
        enum class TileSet : uint32_t
        {
            //! Tiles that feedback saw in the current and the previous epoch.
            kSeen,
            kPreviouslySeen,

            //! Only for textures that can be partially resident: requested tiles, and mapped tiles with uploaded data.
            kDesired,
            kResident,

            kCount,
            kFeedbackCount = kDesired,
        };


        //! Entries of all textures are scanned every tick, so they only hold what differs between textures of a layout.
        struct Entry final
        {
            static constexpr uint8_t kNoMip = 0xff;

            TextureAsset* m_asset = nullptr;
            const IO::ArtifactRecord* m_artifact = nullptr;
            const TextureLayout* m_layout = nullptr;
            festd::vector<uint64_t> m_tileSets;

            uint64_t m_firstFeedbackFrame = 0;

            //! Graphics queue frame that acquires the latest uploads, zero when there were none.
            uint64_t m_publicationFrame = 0;

            Memory::BuddyAllocator::Handle m_feedbackAllocation;
            uint32_t m_residencyMapRow = kInvalidIndex;
            uint32_t m_lastSeenTick = 0;
            uint32_t m_readyTick = 0;

            //! Mip indices count from the most detailed mip.
            uint8_t m_baseMip = 0;
            uint8_t m_tailMip = 0;
            uint8_t m_requestedMip = kNoMip;
            uint8_t m_desiredMip = 0;
            uint8_t m_budgetMip = 0;
            uint8_t m_keepMip = 0;
            uint8_t m_residentMip = 0;
            uint8_t m_tailTileCount = 1;

            ResidencyPolicy m_policy : 2 = ResidencyPolicy::kFeedback;
            bool m_initializing : 1 = true;
            bool m_failed : 1 = false;
            bool m_canUseReserved : 1 = false;
            bool m_isReserved : 1 = false;
            bool m_isReservedMode : 1 = false;
            bool m_hasConsumer : 1 = false;
            bool m_isDesiredDirty : 1 = true;

            [[nodiscard]] festd::span<const uint64_t> GetTiles(const TileSet set) const
            {
                const uint32_t wordCount = m_layout->m_bitWordCount;
                return festd::span<const uint64_t>(m_tileSets.data(), m_tileSets.size())
                    .subspan(festd::to_underlying(set) * wordCount, wordCount);
            }

            [[nodiscard]] festd::span<uint64_t> GetTiles(const TileSet set)
            {
                const uint32_t wordCount = m_layout->m_bitWordCount;
                const festd::span<uint64_t> tileSets(m_tileSets.data(), m_tileSets.size());
                return tileSets.subspan(festd::to_underlying(set) * wordCount, wordCount);
            }

            [[nodiscard]] const MipTiles& GetMip(const uint32_t mip) const
            {
                return m_layout->m_mips[mip];
            }
        };

        Impl(Core::Device* device, Core::ResourcePool* resourcePool, Core::AsyncCopyQueue* asyncCopyQueue,
             Core::GraphicsQueue* graphicsQueue, Core::DescriptorManager* descriptorManager)
            : m_device(device)
            , m_resourcePool(resourcePool)
            , m_asyncCopyQueue(asyncCopyQueue)
            , m_graphicsQueue(graphicsQueue)
            , m_descriptorManager(descriptorManager)
            , m_mapper(device->CreateSparseTileMapper())
        {
            FE_Assert(device && resourcePool && asyncCopyQueue && graphicsQueue && descriptorManager);
        }

        ~Impl()
        {
            while (!m_entries.empty())
                Remove(*m_entries.back().m_asset);

            ReleaseResidencyTables();
        }

        Entry* Find(const void* asset)
        {
            const uint32_t index = static_cast<const TextureAsset*>(asset)->m_streamingIndex;
            if (index >= m_entries.size() || m_entries[index].m_asset != asset)
                return nullptr;

            return &m_entries[index];
        }

        [[nodiscard]] uint32_t GetTileBytes() const
        {
            return m_mapper ? m_mapper->GetTileByteSize() : 64 * 1024;
        }

        const TextureLayout* FindOrCreateLayout(const Core::TextureDesc& desc)
        {
            for (const festd::unique_ptr<TextureLayout>& layout : m_layouts)
            {
                if (layout->m_desc == desc)
                    return layout.get();
            }

            auto& layout = m_layouts.emplace_back(festd::make_unique<TextureLayout>());
            layout->m_desc = desc;

            const bool is2D = desc.m_dimension == Core::TextureDimension::k2D && desc.m_arraySize == 1;
            if (is2D && m_mapper && m_residencyTable)
                layout->m_tileShape = m_mapper->GetTileShape(desc.m_imageFormat);

            const Core::TextureTileShape feedbackShape = layout->m_tileShape.IsValid()
                ? layout->m_tileShape
                : Core::TextureTileShape{ kTextureFeedbackTileSize, kTextureFeedbackTileSize };
            layout->m_tileShift = std::countr_zero(feedbackShape.m_width) | std::countr_zero(feedbackShape.m_height) << 8;

            const uint32_t mipCount = desc.m_mipSliceCount;
            const Core::FormatInfo format{ desc.m_imageFormat };
            layout->m_tailMip = mipCount;
            layout->m_mips.resize(mipCount);
            for (uint32_t mip = 0; mip < mipCount; ++mip)
            {
                MipTiles& tiles = layout->m_mips[mip];
                tiles.m_size = GetMipSize(desc, mip);
                tiles.m_gridWidth = Math::CeilDivide(tiles.m_size.x, feedbackShape.m_width);
                tiles.m_gridHeight = Math::CeilDivide(tiles.m_size.y, feedbackShape.m_height);
                tiles.m_firstBitWord = layout->m_bitWordCount;
                tiles.m_firstFeedbackWord = layout->m_feedbackWordCount;
                tiles.m_byteSize = format.CalculateMipByteSize(desc.GetSize(), mip);
                layout->m_bitWordCount += tiles.GetBitWordCount();
                layout->m_feedbackWordCount += tiles.GetFeedbackWordCount();

                const bool fitsTile = tiles.m_size.x >= feedbackShape.m_width && tiles.m_size.y >= feedbackShape.m_height;
                if (!fitsTile && layout->m_tailMip == mipCount)
                    layout->m_tailMip = mip;
            }

            uint64_t chainByteSize = 0;
            for (uint32_t mip = mipCount; mip > 0; --mip)
            {
                chainByteSize += layout->m_mips[mip - 1].m_byteSize;
                layout->m_mips[mip - 1].m_chainByteSize = chainByteSize;
            }

            return layout.get();
        }

        void InitializeEntry(Entry& entry)
        {
            TextureAsset& asset = *entry.m_asset;
            const uint32_t mipCount = asset.m_desc.m_mipSliceCount;
            const uint32_t assetMipCount = Math::Max(asset.m_mipTailOffsets.size(), 1u);

            entry.m_layout = FindOrCreateLayout(asset.m_desc);
            entry.m_baseMip = static_cast<uint8_t>(mipCount - Math::Min(assetMipCount, mipCount));
            entry.m_tailMip = static_cast<uint8_t>(entry.m_layout->m_tailMip);
            entry.m_residentMip = entry.m_baseMip;
            entry.m_desiredMip = entry.m_baseMip;
            entry.m_canUseReserved = entry.m_layout->m_tileShape.IsValid() && entry.m_baseMip > 0;
            asset.m_feedbackTileShift = entry.m_layout->m_tileShift;

            const TileSet setCount = entry.m_canUseReserved ? TileSet::kCount : TileSet::kFeedbackCount;
            entry.m_tileSets.resize(festd::to_underlying(setCount) * entry.m_layout->m_bitWordCount, 0);
        }

        void AllocateFeedback(Entry& entry)
        {
            TextureAsset& asset = *entry.m_asset;
            const Core::TextureDesc& desc = asset.m_desc;
            if (desc.m_dimension != Core::TextureDimension::k2D || desc.m_arraySize != 1 || entry.m_baseMip == 0)
                return;

            entry.m_feedbackAllocation = m_feedbackAllocator.Allocate(entry.m_layout->m_feedbackWordCount);
            if (!entry.m_feedbackAllocation)
            {
                Logger::LogWarning("Texture feedback arena is full; a texture stays fully resident");
                return;
            }

            asset.m_feedbackOffset = entry.m_feedbackAllocation.m_offset;
            entry.m_firstFeedbackFrame = m_graphicsQueue->GetLatestFrameFence().m_value + 1;
        }

        void ConsumeReadback(const festd::span<const std::byte> data, const uint64_t frame)
        {
            const auto* words = reinterpret_cast<const uint32_t*>(data.data());
            const uint32_t wordCount = data.size() / sizeof(uint32_t);
            for (Entry& entry : m_entries)
            {
                const uint32_t offset = entry.m_asset->m_feedbackOffset;
                if (offset == kInvalidIndex || offset + entry.m_layout->m_feedbackWordCount > wordCount)
                    continue;

                // The region may still hold bits of a previous owner in frames recorded before the allocation.
                if (frame < entry.m_firstFeedbackFrame)
                    continue;

                const festd::span<uint64_t> seen = entry.GetTiles(TileSet::kSeen);
                const festd::span<const uint64_t> previouslySeen = entry.GetTiles(TileSet::kPreviouslySeen);
                for (const MipTiles& mip : entry.m_layout->m_mips)
                {
                    for (uint32_t word = 0; word < mip.GetFeedbackWordCount(); ++word)
                    {
                        const uint64_t bits = static_cast<uint64_t>(words[offset + mip.m_firstFeedbackWord + word])
                            << (word % 2 * 32);
                        if (bits == 0)
                            continue;

                        const uint32_t index = mip.m_firstBitWord + word / 2;
                        if ((bits & ~(seen[index] | previouslySeen[index])) != 0)
                            entry.m_isDesiredDirty = true;

                        seen[index] |= bits;
                        entry.m_lastSeenTick = static_cast<uint32_t>(m_tick);
                    }
                }
            }
        }

        //! Starts the next feedback epoch, which drops the requests of tiles that the previous two epochs did not see.
        void AdvanceFeedbackEpoch()
        {
            for (Entry& entry : m_entries)
            {
                if (!entry.m_feedbackAllocation)
                    continue;

                const festd::span<uint64_t> seen = entry.GetTiles(TileSet::kSeen);
                const festd::span<uint64_t> previouslySeen = entry.GetTiles(TileSet::kPreviouslySeen);
                for (uint32_t word = 0; word < seen.size(); ++word)
                {
                    if ((previouslySeen[word] & ~seen[word]) != 0)
                        entry.m_isDesiredDirty = true;

                    previouslySeen[word] = seen[word];
                    seen[word] = 0;
                }
            }
        }

        void ConsumeFeedback()
        {
            // Every frame records a different subset of pixels, so all completed readbacks are merged in order.
            m_feedbackReadback.ConsumeCompleted([this](const festd::span<const std::byte> data, const uint64_t frame) {
                ConsumeReadback(data, frame);
            });
        }

        ResidencyPolicy GetPolicy(const Entry& entry) const
        {
            if (entry.m_requestedMip != Entry::kNoMip)
                return ResidencyPolicy::kExplicit;

            const bool hasFeedback = entry.m_feedbackAllocation && m_tick - m_lastFeedbackTick < kFeedbackInactiveTicks;
            if (!hasFeedback)
                return ResidencyPolicy::kFull;

            const bool isRegistrationOver = m_tick - entry.m_readyTick > kFeedbackRegistrationTicks;
            return entry.m_hasConsumer || !isRegistrationOver ? ResidencyPolicy::kFeedback : ResidencyPolicy::kFull;
        }

        void RefreshDesired(Entry& entry)
        {
            const ResidencyPolicy policy = GetPolicy(entry);
            if (!entry.m_isDesiredDirty && policy == entry.m_policy)
                return;

            entry.m_policy = policy;
            entry.m_isDesiredDirty = false;

            uint32_t finestMip = entry.m_baseMip;
            if (policy == ResidencyPolicy::kExplicit)
                finestMip = Math::Min(entry.m_requestedMip, entry.m_baseMip);
            else if (policy == ResidencyPolicy::kFull)
                finestMip = 0;

            if (entry.m_canUseReserved)
                RefreshDesiredTiles(entry, policy, finestMip);
            else
                entry.m_desiredMip =
                    static_cast<uint8_t>(policy == ResidencyPolicy::kFeedback ? FindFinestSeenMip(entry) : finestMip);
        }

        uint32_t FindFinestSeenMip(const Entry& entry) const
        {
            const festd::span<const uint64_t> seen = entry.GetTiles(TileSet::kSeen);
            const festd::span<const uint64_t> previouslySeen = entry.GetTiles(TileSet::kPreviouslySeen);
            for (uint32_t mip = 0; mip < entry.m_baseMip; ++mip)
            {
                if (CountBits(seen, entry.GetMip(mip)) != 0 || CountBits(previouslySeen, entry.GetMip(mip)) != 0)
                    return mip;
            }

            return entry.m_baseMip;
        }

        //! Builds the requested tiles: seen tiles, their parents in every coarser mip, then one tile of margin around them.
        //! Every tile thus has its parents and neighbors requested, which the residency map relies on.
        void RefreshDesiredTiles(Entry& entry, const ResidencyPolicy policy, const uint32_t finestMip)
        {
            m_scratchBits.assign(entry.m_layout->m_bitWordCount, 0);
            const festd::span<uint64_t> requested(m_scratchBits.data(), m_scratchBits.size());
            const festd::span<const uint64_t> seen = entry.GetTiles(TileSet::kSeen);
            const festd::span<const uint64_t> previouslySeen = entry.GetTiles(TileSet::kPreviouslySeen);
            for (uint32_t mip = 0; mip < entry.m_tailMip; ++mip)
            {
                const MipTiles& tiles = entry.GetMip(mip);
                if (policy == ResidencyPolicy::kFeedback)
                {
                    for (uint32_t word = 0; word < tiles.GetBitWordCount(); ++word)
                    {
                        const uint32_t index = tiles.m_firstBitWord + word;
                        requested[index] |= seen[index] | previouslySeen[index];
                    }
                }
                else if (mip >= finestMip)
                {
                    for (uint32_t tile = 0; tile < tiles.GetTileCount(); ++tile)
                        SetBit(requested, tiles, tile);
                }

                if (mip == 0)
                    continue;

                const MipTiles& finer = entry.GetMip(mip - 1);
                ForEachTile(requested, finer, [&](const uint32_t tile) {
                    const uint32_t x = Math::Min(tile % finer.m_gridWidth / 2, tiles.m_gridWidth - 1);
                    const uint32_t y = Math::Min(tile / finer.m_gridWidth / 2, tiles.m_gridHeight - 1);
                    SetBit(requested, tiles, y * tiles.m_gridWidth + x);
                });
            }

            const festd::span<uint64_t> desired = entry.GetTiles(TileSet::kDesired);
            festd::fill(desired.begin(), desired.end(), UINT64_C(0));
            entry.m_desiredMip = entry.m_tailMip;
            for (uint32_t mip = entry.m_tailMip; mip > 0; --mip)
            {
                const MipTiles& tiles = entry.GetMip(mip - 1);
                ForEachTile(requested, tiles, [&](const uint32_t tile) {
                    entry.m_desiredMip = static_cast<uint8_t>(mip - 1);

                    const int32_t x = static_cast<int32_t>(tile % tiles.m_gridWidth);
                    const int32_t y = static_cast<int32_t>(tile / tiles.m_gridWidth);
                    for (int32_t dy = -1; dy <= 1; ++dy)
                    {
                        for (int32_t dx = -1; dx <= 1; ++dx)
                        {
                            const uint32_t neighborX = WrapTile(x + dx, tiles.m_gridWidth);
                            const uint32_t neighborY = WrapTile(y + dy, tiles.m_gridHeight);
                            SetBit(desired, tiles, neighborY * tiles.m_gridWidth + neighborX);
                        }
                    }
                });
            }
        }

        //! Bytes of the committed chain from the mip down to the least detailed one.
        [[nodiscard]] uint64_t GetChainBytes(const Entry& entry, const uint32_t mip) const
        {
            return mip < entry.m_layout->m_mips.size() ? entry.GetMip(mip).m_chainByteSize : 0;
        }

        //! A texture becomes reserved once its requested chain is larger than a tile, as an empty reserved texture
        //! already takes a tile for its mip tail. It stays reserved while it has resident tiles; StartReserved also makes
        //! it committed when it has none and the budget grants none.
        [[nodiscard]] bool WantsReserved(const Entry& entry) const
        {
            const bool fitsTile = GetChainBytes(entry, entry.m_desiredMip) <= GetTileBytes();
            if (entry.m_isReserved)
                return !fitsTile || entry.m_residentMip < entry.m_tailMip;

            return entry.m_canUseReserved && !fitsTile;
        }

        [[nodiscard]] uint32_t GetFloorMip(const Entry& entry) const
        {
            return entry.m_isReservedMode ? entry.m_tailMip : entry.m_baseMip;
        }

        [[nodiscard]] uint32_t GetBudgetedMip(const Entry& entry) const
        {
            return Math::Max(entry.m_budgetMip, entry.m_desiredMip);
        }

        [[nodiscard]] uint64_t GetFixedCost(const Entry& entry) const
        {
            if (entry.m_isReservedMode)
                return static_cast<uint64_t>(entry.m_tailTileCount) * GetTileBytes();

            return GetChainBytes(entry, entry.m_baseMip);
        }

        [[nodiscard]] uint64_t GetLevelCost(const Entry& entry, const uint32_t mip) const
        {
            if (entry.m_isReservedMode)
                return CountBits(entry.GetTiles(TileSet::kDesired), entry.GetMip(mip)) * GetTileBytes();

            return entry.GetMip(mip).m_byteSize;
        }

        [[nodiscard]] bool CanDrop(const Entry& entry) const
        {
            return GetBudgetedMip(entry) < GetFloorMip(entry);
        }

        uint64_t DropFinestMip(Entry& entry) const
        {
            const uint32_t mip = GetBudgetedMip(entry);
            entry.m_budgetMip = static_cast<uint8_t>(mip + 1);
            return GetLevelCost(entry, mip);
        }

        [[nodiscard]] uint32_t GetBudgetedResolution(const Entry& entry) const
        {
            if (!CanDrop(entry))
                return 0;

            const Vector2UInt size = entry.GetMip(GetBudgetedMip(entry)).m_size;
            return Math::Max(size.x, size.y);
        }

        //! The cost of keeping the resident data of the next finer mip that is not budgeted anyway.
        [[nodiscard]] uint64_t GetKeepCost(const Entry& entry, const uint32_t mip) const
        {
            if (!entry.m_isReserved)
                return mip < GetBudgetedMip(entry) ? entry.GetMip(mip).m_byteSize : 0;

            const MipTiles& tiles = entry.GetMip(mip);
            const festd::span<const uint64_t> resident = entry.GetTiles(TileSet::kResident);
            const festd::span<const uint64_t> desired = entry.GetTiles(TileSet::kDesired);
            const bool isBudgeted = mip >= GetBudgetedMip(entry);
            uint32_t count = 0;
            for (uint32_t word = 0; word < tiles.GetBitWordCount(); ++word)
            {
                const uint32_t index = tiles.m_firstBitWord + word;
                count += std::popcount(resident[index] & ~(isBudgeted ? desired[index] : 0));
            }

            return static_cast<uint64_t>(count) * GetTileBytes();
        }

        [[nodiscard]] bool CanKeep(const Entry& entry) const
        {
            const bool isConverting = entry.m_isReservedMode != entry.m_isReserved;
            return !isConverting && entry.m_keepMip > entry.m_residentMip;
        }

        [[nodiscard]] bool IsBudgeted(const Entry& entry) const
        {
            return !entry.m_initializing && !entry.m_failed;
        }

        void UpdateVideoMemory()
        {
            const bool hasChanged = m_device->ConsumeVideoMemoryBudgetChange();
            if (hasChanged)
                m_outOfMemoryTick = 0;

            if (!hasChanged && m_tick < m_videoMemoryRefreshTick)
                return;

            m_videoMemory = m_device->QueryVideoMemoryBudget();
            m_videoMemoryOwnBytes = GetOwnBytes();
            m_videoMemoryRefreshTick = m_tick + kVideoMemoryRefreshTicks;
        }

        //! Device memory owned by the streamer: tile heaps and committed streamed textures.
        [[nodiscard]] uint64_t GetOwnBytes() const
        {
            uint64_t bytes = m_mapper ? m_mapper->GetAllocatedBytes() : 0;
            for (const Entry& entry : m_entries)
            {
                if (!entry.m_isReserved && entry.m_asset->m_texture)
                    bytes += GetChainBytes(entry, entry.m_residentMip);
            }

            return bytes;
        }

        [[nodiscard]] uint64_t GetBudgetBytes() const
        {
            uint64_t budget = m_memoryBudgetCap;
            if (m_videoMemory.m_budget != std::numeric_limits<uint64_t>::max())
            {
                // Usage outside of the streamer was measured together with the budget.
                const uint64_t otherUsage = m_videoMemory.m_usage - Math::Min(m_videoMemory.m_usage, m_videoMemoryOwnBytes);
                const uint64_t reserved = otherUsage + kVideoMemorySafetyMargin;
                budget = Math::Min(budget, m_videoMemory.m_budget - Math::Min(m_videoMemory.m_budget, reserved));
            }

            if (m_outOfMemoryTick != 0 && m_tick - m_outOfMemoryTick < kOutOfMemoryHoldTicks)
                budget = Math::Min(budget, m_outOfMemoryBudget);

            // Free tiles of partially used heaps are left to the safety margin. Subtracting them would move the budget
            // whenever a heap is created or destroyed, which would map and unmap the same tiles back and forth.
            return budget;
        }

        //! Budgets the desired mips of all textures in stages:
        //! 1. at most two passes drop the finest mip of every texture whose budgeted resolution is above 2K,
        //! 2. further passes drop the finest mip of every texture until the budget fits,
        //! 3. resident mips beyond the budgeted ones are kept while they fit, so that nothing unloads without pressure.
        void UpdateBudget()
        {
            festd::vector<Entry*>& entries = m_scratchEntries;
            entries.clear();
            uint64_t used = 0;
            for (Entry& entry : m_entries)
            {
                entry.m_budgetMip = entry.m_desiredMip;
                entry.m_keepMip = static_cast<uint8_t>(GetFloorMip(entry));
                if (!IsBudgeted(entry))
                {
                    used += GetChainBytes(entry, entry.m_residentMip);
                    continue;
                }

                used += GetFixedCost(entry);
                for (uint32_t mip = entry.m_desiredMip; mip < GetFloorMip(entry); ++mip)
                    used += GetLevelCost(entry, mip);

                entries.push_back(&entry);
            }

            const uint64_t budget = GetBudgetBytes();
            const auto byResolution = [this](const Entry* lhs, const Entry* rhs) {
                const uint32_t lhsResolution = GetBudgetedResolution(*lhs);
                const uint32_t rhsResolution = GetBudgetedResolution(*rhs);
                if (lhsResolution != rhsResolution)
                    return lhsResolution > rhsResolution;

                return lhs->m_lastSeenTick < rhs->m_lastSeenTick;
            };

            if (used > budget)
                festd::sort(entries.begin(), entries.end(), byResolution);

            for (uint32_t iteration = 0; iteration < kLargeMipDropIterations && used > budget; ++iteration)
            {
                for (Entry* entry : entries)
                {
                    if (GetBudgetedResolution(*entry) <= kLargeMipResolution)
                        continue;

                    used -= DropFinestMip(*entry);
                    if (used <= budget)
                        break;
                }
            }

            while (used > budget)
            {
                festd::sort(entries.begin(), entries.end(), byResolution);
                bool hasDropped = false;
                for (Entry* entry : entries)
                {
                    if (!CanDrop(*entry))
                        continue;

                    used -= DropFinestMip(*entry);
                    hasDropped = true;
                    if (used <= budget)
                        break;
                }

                if (!hasDropped)
                    break;
            }

            // Dropping mips never makes a texture keep more of them, so the others can be left out of the last stage.
            festd::erase_if(entries, [this](const Entry* entry) {
                return !CanKeep(*entry);
            });

            festd::sort(entries.begin(), entries.end(), [](const Entry* lhs, const Entry* rhs) {
                return lhs->m_lastSeenTick > rhs->m_lastSeenTick;
            });

            bool hasKept = !entries.empty();
            while (used < budget && hasKept)
            {
                hasKept = false;
                for (Entry* entry : entries)
                {
                    if (!CanKeep(*entry))
                        continue;

                    const uint64_t cost = GetKeepCost(*entry, entry->m_keepMip - 1);
                    if (used + cost > budget)
                        continue;

                    --entry->m_keepMip;
                    used += cost;
                    hasKept = true;
                }
            }

            m_budgetedBytes = used;
        }

        //! Builds the tiles that should be resident: desired tiles of the budgeted mips and resident tiles worth keeping.
        festd::span<const uint64_t> BuildTarget(const Entry& entry)
        {
            m_scratchTarget.assign(entry.m_layout->m_bitWordCount, 0);
            const festd::span<const uint64_t> desired = entry.GetTiles(TileSet::kDesired);
            const festd::span<const uint64_t> resident = entry.GetTiles(TileSet::kResident);
            const uint32_t budgetedMip = GetBudgetedMip(entry);
            for (uint32_t mip = 0; mip < entry.m_tailMip; ++mip)
            {
                const MipTiles& tiles = entry.GetMip(mip);
                for (uint32_t word = 0; word < tiles.GetBitWordCount(); ++word)
                {
                    const uint32_t index = tiles.m_firstBitWord + word;
                    const uint64_t kept = mip >= entry.m_keepMip ? resident[index] : 0;
                    m_scratchTarget[index] = (mip >= budgetedMip ? desired[index] : 0) | kept;
                }
            }

            return festd::span<const uint64_t>(m_scratchTarget.data(), m_scratchTarget.size());
        }

        //! Collects set tiles of the bit set, from the least detailed mip, up to a tile count.
        void CollectTiles(const Entry& entry, const festd::span<const uint64_t> bits,
                          festd::vector<Core::TextureTileRange>& ranges, const uint32_t maxTileCount) const
        {
            ranges.clear();
            uint32_t tileCount = 0;
            for (uint32_t mip = entry.m_tailMip; mip > 0 && tileCount < maxTileCount; --mip)
            {
                const MipTiles& tiles = entry.GetMip(mip - 1);
                for (uint32_t tile = 0; tile < tiles.GetTileCount() && tileCount < maxTileCount; ++tile)
                {
                    if (!TestBit(bits, tiles, tile))
                        continue;

                    const bool extends = !ranges.empty() && ranges.back().m_mip == mip - 1
                        && ranges.back().m_firstTile + ranges.back().m_tileCount == tile;
                    if (extends)
                        ++ranges.back().m_tileCount;
                    else
                        ranges.push_back({ mip - 1, tile, 1 });

                    ++tileCount;
                }
            }
        }

        void SetResidentTiles(Entry& entry, const festd::span<const Core::TextureTileRange> ranges, const bool value)
        {
            const festd::span<uint64_t> resident = entry.GetTiles(TileSet::kResident);
            for (const Core::TextureTileRange& range : ranges)
            {
                const MipTiles& tiles = entry.GetMip(range.m_mip);
                for (uint32_t tile = range.m_firstTile; tile < range.m_firstTile + range.m_tileCount; ++tile)
                {
                    if (value)
                        SetBit(resident, tiles, tile);
                    else
                        ClearBit(resident, tiles, tile);
                }
            }
        }

        void UpdateResidentMip(Entry& entry)
        {
            if (!entry.m_isReserved)
                return;

            entry.m_residentMip = entry.m_tailMip;
            for (uint32_t mip = 0; mip < entry.m_tailMip; ++mip)
            {
                if (CountBits(entry.GetTiles(TileSet::kResident), entry.GetMip(mip)) != 0)
                {
                    entry.m_residentMip = static_cast<uint8_t>(mip);
                    break;
                }
            }

            entry.m_asset->m_residentMip = entry.m_asset->m_desc.m_mipSliceCount - entry.m_residentMip - 1;
        }

        [[nodiscard]] bool IsSafeTile(const Entry& entry, const festd::span<const uint64_t> bits, const uint32_t mip,
                                      const uint32_t x, const uint32_t y) const
        {
            const MipTiles& tiles = entry.GetMip(mip);
            for (int32_t dy = -1; dy <= 1; ++dy)
            {
                for (int32_t dx = -1; dx <= 1; ++dx)
                {
                    const uint32_t neighborX = WrapTile(static_cast<int32_t>(x) + dx, tiles.m_gridWidth);
                    const uint32_t neighborY = WrapTile(static_cast<int32_t>(y) + dy, tiles.m_gridHeight);
                    if (!TestBit(bits, tiles, neighborY * tiles.m_gridWidth + neighborX))
                        return false;
                }
            }

            return true;
        }

        //! Writes the most detailed mip shaders may sample in each tile region of mip 0. A mip is safe when the tile
        //! covering the region and its neighbors, which bilinear filtering can reach, are resident in it and in every
        //! coarser mip.
        void PublishResidency(const Entry& entry, const festd::span<const uint64_t> bits)
        {
            if (entry.m_residencyMapRow == kInvalidIndex)
                return;

            const MipTiles& regions = entry.GetMip(0);
            const uint32_t regionCount = regions.GetTileCount();
            const DB::Slice<TextureResidencyMapTable> residencyMap = GetResidencyMap(entry);
            festd::vector<uint32_t>& words = m_scratchWords;
            words.assign(residencyMap.m_count, 0);
            bool isRefined = false;
            for (uint32_t region = 0; region < regionCount; ++region)
            {
                const uint32_t regionX = region % regions.m_gridWidth;
                const uint32_t regionY = region / regions.m_gridWidth;
                uint32_t safeMip = entry.m_tailMip;
                for (uint32_t mip = entry.m_tailMip; mip > 0; --mip)
                {
                    const MipTiles& tiles = entry.GetMip(mip - 1);
                    const uint32_t x = Math::Min(regionX >> (mip - 1), tiles.m_gridWidth - 1);
                    const uint32_t y = Math::Min(regionY >> (mip - 1), tiles.m_gridHeight - 1);
                    if (!IsSafeTile(entry, bits, mip - 1, x, y))
                        break;

                    safeMip = mip - 1;
                }

                const uint32_t shift = region % 4 * 8;
                words[region / 4] |= safeMip << shift;

                const uint32_t previousWord = m_residencyMapTable->ReadRow(residencyMap.m_rowIndex + region / 4).m_regions.Get();
                isRefined = isRefined || safeMip < (previousWord >> shift & 0xff);
            }

            if (isRefined)
                ++entry.m_asset->m_refinementCount;

            m_residencyMapTable->CopyColumn_m_regions(residencyMap, words);
        }

        void WriteResidencyRow(const Entry& entry)
        {
            const TextureAsset& asset = *entry.m_asset;
            if (!m_residencyTable || asset.m_descriptorIndex >= kTextureResidencyRowCount)
                return;

            const MipTiles& regions = entry.GetMip(0);
            const Vector2UInt size = asset.m_desc.GetSize2D();
            const uint32_t shiftX = asset.m_feedbackTileShift & 0xff;
            const uint32_t shiftY = asset.m_feedbackTileShift >> 8 & 0xff;

            TextureResidencyLayout layout;
            layout.m_map = entry.m_residencyMapRow;
            layout.m_grid = regions.m_gridWidth | regions.m_gridHeight << 16;
            layout.m_regionScale = Vector2(static_cast<float>(size.x) / static_cast<float>(1u << shiftX),
                                           static_cast<float>(size.y) / static_cast<float>(1u << shiftY));
            m_residencyTable->WriteRow(asset.m_descriptorIndex).m_layout.Get() = layout;
        }

        void ClearResidencyRow(const uint32_t descriptorIndex)
        {
            if (!m_residencyTable || descriptorIndex >= kTextureResidencyRowCount)
                return;

            m_residencyTable->WriteRow(descriptorIndex).m_layout.Get().m_map = kInvalidIndex;
        }

        [[nodiscard]] DB::Slice<TextureResidencyMapTable> GetResidencyMap(const Entry& entry) const
        {
            FE_AssertDebug(entry.m_residencyMapRow != kInvalidIndex);
            return { entry.m_residencyMapRow, Math::CeilDivide(entry.GetMip(0).GetTileCount(), 4u) };
        }

        void AllocateResidencyMap(Entry& entry)
        {
            if (!m_residencyMapTable || entry.m_residencyMapRow != kInvalidIndex)
                return;

            const uint32_t wordCount = Math::CeilDivide(entry.GetMip(0).GetTileCount(), 4u);
            entry.m_residencyMapRow = m_residencyMapTable->AllocateRows(wordCount).m_rowIndex;
        }

        void FreeResidencyMap(Entry& entry)
        {
            if (entry.m_residencyMapRow == kInvalidIndex)
                return;

            m_residencyMapTable->Free(GetResidencyMap(entry));
            entry.m_residencyMapRow = kInvalidIndex;
        }

        void PublishUploads(Entry& entry, Core::Texture* texture, const uint32_t mips)
        {
            const Core::TextureDesc desc = texture->GetDesc();
            for (uint32_t bits = mips; bits != 0; bits &= bits - 1)
            {
                const uint32_t mip = std::countr_zero(bits);
                const Core::TextureView view{ texture, Core::TextureSubresource::Create(desc, mip, 0) };
                entry.m_publicationFrame = m_graphicsQueue->PublishShaderRead(view).m_value;
            }
        }

        void SetDescriptor(Entry& entry, const Core::TextureView view)
        {
            TextureAsset& asset = *entry.m_asset;
            if (asset.m_descriptorIndex == kInvalidIndex)
                asset.m_descriptorIndex = m_descriptorManager->CreateSRV(view).m_value;
            else
                m_descriptorManager->Update(TextureSRVDescriptor{ asset.m_descriptorIndex }, view);

            WriteResidencyRow(entry);
        }

        void CompleteCommitted(Entry& entry, TextureStreamingOperation& operation)
        {
            TextureAsset& asset = *entry.m_asset;
            Rc<Core::Texture> texture = operation.TakeTexture();
            const Core::TextureSubresource uploaded = operation.GetUploadedSubresource();
            if (uploaded != Core::TextureSubresource::kInvalid)
            {
                const Core::TextureView view{ texture.Get(), uploaded };
                entry.m_publicationFrame = m_graphicsQueue->PublishShaderRead(view).m_value;
            }

            // A reserved texture that only held its mip tail was replaced; shaders stop clamping with its residency map.
            if (entry.m_isReserved)
            {
                entry.m_isReserved = false;
                FreeResidencyMap(entry);
            }

            if (asset.m_residentMip == kInvalidIndex || operation.GetTargetIndex() > asset.m_residentMip)
                ++asset.m_refinementCount;

            asset.m_residentMip = operation.GetTargetIndex();
            entry.m_residentMip = static_cast<uint8_t>(asset.m_desc.m_mipSliceCount - asset.m_residentMip - 1);
            SetDescriptor(entry, Core::TextureView(texture.Get()));
            asset.m_texture = std::move(texture);
        }

        void CompleteReserved(Entry& entry, TextureStreamingOperation& operation)
        {
            TextureAsset& asset = *entry.m_asset;
            const festd::span<const Core::TextureTileRange> tiles = operation.GetProcessedTiles();
            uint32_t tileCount = 0;
            for (const Core::TextureTileRange& range : tiles)
                tileCount += range.m_tileCount;

            if (operation.GetType() == AssetStreamingOperationType::kStreamOut)
            {
                m_statistics.m_unmappedTileCount += tileCount;
                SetResidentTiles(entry, tiles, false);
                PublishResidency(entry, entry.GetTiles(TileSet::kResident));
                UpdateResidentMip(entry);
                return;
            }

            if (operation.GetType() == AssetStreamingOperationType::kCreateResource)
            {
                Rc<Core::Texture> texture = operation.TakeTexture();
                ++m_statistics.m_reservedTextureCount;
                entry.m_isReserved = true;
                entry.m_tailMip = static_cast<uint8_t>(m_mapper->GetMipTailFirstMip(texture.Get()));
                entry.m_tailTileCount = static_cast<uint8_t>(m_mapper->GetMipTailByteSize(texture.Get()) / GetTileBytes());
                entry.m_isDesiredDirty = true;

                const festd::span<uint64_t> resident = entry.GetTiles(TileSet::kResident);
                festd::fill(resident.begin(), resident.end(), UINT64_C(0));
                AllocateResidencyMap(entry);

                // The descriptor switches to the new image in the frame that acquires its uploads.
                PublishUploads(entry, texture.Get(), operation.GetUploadedMips());
                asset.m_texture = std::move(texture);
                SetDescriptor(entry, Core::TextureView(asset.m_texture.Get()));
            }
            else
            {
                PublishUploads(entry, asset.m_texture.Get(), operation.GetUploadedMips());
            }

            m_statistics.m_mappedTileCount += tileCount;
            SetResidentTiles(entry, tiles, true);
            PublishResidency(entry, entry.GetTiles(TileSet::kResident));
            UpdateResidentMip(entry);
        }

        void Complete(Entry& entry)
        {
            TextureStreamingOperation* operation = entry.m_asset->m_currentOperation;
            if (operation->IsReserved())
                CompleteReserved(entry, *operation);
            else
                CompleteCommitted(entry, *operation);

            operation->Destroy();
            entry.m_asset->m_currentOperation = nullptr;
        }

        void Fail(Entry& entry)
        {
            TextureStreamingOperation* operation = entry.m_asset->m_currentOperation;
            const TextureStreamingFailure failure = operation->GetFailure();
            if (operation->IsReserved() && operation->GetType() == AssetStreamingOperationType::kStreamOut)
            {
                // Tiles that were not unmapped stay resident and keep their data.
                SetResidentTiles(entry, operation->GetProcessedTiles(), false);
                PublishResidency(entry, entry.GetTiles(TileSet::kResident));
                UpdateResidentMip(entry);
                entry.m_failed = true;
            }
            else if (failure == TextureStreamingFailure::kUnsupported)
            {
                entry.m_canUseReserved = false;
                entry.m_isDesiredDirty = true;
            }
            else if (failure == TextureStreamingFailure::kOutOfMemory)
            {
                // The budget did not account for some memory; hold the budget at the current usage for a while.
                m_outOfMemoryTick = m_tick;
                m_outOfMemoryBudget =
                    m_budgetedBytes - Math::Min(m_budgetedBytes, static_cast<uint64_t>(GetTileBytes()) * kMaxTilesPerOperation);
                m_videoMemoryRefreshTick = 0;
            }
            else
            {
                entry.m_failed = true;
            }

            operation->Destroy();
            entry.m_asset->m_currentOperation = nullptr;
        }

        void Cancel(Entry& entry)
        {
            TextureStreamingOperation* operation = entry.m_asset->m_currentOperation;
            if (operation == nullptr)
                return;

            operation->Cancel();
            const bool isStreamOut = operation->GetType() == AssetStreamingOperationType::kStreamOut;
            if (operation->IsUploadFinished() || (operation->IsReserved() && isStreamOut))
            {
                Complete(entry);
                return;
            }

            operation->Destroy();
            entry.m_asset->m_currentOperation = nullptr;
        }

        void Remove(TextureAsset& asset)
        {
            Entry* entry = Find(&asset);
            if (entry == nullptr)
                return;

            Cancel(*entry);
            if (entry->m_feedbackAllocation)
                m_feedbackAllocator.Free(entry->m_feedbackAllocation);

            FreeResidencyMap(*entry);
            if (asset.m_descriptorIndex != kInvalidIndex)
            {
                ClearResidencyRow(asset.m_descriptorIndex);
                m_descriptorManager->FreePersistentDescriptor(asset.m_descriptorIndex);
                asset.m_descriptorIndex = kInvalidIndex;
            }

            asset.m_feedbackOffset = kInvalidIndex;
            asset.m_streamingIndex = kInvalidIndex;
            const uint32_t index = static_cast<uint32_t>(entry - m_entries.data());
            if (index + 1 != m_entries.size())
            {
                m_entries[index] = std::move(m_entries.back());
                m_entries[index].m_asset->m_streamingIndex = index;
            }

            m_entries.pop_back();
        }

        [[nodiscard]] bool IsBusy(const Entry& entry) const
        {
            if (entry.m_asset->m_currentOperation)
                return true;

            return entry.m_publicationFrame > m_completedFrame;
        }

        void StartCommitted(Entry& entry, const uint32_t targetMip)
        {
            TextureAsset& asset = *entry.m_asset;
            const uint32_t target = asset.m_desc.m_mipSliceCount - targetMip - 1;
            AssetStreamingOperationType type = AssetStreamingOperationType::kStreamOut;
            if (!asset.m_texture)
                type = AssetStreamingOperationType::kCreateResource;
            else if (targetMip < entry.m_residentMip)
                type = AssetStreamingOperationType::kStreamIn;

            asset.m_currentOperation = CreateTextureStreamingOperation_Committed(type,
                                                                                 asset,
                                                                                 *entry.m_artifact,
                                                                                 target,
                                                                                 m_device,
                                                                                 m_resourcePool,
                                                                                 m_asyncCopyQueue);
        }

        void StartReserved(Entry& entry)
        {
            TextureAsset& asset = *entry.m_asset;
            const festd::span<const uint64_t> target = BuildTarget(entry);
            festd::vector<Core::TextureTileRange>& ranges = m_scratchRanges;
            if (!entry.m_isReserved)
            {
                // Without budgeted tiles the committed texture is kept, as a reserved one would only hold its tail.
                CollectTiles(entry, target, ranges, kMaxTilesPerOperation);
                if (ranges.empty())
                    return;

                asset.m_currentOperation = CreateTextureStreamingOperation_CreateResource_Reserved(asset,
                                                                                                   *entry.m_artifact,
                                                                                                   ranges,
                                                                                                   m_device,
                                                                                                   m_resourcePool,
                                                                                                   m_asyncCopyQueue,
                                                                                                   m_mapper.Get());
                return;
            }

            const festd::span<const uint64_t> resident = entry.GetTiles(TileSet::kResident);
            m_scratchBits.resize(resident.size());
            const festd::span<uint64_t> difference(m_scratchBits.data(), m_scratchBits.size());
            for (uint32_t word = 0; word < difference.size(); ++word)
                difference[word] = resident[word] & ~target[word];

            CollectTiles(entry, difference, ranges, std::numeric_limits<uint32_t>::max());
            if (!ranges.empty())
            {
                // Shaders stop sampling the tiles in the next frame; the tiles unmap once the current frames finish.
                for (uint32_t word = 0; word < difference.size(); ++word)
                    difference[word] = resident[word] & target[word];

                PublishResidency(entry, difference);
                asset.m_currentOperation =
                    CreateTextureStreamingOperation_StreamOut_Reserved(asset,
                                                                       ranges,
                                                                       m_asyncCopyQueue,
                                                                       m_mapper.Get(),
                                                                       m_graphicsQueue->GetLatestFrameFence());
                return;
            }

            for (uint32_t word = 0; word < difference.size(); ++word)
                difference[word] = target[word] & ~resident[word];

            CollectTiles(entry, difference, ranges, kMaxTilesPerOperation);
            if (!ranges.empty())
            {
                asset.m_currentOperation = CreateTextureStreamingOperation_StreamIn_Reserved(asset,
                                                                                             *entry.m_artifact,
                                                                                             ranges,
                                                                                             m_asyncCopyQueue,
                                                                                             m_mapper.Get());
                return;
            }

            // Only the mip tail is left. A committed texture holds it in less memory, and stays until tiles are budgeted.
            if (entry.m_residentMip == entry.m_tailMip)
                StartCommitted(entry, Math::Min(entry.m_tailMip, entry.m_baseMip));
        }

        void StartOperations()
        {
            for (Entry& entry : m_entries)
            {
                if (!IsBudgeted(entry) || IsBusy(entry))
                    continue;

                if (entry.m_isReservedMode)
                {
                    StartReserved(entry);
                    continue;
                }

                // A reserved texture that only holds its mip tail is replaced even when its mips stay the same.
                const uint32_t targetMip = Math::Min(GetBudgetedMip(entry), static_cast<uint32_t>(entry.m_keepMip));
                if (targetMip != entry.m_residentMip || entry.m_isReserved)
                    StartCommitted(entry, targetMip);
            }
        }

        void TickOperations()
        {
            festd::vector<Entry*>& active = m_scratchEntries;
            active.clear();
            for (Entry& entry : m_entries)
            {
                if (entry.m_asset->m_currentOperation)
                    active.push_back(&entry);
            }

            // Loading textures go first, then the ones feedback saw most recently.
            festd::sort(active.begin(), active.end(), [](const Entry* lhs, const Entry* rhs) {
                if (lhs->m_initializing != rhs->m_initializing)
                    return lhs->m_initializing;

                return lhs->m_lastSeenTick > rhs->m_lastSeenTick;
            });

            uint64_t copyBudget = m_copyBudget;
            uint32_t tileBudget = m_tileBudget;
            for (Entry* entry : active)
            {
                const AssetStreamingOperationStatus status = entry->m_asset->m_currentOperation->Tick(copyBudget, tileBudget);
                if (status == AssetStreamingOperationStatus::kSucceeded)
                    Complete(*entry);
                else if (status == AssetStreamingOperationStatus::kFailed)
                    Fail(*entry);
            }
        }

        void CreateResidencyTables(DB::Database* database)
        {
            m_residencyTable = Memory::DefaultNew<TextureResidencyTable>(database);
            m_residencyMapTable = Memory::DefaultNew<TextureResidencyMapTable>(database);

            // Rows are addressed by descriptor index, so all of them are allocated in order up front.
            for (uint32_t rowIndex = 0; rowIndex < kTextureResidencyRowCount; rowIndex += TextureResidencyTable::kRowsPerPage)
            {
                const uint32_t rowCount = Math::Min(TextureResidencyTable::kRowsPerPage, kTextureResidencyRowCount - rowIndex);
                const DB::Slice<TextureResidencyTable> rows = m_residencyTable->AllocateRows(rowCount);
                FE_Assert(rows.m_rowIndex == rowIndex);
                for (uint32_t row = 0; row < rows.m_count; ++row)
                    m_residencyTable->WriteRow(rows.m_rowIndex + row).m_layout.Get() = { .m_map = kInvalidIndex };
            }
        }

        void ReleaseResidencyTables()
        {
            for (Entry& entry : m_entries)
                FreeResidencyMap(entry);

            // Textures can only be partially resident with the tables, so layouts depend on them.
            m_layouts.clear();
            m_residencyTable.Reset();
            m_residencyMapTable.Reset();
        }

        Core::Device* m_device;
        Core::ResourcePool* m_resourcePool;
        Core::AsyncCopyQueue* m_asyncCopyQueue;
        Core::GraphicsQueue* m_graphicsQueue;
        Core::DescriptorManager* m_descriptorManager;
        Rc<Core::SparseTileMapper> m_mapper;
        Rc<TextureResidencyTable> m_residencyTable;
        Rc<TextureResidencyMapTable> m_residencyMapTable;
        festd::vector<festd::unique_ptr<TextureLayout>> m_layouts;
        festd::vector<Entry> m_entries;
        Memory::BuddyAllocator m_feedbackAllocator{ kFeedbackArenaWords };
        Core::ReadbackRing m_feedbackReadback{ 4 };
        Core::StructuredBuffer<uint32_t> m_frameFeedback;
        festd::vector<Entry*> m_scratchEntries;
        festd::vector<uint64_t> m_scratchBits;
        festd::vector<uint64_t> m_scratchTarget;
        festd::vector<uint32_t> m_scratchWords;
        festd::vector<Core::TextureTileRange> m_scratchRanges;
        Statistics m_statistics;
        Core::VideoMemoryBudget m_videoMemory;
        uint64_t m_videoMemoryOwnBytes = 0;
        uint64_t m_videoMemoryRefreshTick = 0;
        uint64_t m_outOfMemoryTick = 0;
        uint64_t m_outOfMemoryBudget = 0;
        uint64_t m_budgetedBytes = 0;
        uint64_t m_tick = 0;
        uint64_t m_completedFrame = 0;
        uint64_t m_lastFeedbackTick = 0;
        uint64_t m_copyBudget = kDefaultCopyBudget;
        uint64_t m_memoryBudgetCap = std::numeric_limits<uint64_t>::max();
        uint32_t m_tileBudget = kDefaultTileBudget;
        uint32_t m_feedbackPhase = 0;
    };


    TextureStreamer::TextureStreamer(Core::Device* device, Core::ResourcePool* resourcePool, Core::AsyncCopyQueue* asyncCopyQueue,
                                     Core::GraphicsQueue* graphicsQueue, Core::DescriptorManager* descriptorManager)
        : m_impl(Memory::DefaultNew<Impl>(device, resourcePool, asyncCopyQueue, graphicsQueue, descriptorManager))
    {
    }


    TextureStreamer::~TextureStreamer()
    {
        Memory::DefaultDelete(m_impl);
    }


    void TextureStreamer::SetResidentMip(const TextureAsset& asset, const uint32_t mipIndex)
    {
        FE_Assert(Threading::IsMainThread());
        Impl::Entry* entry = m_impl->Find(&asset);
        FE_Assert(entry && mipIndex < asset.m_desc.m_mipSliceCount);
        entry->m_requestedMip = static_cast<uint8_t>(mipIndex);
        entry->m_isDesiredDirty = true;
        entry->m_failed = false;
    }


    void TextureStreamer::SetWorkBudgets(const uint64_t copyBytes, const uint32_t tiles)
    {
        FE_Assert(Threading::IsMainThread());
        m_impl->m_copyBudget = copyBytes;
        m_impl->m_tileBudget = tiles;
    }


    void TextureStreamer::SetMemoryBudgetCap(const uint64_t bytes)
    {
        FE_Assert(Threading::IsMainThread());
        m_impl->m_memoryBudgetCap = bytes;
    }


    uint64_t TextureStreamer::GetMappedHeapBytes() const
    {
        return m_impl->m_mapper ? m_impl->m_mapper->GetAllocatedBytes() : 0;
    }


    uint64_t TextureStreamer::GetBudgetedBytes() const
    {
        return m_impl->m_budgetedBytes;
    }


    TextureStreamer::Statistics TextureStreamer::GetStatistics() const
    {
        return m_impl->m_statistics;
    }


    void TextureStreamer::SetDatabase(DB::Database* database)
    {
        FE_Assert(m_impl->m_entries.empty(), "Attach the database before textures load");
        m_impl->ReleaseResidencyTables();
        if (database)
            m_impl->CreateResidencyTables(database);
    }


    TextureResidencyTable* TextureStreamer::GetResidencyTable() const
    {
        return m_impl->m_residencyTable.Get();
    }


    TextureResidencyMapTable* TextureStreamer::GetResidencyMapTable() const
    {
        return m_impl->m_residencyMapTable.Get();
    }


    void TextureStreamer::RegisterFeedbackConsumer(const TextureAsset& asset)
    {
        if (Impl::Entry* entry = m_impl->Find(&asset))
            entry->m_hasConsumer = true;
    }


    void TextureStreamer::BeginFeedback(Core::FrameGraph& graph)
    {
        Impl& impl = *m_impl;
        FE_Assert(!impl.m_frameFeedback, "EndFeedback was not called for the previous frame");

        uint32_t words = 0;
        for (const Impl::Entry& entry : impl.m_entries)
        {
            if (entry.m_feedbackAllocation)
                words = Math::Max(words, entry.m_feedbackAllocation.m_offset + entry.m_layout->m_feedbackWordCount);
        }

        if (words == 0 || !impl.m_feedbackReadback.CanSchedule())
            return;

        impl.m_lastFeedbackTick = impl.m_tick;
        impl.m_feedbackPhase = (impl.m_feedbackPhase + 1) % kTextureFeedbackPhaseCount;
        impl.m_frameFeedback = Core::Buffer::CreateStructured<uint32_t>(graph.GetDevice(), "TextureFeedback", words);

        const ClearTextureFeedbackConstants clear{ graph.GetUAV(impl.m_frameFeedback.Get()), words };
        graph.AddDispatch("ClearTextureFeedback",
                          ClearTextureFeedbackPipeline::GetPipeline(),
                          clear,
                          Math::CeilDivide(words, 256u));
    }


    void TextureStreamer::EndFeedback(Core::FrameGraph& graph)
    {
        Impl& impl = *m_impl;
        if (!impl.m_frameFeedback)
            return;

        impl.m_feedbackReadback.Schedule(graph, Core::BufferView(impl.m_frameFeedback.Get()), "TextureFeedbackReadback");
        impl.m_frameFeedback.Reset();
    }


    Core::StructuredBufferPtr<uint32_t> TextureStreamer::GetFrameFeedback() const
    {
        return m_impl->m_frameFeedback.Get();
    }


    uint32_t TextureStreamer::GetFeedbackPhase() const
    {
        return m_impl->m_feedbackPhase;
    }


    IO::AssetFinalizeResult TextureStreamer::FinalizeAssetLoading(IO::AssetSlot&, const IO::ArtifactRecord& artifact,
                                                                  void* candidate)
    {
        auto* asset = static_cast<TextureAsset*>(candidate);
        FE_Assert(!m_impl->Find(candidate));
        asset->m_streamingIndex = m_impl->m_entries.size();
        Impl::Entry& entry = m_impl->m_entries.emplace_back();
        entry.m_asset = asset;
        entry.m_artifact = &artifact;
        m_impl->InitializeEntry(entry);
        m_impl->AllocateFeedback(entry);

        // The mips stored in the asset need no reads, so loading completes right away and streaming takes over.
        m_impl->StartCommitted(entry, entry.m_baseMip);
        return IO::AssetFinalizeResult::kPending;
    }


    IO::AssetFinalizeResult TextureStreamer::PollFinalize(IO::AssetSlot&, void* candidate)
    {
        Impl::Entry* entry = m_impl->Find(candidate);
        if (!entry || entry->m_failed)
            return IO::AssetFinalizeResult::kFailed;

        if (entry->m_asset->m_currentOperation || !entry->m_asset->m_texture)
            return IO::AssetFinalizeResult::kPending;

        entry->m_initializing = false;
        entry->m_readyTick = static_cast<uint32_t>(m_impl->m_tick);
        return IO::AssetFinalizeResult::kSucceeded;
    }


    void TextureStreamer::CancelFinalize(IO::AssetSlot&, void* candidate)
    {
        m_impl->Remove(*static_cast<TextureAsset*>(candidate));
    }


    void TextureStreamer::Tick()
    {
        FE_PROFILER_ZONE();

        Impl& impl = *m_impl;
        ++impl.m_tick;
        impl.m_completedFrame = impl.m_graphicsQueue->GetLatestFrameFence().m_fence->GetCompletedValue();
        impl.UpdateVideoMemory();
        if (impl.m_tick % kFeedbackEpochTicks == 0)
            impl.AdvanceFeedbackEpoch();

        impl.ConsumeFeedback();
        impl.TickOperations();

        for (Impl::Entry& entry : impl.m_entries)
        {
            if (!impl.IsBudgeted(entry))
                continue;

            impl.RefreshDesired(entry);
            entry.m_isReservedMode = impl.WantsReserved(entry);
        }

        impl.UpdateBudget();
        impl.StartOperations();
    }


    bool TextureStreamer::HasRunningOperations(const IO::AssetSlot&, const void* asset) const
    {
        const Impl::Entry* entry = m_impl->Find(asset);
        return entry && entry->m_asset->m_currentOperation;
    }


    void TextureStreamer::OnAssetDestroyed(IO::AssetSlot&, void* asset)
    {
        m_impl->Remove(*static_cast<TextureAsset*>(asset));
    }


    void TextureStreamer::CancelAssetOperations(IO::AssetSlot&, void* asset)
    {
        if (Impl::Entry* entry = m_impl->Find(asset))
            m_impl->Cancel(*entry);
    }
} // namespace FE::Graphics
