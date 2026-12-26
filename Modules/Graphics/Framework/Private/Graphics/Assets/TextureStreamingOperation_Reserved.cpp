#include <Graphics/Assets/TextureStreamingOperation_Reserved.h>

namespace FE::Graphics
{
    namespace
    {
        using Status = AssetStreamingOperationStatus;
        using MappingResult = Core::TextureMappingResult;


        //! Inclusive range of compression chunks of one payload.
        struct ChunkInterval final
        {
            uint32_t m_payloadIndex = 0;
            uint32_t m_firstChunk = 0;
            uint32_t m_lastChunk = 0;
        };


        uint32_t FindChunk(const IO::ArtifactPayloadRecord& payload, const uint64_t offset)
        {
            uint64_t chunkEnd = 0;
            for (uint32_t chunkIndex = 0; chunkIndex < payload.m_chunks.size(); ++chunkIndex)
            {
                chunkEnd += payload.m_chunks[chunkIndex].m_uncompressedSize;
                if (offset < chunkEnd)
                    return chunkIndex;
            }

            return payload.m_chunks.empty() ? 0 : payload.m_chunks.size() - 1;
        }


        void MergeChunkIntervals(festd::vector<ChunkInterval>& intervals)
        {
            festd::sort(intervals.begin(), intervals.end(), [](const ChunkInterval& lhs, const ChunkInterval& rhs) {
                if (lhs.m_payloadIndex != rhs.m_payloadIndex)
                    return lhs.m_payloadIndex < rhs.m_payloadIndex;

                return lhs.m_firstChunk < rhs.m_firstChunk;
            });

            uint32_t mergedCount = 0;
            for (const ChunkInterval& interval : intervals)
            {
                ChunkInterval* previous = mergedCount != 0 ? &intervals[mergedCount - 1] : nullptr;
                const bool isAdjacent = previous && previous->m_payloadIndex == interval.m_payloadIndex
                    && interval.m_firstChunk <= previous->m_lastChunk + 1;
                if (isAdjacent)
                {
                    previous->m_lastChunk = Math::Max(previous->m_lastChunk, interval.m_lastChunk);
                    continue;
                }

                intervals[mergedCount++] = interval;
            }

            intervals.resize(mergedCount);
        }


        //! The texel rectangle of a tile, clipped to its mip.
        struct TileRect final
        {
            Vector2UInt m_offset;
            Vector2UInt m_extent;
        };


        TileRect GetTileRect(const Vector2UInt mipSize, const Core::TextureTileShape shape, const uint32_t tile)
        {
            const uint32_t gridWidth = Math::CeilDivide(mipSize.x, shape.m_width);
            const Vector2UInt offset{ tile % gridWidth * shape.m_width, tile / gridWidth * shape.m_height };
            const Vector2UInt extent{ Math::Min(shape.m_width, mipSize.x - offset.x),
                                      Math::Min(shape.m_height, mipSize.y - offset.y) };
            return { offset, extent };
        }


        //! Payload zero is the serialized asset, followed by the mips that are not part of its tail, from the coarsest.
        uint32_t GetMipPayload(const TextureAsset& asset, const uint32_t mip)
        {
            return 1 + (asset.m_desc.m_mipSliceCount - 1 - mip) - asset.m_mipTailOffsets.size();
        }
    } // namespace


    void ReservedTileBatch::Setup(Core::Texture* texture, Core::SparseTileMapper* mapper,
                                  const festd::span<const Core::TextureTileRange> ranges, const bool map, const bool mapsTail)
    {
        m_texture = texture;
        m_mapper = mapper;
        m_ranges.assign(ranges.begin(), ranges.end());
        m_map = map;
        m_requiresRequest = mapsTail;
        m_tailTiles = mapsTail ? mapper->GetMipTailByteSize(texture) / mapper->GetTileByteSize() : 0;
    }


