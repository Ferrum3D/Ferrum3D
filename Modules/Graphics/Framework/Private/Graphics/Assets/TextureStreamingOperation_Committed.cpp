#include <Graphics/Assets/TextureStreamingOperation.h>
#include <Graphics/Core/ResourcePool.h>

namespace FE::Graphics
{
    namespace
    {
        //! Replaces the texture of an asset with a new committed texture holding a different number of mips. The textures
        //! are shared with the copy queue, so the mips that the previous texture holds are copied from it on the copy queue
        //! while frames still sample it, and only the remaining mips are read from disk.
        struct TextureStreamingOperation_Committed final : public TextureStreamingOperation
        {
            TextureStreamingOperation_Committed(const AssetStreamingOperationType type, const TextureAsset& asset,
                                                const IO::ArtifactRecord& artifact, const uint32_t targetMip,
                                                Core::Device* device, Core::ResourcePool* pool, Core::AsyncCopyQueue* copyQueue)
                : TextureStreamingOperation(type, targetMip, copyQueue)
            {
                const auto startReads = [this, &asset, &artifact] {
                    return StartReadingMips(asset, artifact);
                };
                StartPreparation(startReads, [this, &asset, &artifact, device, pool] {
                    Prepare(asset, artifact, device, pool);
                });
            }

            AssetStreamingOperationStatus Tick(uint64_t& copyBudget, uint32_t&) override
            {
                const AssetStreamingOperationStatus status = PollPreparation();
                return status == AssetStreamingOperationStatus::kSucceeded ? TickUpload(copyBudget) : status;
            }

            bool IsReserved() const override
            {
                return false;
            }

            void Destroy() override
            {
                Cancel();
                Memory::DefaultDelete(this);
            }

        private:
            //! Where the mips of the new texture come from. Asset mips are counted from the coarsest, so the previous texture
            //! holds the first ones and the payloads the last ones.
            struct MipSources final
            {
                uint32_t m_copiedMipCount = 0;
                uint32_t m_tailMipCount = 0;
                uint32_t m_firstPayloadMip = 0;
            };

            [[nodiscard]] MipSources GetMipSources(const TextureAsset& asset) const
            {
                MipSources sources;
                sources.m_copiedMipCount = asset.m_texture ? Math::Min(asset.m_residentMip, m_targetIndex) + 1 : 0;
                sources.m_tailMipCount = asset.m_mipTailOffsets.size();
                sources.m_firstPayloadMip = Math::Max(sources.m_copiedMipCount, sources.m_tailMipCount);
                return sources;
            }

            bool StartReadingMips(const TextureAsset& asset, const IO::ArtifactRecord& artifact)
            {
                const MipSources sources = GetMipSources(asset);
                if (sources.m_firstPayloadMip > m_targetIndex)
                    return true;

                const uint32_t firstPayload = 1 + sources.m_firstPayloadMip - sources.m_tailMipCount;
                if (StartReadingPayloads(artifact, firstPayload, m_targetIndex + 1 - sources.m_firstPayloadMip))
                    return true;

                m_failure = TextureStreamingFailure::kData;
                return false;
            }

            void Prepare(const TextureAsset& asset, const IO::ArtifactRecord& artifact, Core::Device* device,
                         Core::ResourcePool* pool)
            {
                if (!FinishReading(artifact))
                {
                    m_failure = IsCancellationRequested() ? TextureStreamingFailure::kNone : TextureStreamingFailure::kData;
                    return;
                }

                const auto [copiedMipCount, tailMipCount, firstPayloadMip] = GetMipSources(asset);
                CreateTexture(asset, device, pool);
                const Core::TextureDesc desc = m_texture->GetDesc();
                const Core::FormatInfo format{ desc.m_imageFormat };
                Core::AsyncCopyCommandListBuilder builder = CreateCommandListBuilder();
                uint64_t copyBytes = 0;
                if (copiedMipCount != 0)
                {
                    m_source = asset.m_texture;
                    const Core::TextureDesc sourceDesc = m_source->GetDesc();
                    const uint32_t firstSourceMip = sourceDesc.m_mipSliceCount - copiedMipCount;
                    const uint32_t firstDestinationMip = desc.m_mipSliceCount - copiedMipCount;
                    builder.CopyTexture(
                        m_source.Get(),
                        Core::TextureSubresource::CreateWhole(sourceDesc).SliceMip(firstSourceMip, copiedMipCount),
                        m_texture.Get(),
                        Core::TextureSubresource::CreateWhole(desc).SliceMip(firstDestinationMip, copiedMipCount));
                    for (uint32_t mip = firstDestinationMip; mip < desc.m_mipSliceCount; ++mip)
                        copyBytes += uint64_t{ format.CalculateMipByteSize(desc.GetSize(), mip) } * desc.m_arraySize;
                }

                for (uint32_t assetMip = copiedMipCount; assetMip <= m_targetIndex; ++assetMip)
                {
                    const uint32_t imageMip = m_targetIndex - assetMip;
                    const auto subresource = Core::TextureSubresource::Create(desc, imageMip, 0).SliceArray(0, desc.m_arraySize);
                    const bool isTail = assetMip < tailMipCount;
                    const std::byte* data =
                        isTail ? asset.m_mipTailData.data() : m_reads[assetMip - firstPayloadMip].m_data.data();
                    const uint32_t offset = isTail ? asset.m_mipTailOffsets[assetMip] : 0;
                    builder.UploadTexture(m_texture.Get(), data, offset, subresource);
                    copyBytes += uint64_t{ format.CalculateMipByteSize(desc.GetSize(), imageMip) } * desc.m_arraySize;
                }

                // Copies and uploads are released to the graphics queue alike, so every mip is published at once.
                SetUploadedSubresource(Core::TextureSubresource::CreateWhole(desc));
                FinishCommandList(builder, copyBytes);
            }

            void CreateTexture(const TextureAsset& asset, Core::Device* device, Core::ResourcePool* pool)
            {
                const uint32_t firstMip = asset.m_desc.m_mipSliceCount - m_targetIndex - 1;
                Core::TextureDesc desc = asset.m_desc;
                desc.m_width = Math::Max(desc.m_width >> firstMip, 1u);
                desc.m_height = Math::Max(desc.m_height >> firstMip, 1u);
                desc.m_depth = Math::Max(desc.m_depth >> firstMip, 1u);
                desc.m_mipSliceCount = m_targetIndex + 1;

                m_texture = Core::Texture::Create(device, "StreamedTexture", desc);
                constexpr Core::ResourceCommitParams params{
                    .m_bindFlags = Core::BarrierAccessFlags::kShaderRead | Core::BarrierAccessFlags::kCopySourceAndDest,
                    .m_memory = Core::ResourceMemory::kDeviceLocal,
                    .m_queue = Core::DeviceQueueType::kTransfer,
                    .m_sharedQueues = Core::DeviceQueueFlags::kGraphics | Core::DeviceQueueFlags::kTransfer
                };
                pool->CommitTextureMemory(m_texture.Get(), params);
            }

            //! The previous texture stays alive until the copies from it have completed.
            Rc<Core::Texture> m_source;
        };
    } // namespace


    TextureStreamingOperation* CreateTextureStreamingOperation_Committed(
        const AssetStreamingOperationType type, const TextureAsset& asset, const IO::ArtifactRecord& artifact,
        const uint32_t targetMip, Core::Device* device, Core::ResourcePool* pool, Core::AsyncCopyQueue* copyQueue)
    {
        return Memory::DefaultNew<TextureStreamingOperation_Committed>(type, asset, artifact, targetMip, device, pool, copyQueue);
    }
} // namespace FE::Graphics
