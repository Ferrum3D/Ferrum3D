#include <Graphics/Assets/TextureStreamingOperation_Reserved.h>

namespace FE::Graphics
{
    namespace
    {
        struct TextureStreamingOperation_StreamIn_Reserved final : public TextureStreamingOperation_ReservedUpload
        {
            TextureStreamingOperation_StreamIn_Reserved(const TextureAsset& asset, const IO::ArtifactRecord& artifact,
                                                        const festd::span<const Core::TextureTileRange> tiles,
                                                        Core::AsyncCopyQueue* copyQueue, Core::SparseTileMapper* mapper)
                : TextureStreamingOperation_ReservedUpload(AssetStreamingOperationType::kStreamIn, tiles, copyQueue, mapper)
            {
                m_texture = asset.m_texture;
                const auto startReads = [this, &asset, &artifact] {
                    return StartReadingTiles(asset, artifact);
                };
                StartPreparation(startReads, [this, &asset, &artifact] {
                    RecordUploads(asset, artifact);
                });
            }

            void Destroy() override
            {
                Cancel();
                Memory::DefaultDelete(this);
            }
        };
    } // namespace


    TextureStreamingOperation* CreateTextureStreamingOperation_StreamIn_Reserved(
        const TextureAsset& asset, const IO::ArtifactRecord& artifact, const festd::span<const Core::TextureTileRange> tiles,
        Core::AsyncCopyQueue* copyQueue, Core::SparseTileMapper* mapper)
    {
        return Memory::DefaultNew<TextureStreamingOperation_StreamIn_Reserved>(asset, artifact, tiles, copyQueue, mapper);
    }
} // namespace FE::Graphics