    ReservedTileBatch::Status ReservedTileBatch::Tick(uint32_t& budget)
    {
        if (!Collect())
            return Status::kPending;

        if (m_result != MappingResult::kSucceeded)
            return Status::kFailed;

        if (m_nextRange == m_ranges.size() && !m_requiresRequest)
            return Status::kSucceeded;

        // The mip tail is mapped with the first request; its tiles count against the budget of the first ticks.
        const uint32_t tail = Math::Min(m_tailTiles, budget);
        m_tailTiles -= tail;
        budget -= tail;
        if (m_tailTiles != 0)
            return Status::kPending;

        while (m_nextRange < m_ranges.size() && budget != 0)
        {
            const Core::TextureTileRange& range = m_ranges[m_nextRange];
            const uint32_t count = Math::Min(range.m_tileCount - m_nextTile, budget);
            m_requestRanges.push_back({ range.m_mip, range.m_firstTile + m_nextTile, count });
            budget -= count;
            m_nextTile += count;
            if (m_nextTile == range.m_tileCount)
            {
                ++m_nextRange;
                m_nextTile = 0;
            }
        }

        if (m_requestRanges.empty() && !m_requiresRequest)
            return Status::kPending;

        m_requiresRequest = false;
        m_completion = WaitGroup::Create();
        m_mapper->Execute(m_texture, m_requestRanges, m_map, m_result, m_completion.Get());
        m_hasStarted = true;
        return Status::kPending;
    }


    bool ReservedTileBatch::BeginRollback()
    {
        if (!m_map || m_completedRanges.empty())
            return false;

        m_ranges = std::move(m_completedRanges);
        m_completedRanges.clear();
        m_result = MappingResult::kSucceeded;
        m_tailTiles = 0;
        m_nextRange = 0;
        m_nextTile = 0;
        m_map = false;
        m_requiresRequest = false;
        return true;
    }


    void ReservedTileBatch::WaitForRequest()
    {
        if (m_completion)
            m_completion->Wait();

        FE_Verify(Collect());
    }


    void ReservedTileBatch::Finish()
    {
        WaitForRequest();
        uint32_t budget = std::numeric_limits<uint32_t>::max();
        while (Tick(budget) == Status::kPending)
        {
            WaitForRequest();
            budget = std::numeric_limits<uint32_t>::max();
        }
    }


    bool ReservedTileBatch::Collect()
    {
        if (!m_completion)
            return true;

        if (!m_completion->IsSignaled())
            return false;

        m_completion.Reset();
        if (m_result == MappingResult::kSucceeded)
            m_completedRanges.insert(m_completedRanges.end(), m_requestRanges.begin(), m_requestRanges.end());

        m_requestRanges.clear();
        return true;
    }


    TextureStreamingOperation_ReservedUpload::TextureStreamingOperation_ReservedUpload(
        const AssetStreamingOperationType type, const festd::span<const Core::TextureTileRange> tiles,
        Core::AsyncCopyQueue* copyQueue, Core::SparseTileMapper* mapper)
        : TextureStreamingOperation(type, 0, copyQueue)
        , m_mapper(mapper)
        , m_tiles(tiles.begin(), tiles.end())
        , m_isNewImage(type == AssetStreamingOperationType::kCreateResource)
    {
    }


