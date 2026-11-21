#include <Core/Jobs/Jobs.h>
#include <Graphics/Assets/TextureStreamingOperation_Reserved.h>

namespace FE::Graphics
{
    namespace
    {
        struct TextureStreamingOperation_CreateResource_Reserved final : public TextureStreamingOperation_ReservedUpload
        {
            TextureStreamingOperation_CreateResource_Reserved(const TextureAsset& asset, const IO::ArtifactRecord& artifact,
                                                              const festd::span<const Core::TextureTileRange> tiles,
                                                              Core::Device* device, Core::ResourcePool* pool,
                                                              Core::AsyncCopyQueue* copyQueue, Core::SparseTileMapper* mapper)
                : TextureStreamingOperation_ReservedUpload(AssetStreamingOperationType::kCreateResource, tiles, copyQueue, mapper)
            {
                Jobs::DispatchBackground(
                    [this, &asset, &artifact, device, pool] {
                        m_texture = Core::Texture::Create(device, "ReservedStreamedTexture", asset.m_desc);
                        if (!m_mapper->InitializeReservedTexture(m_texture.Get(), pool))
                        {
                            m_texture.Reset();
                            m_failure = TextureStreamingFailure::kUnsupported;
                            return;
                        }

                        PrepareTiles(asset, artifact, true);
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


    TextureStreamingOperation* CreateTextureStreamingOperation_CreateResource_Reserved(
        const TextureAsset& asset, const IO::ArtifactRecord& artifact, const festd::span<const Core::TextureTileRange> tiles,
        Core::Device* device, Core::ResourcePool* pool, Core::AsyncCopyQueue* copyQueue, Core::SparseTileMapper* mapper)
    {
        return Memory::DefaultNew<TextureStreamingOperation_CreateResource_Reserved>(asset,
                                                                                     artifact,
                                                                                     tiles,
                                                                                     device,
                                                                                     pool,
                                                                                     copyQueue,
                                                                                     mapper);
    }
} // namespace FE::Graphics
