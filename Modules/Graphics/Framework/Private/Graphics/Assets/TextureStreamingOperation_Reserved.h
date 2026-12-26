#pragma once
#include <Graphics/Assets/TextureStreamingOperation.h>

namespace FE::Graphics
{
    //! Maps or unmaps tile ranges, at most a tile budget worth of tiles per tick and one mapper request at a time.
    struct ReservedTileBatch final
    {
        using Status = AssetStreamingOperationStatus;

        //! @param mapsTail Submits a request even without ranges, so that the mip tail of a new image gets mapped.
        void Setup(Core::Texture* texture, Core::SparseTileMapper* mapper, festd::span<const Core::TextureTileRange> ranges,
                   bool map, bool mapsTail);

        Status Tick(uint32_t& budget);

        //! Starts unmapping the tiles that were mapped so far. Returns false when nothing was mapped.
        bool BeginRollback();

        void WaitForRequest();

        //! Completes the remaining requests on this thread.
        void Finish();

        //! The ranges of every completed request.
        [[nodiscard]] festd::span<const Core::TextureTileRange> GetCompletedRanges() const
        {
            return m_completedRanges;
        }

        [[nodiscard]] Core::TextureMappingResult GetResult() const
        {
            return m_result;
        }

        [[nodiscard]] bool HasStarted() const
        {
            return m_hasStarted;
        }

    private:
        bool Collect();

        Core::Texture* m_texture = nullptr;
        Core::SparseTileMapper* m_mapper = nullptr;
        festd::vector<Core::TextureTileRange> m_ranges;
        festd::vector<Core::TextureTileRange> m_requestRanges;
        festd::vector<Core::TextureTileRange> m_completedRanges;
        Rc<WaitGroup> m_completion;
        Core::TextureMappingResult m_result = Core::TextureMappingResult::kSucceeded;
        uint32_t m_tailTiles = 0;
        uint32_t m_nextRange = 0;
        uint32_t m_nextTile = 0;
        bool m_map = false;
        bool m_requiresRequest = false;
        bool m_hasStarted = false;
    };


    //! Maps tiles of a reserved image, then uploads them. A new image also gets its mip tail mapped and uploaded.
    struct TextureStreamingOperation_ReservedUpload : public TextureStreamingOperation
    {
        AssetStreamingOperationStatus Tick(uint64_t& copyBudget, uint32_t& tileBudget) final;
        void Cancel() override;

        bool IsReserved() const final
        {
            return true;
        }

        festd::span<const Core::TextureTileRange> GetProcessedTiles() const final
        {
            return m_tiles;
        }

        uint32_t GetUploadedMips() const final
        {
            return IsUploadFinished() ? m_uploadedMips : 0;
        }

    protected:
        TextureStreamingOperation_ReservedUpload(AssetStreamingOperationType type,
                                                 festd::span<const Core::TextureTileRange> tiles, Core::AsyncCopyQueue* copyQueue,
                                                 Core::SparseTileMapper* mapper);

        //! Starts to read the data of the tiles, and of the mip tail when the image is new.
        bool StartReadingTiles(const TextureAsset& asset, const IO::ArtifactRecord& artifact);

        //! Records the uploads of everything that was read.
        void RecordUploads(const TextureAsset& asset, const IO::ArtifactRecord& artifact);

        Core::SparseTileMapper* m_mapper = nullptr;

    private:
        festd::vector<Core::TextureTileRange> m_tiles;
        ReservedTileBatch m_mapping;
        uint32_t m_uploadedMips = 0;
        bool m_isNewImage = false;
        bool m_isMappingSetup = false;
        bool m_isRollingBack = false;
    };
} // namespace FE::Graphics