    bool TextureStreamingOperation_ReservedUpload::StartReadingTiles(const TextureAsset& asset,
                                                                     const IO::ArtifactRecord& artifact)
    {
        const Core::TextureDesc desc = m_texture->GetDesc();
        const uint32_t mipCount = desc.m_mipSliceCount;
        const uint32_t tailMip = m_mapper->GetMipTailFirstMip(m_texture.Get());
        const uint32_t tailMipCount = asset.m_mipTailOffsets.size();

        // The streamer estimates the tail before the image exists; mips inside the actual tail come with the tail.
        festd::erase_if(m_tiles, [tailMip](const Core::TextureTileRange& range) {
            return range.m_mip >= tailMip;
        });

        const Core::FormatInfo format{ desc.m_imageFormat };
        const uint32_t blockSize = format.m_isBlockCompressed ? 4 : 1;
        const Core::TextureTileShape shape = m_mapper->GetTileShape(desc.m_imageFormat);
        festd::vector<ChunkInterval> intervals;
        if (m_isNewImage)
        {
            for (uint32_t mip = tailMip; mip < mipCount; ++mip)
            {
                if (mipCount - 1 - mip < tailMipCount)
                    continue;

                const uint32_t payload = GetMipPayload(asset, mip);
                if (payload >= artifact.m_payloads.size() || artifact.m_payloads[payload].m_chunks.empty())
                {
                    m_failure = TextureStreamingFailure::kData;
                    return false;
                }

                intervals.push_back({ payload, 0, artifact.m_payloads[payload].m_chunks.size() - 1 });
            }
        }

        for (const Core::TextureTileRange& range : m_tiles)
        {
            const uint32_t payload = GetMipPayload(asset, range.m_mip);
            if (payload >= artifact.m_payloads.size())
            {
                m_failure = TextureStreamingFailure::kData;
                return false;
            }

            const Vector2UInt mipSize{ Math::Max(desc.m_width >> range.m_mip, 1u), Math::Max(desc.m_height >> range.m_mip, 1u) };
            const uint32_t rowPitch = format.CalculateRowPitch(desc.m_width, range.m_mip);
            for (uint32_t tile = range.m_firstTile; tile < range.m_firstTile + range.m_tileCount; ++tile)
            {
                const TileRect rect = GetTileRect(mipSize, shape, tile);
                const uint64_t firstByte = uint64_t{ rect.m_offset.y / blockSize } * rowPitch;
                const uint64_t lastByte =
                    uint64_t{ Math::CeilDivide(rect.m_offset.y + rect.m_extent.y, blockSize) } * rowPitch - 1;
                const IO::ArtifactPayloadRecord& record = artifact.m_payloads[payload];
                intervals.push_back({ payload, FindChunk(record, firstByte), FindChunk(record, lastByte) });
            }
        }

        MergeChunkIntervals(intervals);
        festd::inline_vector<PayloadChunkRange, 16> reads;
        for (const ChunkInterval& interval : intervals)
            reads.push_back({ interval.m_payloadIndex, interval.m_firstChunk, interval.m_lastChunk - interval.m_firstChunk + 1 });

        if (StartReadingChunks(artifact, reads))
            return true;

        m_failure = IsCancellationRequested() ? TextureStreamingFailure::kNone : TextureStreamingFailure::kData;
        return false;
    }


