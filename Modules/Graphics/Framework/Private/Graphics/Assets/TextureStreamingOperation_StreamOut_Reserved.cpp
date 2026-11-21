#include <Graphics/Assets/TextureStreamingOperation_Reserved.h>

namespace FE::Graphics
{
    namespace
    {
        struct TextureStreamingOperation_StreamOut_Reserved final : public TextureStreamingOperation
        {
            TextureStreamingOperation_StreamOut_Reserved(const TextureAsset& asset,
                                                         const festd::span<const Core::TextureTileRange> tiles,
                                                         Core::AsyncCopyQueue* copyQueue, Core::SparseTileMapper* mapper,
                                                         Core::FenceSyncPoint retireFence)
                : TextureStreamingOperation(AssetStreamingOperationType::kStreamOut, 0, copyQueue)
                , m_retireFence(std::move(retireFence))
            {
                m_texture = asset.m_texture;
                m_mapping.Setup(m_texture.Get(), mapper, tiles, false, false);
                m_prepareDone->Signal();
            }

            AssetStreamingOperationStatus Tick(uint64_t&, uint32_t& tileBudget) override
            {
                // Frames that could still sample the tiles finish before the tiles lose their memory.
                if (!m_retireFence.IsReady())
                    return AssetStreamingOperationStatus::kPending;

                const AssetStreamingOperationStatus status = m_mapping.Tick(tileBudget);
                if (status == AssetStreamingOperationStatus::kFailed)
                    m_failure = TextureStreamingFailure::kUnsupported;

                return status;
            }

            bool IsReserved() const override
            {
                return true;
            }

            festd::span<const Core::TextureTileRange> GetProcessedTiles() const override
            {
                return m_mapping.GetCompletedRanges();
            }

            void Cancel() override
            {
                m_mapping.WaitForRequest();
            }

            void Destroy() override
            {
                Cancel();
                Memory::DefaultDelete(this);
            }

        private:
            Core::FenceSyncPoint m_retireFence;
            ReservedTileBatch m_mapping;
        };
    } // namespace


    TextureStreamingOperation* CreateTextureStreamingOperation_StreamOut_Reserved(
        const TextureAsset& asset, const festd::span<const Core::TextureTileRange> tiles, Core::AsyncCopyQueue* copyQueue,
        Core::SparseTileMapper* mapper, Core::FenceSyncPoint retireFence)
    {
        return Memory::DefaultNew<TextureStreamingOperation_StreamOut_Reserved>(asset,
                                                                                tiles,
                                                                                copyQueue,
                                                                                mapper,
                                                                                std::move(retireFence));
    }
} // namespace FE::Graphics
