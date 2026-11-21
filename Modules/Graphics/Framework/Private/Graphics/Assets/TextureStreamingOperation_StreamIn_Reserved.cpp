#include <Core/Jobs/Jobs.h>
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
                Jobs::DispatchBackground(
                    [this, &asset, &artifact] {
                        PrepareTiles(asset, artifact, false);
                    },
                    m_prepareDone.Get());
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