    void TextureStreamingOperation_ReservedUpload::RecordUploads(const TextureAsset& asset, const IO::ArtifactRecord& artifact)
    {
        if (!FinishReading(artifact))
        {
            m_failure = IsCancellationRequested() ? TextureStreamingFailure::kNone : TextureStreamingFailure::kData;
            return;
        }

        const Core::TextureDesc desc = m_texture->GetDesc();
        const uint32_t mipCount = desc.m_mipSliceCount;
        const uint32_t tailMipCount = asset.m_mipTailOffsets.size();
        const Core::FormatInfo format{ desc.m_imageFormat };
        const uint32_t blockSize = format.m_isBlockCompressed ? 4 : 1;
        const Core::TextureTileShape shape = m_mapper->GetTileShape(desc.m_imageFormat);

        Core::AsyncCopyCommandListBuilder builder = CreateCommandListBuilder();
        uint64_t copyBytes = 0;
        if (m_isNewImage)
        {
            for (uint32_t mip = m_mapper->GetMipTailFirstMip(m_texture.Get()); mip < mipCount; ++mip)
            {
                const uint32_t assetMip = mipCount - 1 - mip;
                const uint32_t mipBytes = format.CalculateMipByteSize(desc.GetSize(), mip);
                const bool isAssetTail = assetMip < tailMipCount;
                const PayloadBytes bytes = isAssetTail
                    ? PayloadBytes{ asset.m_mipTailData.data(), asset.m_mipTailOffsets[assetMip] }
                    : FindPayloadBytes(GetMipPayload(asset, mip), 0, mipBytes);
                if (bytes.m_data == nullptr)
                {
                    m_failure = TextureStreamingFailure::kData;
                    return;
                }

                builder.UploadTexture(m_texture.Get(),
                                      bytes.m_data,
                                      bytes.m_offset,
                                      Core::TextureSubresource::Create(desc, mip, 0));
                m_uploadedMips |= 1u << mip;
                copyBytes += mipBytes;
            }
        }

        for (const Core::TextureTileRange& range : m_tiles)
        {
            const Vector2UInt mipSize{ Math::Max(desc.m_width >> range.m_mip, 1u), Math::Max(desc.m_height >> range.m_mip, 1u) };
            const uint32_t rowPitch = format.CalculateRowPitch(desc.m_width, range.m_mip);
            const auto subresource = Core::TextureSubresource::Create(desc, range.m_mip, 0);
            for (uint32_t tile = range.m_firstTile; tile < range.m_firstTile + range.m_tileCount; ++tile)
            {
                const TileRect rect = GetTileRect(mipSize, shape, tile);
                const uint32_t rowCount = Math::CeilDivide(rect.m_extent.y, blockSize);
                const uint32_t rowBytes = Math::CeilDivide(rect.m_extent.x, blockSize) * format.m_texelByteSize;
                const uint32_t offset =
                    rect.m_offset.y / blockSize * rowPitch + rect.m_offset.x / blockSize * format.m_texelByteSize;
                const uint32_t size = (rowCount - 1) * rowPitch + rowBytes;
                const PayloadBytes bytes = FindPayloadBytes(GetMipPayload(asset, range.m_mip), offset, size);
                if (bytes.m_data == nullptr)
                {
                    m_failure = TextureStreamingFailure::kData;
                    return;
                }

                builder.UploadTextureRegion(m_texture.Get(),
                                            bytes.m_data,
                                            bytes.m_offset,
                                            rowPitch,
                                            subresource,
                                            rect.m_offset,
                                            rect.m_extent);
                copyBytes += uint64_t{ rowCount } * rowBytes;
            }

            m_uploadedMips |= 1u << range.m_mip;
        }

        FinishCommandList(builder, copyBytes);
    }


    AssetStreamingOperationStatus TextureStreamingOperation_ReservedUpload::Tick(uint64_t& copyBudget, uint32_t& tileBudget)
    {
        const Status prepared = PollPreparation();
        if (prepared != Status::kSucceeded)
            return prepared;

        if (!m_isMappingSetup)
        {
            m_mapping.Setup(m_texture.Get(), m_mapper, m_tiles, true, m_isNewImage);
            m_isMappingSetup = true;
        }

        const Status mapped = m_mapping.Tick(tileBudget);
        if (mapped == Status::kPending)
            return mapped;

        if (m_isRollingBack)
            return Status::kFailed;

        if (mapped == Status::kFailed)
        {
            const bool isOutOfMemory = m_mapping.GetResult() == MappingResult::kOutOfMemory;
            m_failure = isOutOfMemory ? TextureStreamingFailure::kOutOfMemory : TextureStreamingFailure::kUnsupported;

            // A new image releases its tiles when it is destroyed; an existing one keeps only its previous tiles.
            m_isRollingBack = !m_isNewImage && m_mapping.BeginRollback();
            return m_isRollingBack ? Status::kPending : Status::kFailed;
        }

        return TickUpload(copyBudget);
    }


    void TextureStreamingOperation_ReservedUpload::Cancel()
    {
        TextureStreamingOperation::Cancel();
        m_mapping.WaitForRequest();
        if (IsUploadFinished() || m_isNewImage)
            return;

        if (m_isRollingBack || m_mapping.BeginRollback())
            m_mapping.Finish();
    }
} // namespace FE::Graphics
