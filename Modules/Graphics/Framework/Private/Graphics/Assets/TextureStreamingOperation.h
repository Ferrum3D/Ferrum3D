#pragma once
#include <Core/Memory/PoolAllocator.h>
#include <Graphics/Assets/AssetStreamingOperation.h>
#include <Graphics/Assets/Assets.h>
#include <Graphics/Core/Fence.h>
#include <Graphics/Core/SparseTileMapper.h>

namespace FE::Graphics
{
    enum class TextureStreamingFailure : uint8_t
    {
        kNone,
        //! Reading or validating the payloads failed.
        kData,
        //! The device ran out of memory for tiles.
        kOutOfMemory,
        //! The texture cannot be partially resident, so it has to stay committed.
        kUnsupported,
    };


    struct TextureStreamingOperation : public AssetStreamingOperation
    {
        AssetStreamingOperationStatus Tick() final;
        virtual AssetStreamingOperationStatus Tick(uint64_t& copyBudget, uint32_t& tileBudget) = 0;
        void Cancel() override;

        Rc<Core::Texture> TakeTexture();

        //! Mips of a committed texture written by the upload, or kInvalid before the upload completes.
        [[nodiscard]] Core::TextureSubresource GetUploadedSubresource() const;

        //! True once every upload of the operation has completed, also when it was cancelled afterwards.
        [[nodiscard]] bool IsUploadFinished() const
        {
            return m_uploadFinished;
        }

        [[nodiscard]] TextureStreamingFailure GetFailure() const
        {
            return m_failure;
        }

        [[nodiscard]] virtual bool IsReserved() const = 0;

        //! Tiles a reserved operation mapped and uploaded, or unmapped.
        [[nodiscard]] virtual festd::span<const Core::TextureTileRange> GetProcessedTiles() const
        {
            return {};
        }

        //! Bit mask of the mips of a reserved texture written by the upload.
        [[nodiscard]] virtual uint32_t GetUploadedMips() const
        {
            return 0;
        }

    protected:
        TextureStreamingOperation(AssetStreamingOperationType type, uint32_t targetMip, Core::AsyncCopyQueue* asyncCopyQueue);

        void SetUploadedSubresource(const Core::TextureSubresource subresource)
        {
            m_uploadSubresource = subresource;
        }

        [[nodiscard]] AssetStreamingOperationStatus PollPreparation() const;
        AssetStreamingOperationStatus TickUpload(uint64_t& copyBudget);
        [[nodiscard]] Core::AsyncCopyCommandListBuilder CreateCommandListBuilder();
        void FinishCommandList(Core::AsyncCopyCommandListBuilder& builder, uint64_t copyBytes);

        Rc<Core::Texture> m_texture;
        TextureStreamingFailure m_failure = TextureStreamingFailure::kNone;

    private:
        Memory::PoolAllocator m_commandAllocator;
        Core::TextureSubresource m_uploadSubresource = Core::TextureSubresource::kInvalid;
        uint64_t m_copyBytes = 0;
        bool m_uploadFinished = false;
    };


    //! Replaces the texture of the asset with a committed one holding the mips up to targetMip. Mips the previous texture
    //! holds are copied from it on the copy queue; only the others are read and uploaded. A previous reserved texture
    //! must hold no tiles, so that the mips counted by TextureAsset::m_residentMip are those of its mip tail.
    TextureStreamingOperation* CreateTextureStreamingOperation_Committed(AssetStreamingOperationType type,
                                                                         const TextureAsset& asset,
                                                                         const IO::ArtifactRecord& artifact, uint32_t targetMip,
                                                                         Core::Device* device, Core::ResourcePool* pool,
                                                                         Core::AsyncCopyQueue* copyQueue);

    //! Creates a reserved image, maps its mip tail and the tiles, and uploads them. Existing committed mips are not copied.
    TextureStreamingOperation* CreateTextureStreamingOperation_CreateResource_Reserved(
        const TextureAsset& asset, const IO::ArtifactRecord& artifact, festd::span<const Core::TextureTileRange> tiles,
        Core::Device* device, Core::ResourcePool* pool, Core::AsyncCopyQueue* copyQueue, Core::SparseTileMapper* mapper);

    //! Maps and uploads tiles of the reserved image of the asset.
    TextureStreamingOperation* CreateTextureStreamingOperation_StreamIn_Reserved(const TextureAsset& asset,
                                                                                 const IO::ArtifactRecord& artifact,
                                                                                 festd::span<const Core::TextureTileRange> tiles,
                                                                                 Core::AsyncCopyQueue* copyQueue,
                                                                                 Core::SparseTileMapper* mapper);

    //! Unmaps tiles of the reserved image of the asset once the retire fence completes.
    TextureStreamingOperation* CreateTextureStreamingOperation_StreamOut_Reserved(const TextureAsset& asset,
                                                                                  festd::span<const Core::TextureTileRange> tiles,
                                                                                  Core::AsyncCopyQueue* copyQueue,
                                                                                  Core::SparseTileMapper* mapper,
                                                                                  Core::FenceSyncPoint retireFence);
} // namespace FE::Graphics
