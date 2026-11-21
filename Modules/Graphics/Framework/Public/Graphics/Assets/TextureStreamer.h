#pragma once
#include <Core/IO/Artifact.h>
#include <Core/IO/AssetManager.h>
#include <Graphics/Assets/Assets.h>

namespace FE::Graphics::Core
{
    struct AsyncCopyQueue;
    struct DescriptorManager;
    struct Device;
    struct FrameGraph;
    struct GraphicsQueue;
    struct ResourcePool;
} // namespace FE::Graphics::Core

namespace FE::Graphics::DB
{
    struct Database;
}

namespace FE::Graphics
{
    struct TextureResidencyMapTable;
    struct TextureResidencyTable;


    //! Streams texture tiles requested by GPU feedback and explicit mip requests within the video memory budget.
    //!
    //! Textures start committed with the mips stored in the asset. Once the requested mips exceed one tile, a texture
    //! becomes reserved and streams individual tiles; shaders then clamp their LOD with the residency tables.
    struct TextureStreamer final : public IO::Streamer
    {
        struct Statistics final
        {
            uint32_t m_reservedTextureCount = 0;
            uint64_t m_mappedTileCount = 0;
            uint64_t m_unmappedTileCount = 0;
        };

        TextureStreamer(Core::Device* device, Core::ResourcePool* resourcePool, Core::AsyncCopyQueue* asyncCopyQueue,
                        Core::GraphicsQueue* graphicsQueue, Core::DescriptorManager* descriptorManager);
        ~TextureStreamer() override;

        TextureStreamer(const TextureStreamer&) = delete;
        TextureStreamer& operator=(const TextureStreamer&) = delete;

        //! Requests every mip from mipIndex (0 is the most detailed) regardless of feedback.
        void SetResidentMip(const TextureAsset& asset, uint32_t mipIndex);
        void SetWorkBudgets(uint64_t copyBytes, uint32_t tiles);
        void SetMemoryBudgetCap(uint64_t bytes);
        [[nodiscard]] uint64_t GetMappedHeapBytes() const;

        //! Bytes the streamed textures are budgeted to use after the latest tick.
        [[nodiscard]] uint64_t GetBudgetedBytes() const;

        //! Totals since the streamer was created.
        [[nodiscard]] Statistics GetStatistics() const;

        //! Partially resident textures need the residency tables, so they are only used with a database.
        void SetDatabase(DB::Database* database);
        [[nodiscard]] TextureResidencyTable* GetResidencyTable() const;
        [[nodiscard]] TextureResidencyMapTable* GetResidencyMapTable() const;

        //! Marks a texture as sampled by shaders that record feedback and clamp their LOD to the resident tiles.
        //! Textures without such a consumer are kept fully resident within the budget.
        void RegisterFeedbackConsumer(const TextureAsset& asset);

        //! Creates the feedback buffer of the frame, unless every feedback readback is still in flight.
        void BeginFeedback(Core::FrameGraph& graph);

        //! Records the readback of the feedback that the views of the frame wrote.
        void EndFeedback(Core::FrameGraph& graph);

        //! The feedback buffer between BeginFeedback and EndFeedback, or null when the frame records no feedback.
        [[nodiscard]] Core::StructuredBufferPtr<uint32_t> GetFrameFeedback() const;

        //! Feedback records one pixel of every 4x4 block per frame; the phase selects the pixel.
        [[nodiscard]] uint32_t GetFeedbackPhase() const;

        IO::AssetFinalizeResult FinalizeAssetLoading(IO::AssetSlot& assetSlot, const IO::ArtifactRecord& artifact,
                                                     void* candidate) override;
        IO::AssetFinalizeResult PollFinalize(IO::AssetSlot& assetSlot, void* candidate) override;
        void CancelFinalize(IO::AssetSlot& assetSlot, void* candidate) override;
        void Tick() override;
        [[nodiscard]] bool HasRunningOperations(const IO::AssetSlot& assetSlot, const void* asset) const override;
        void OnAssetDestroyed(IO::AssetSlot& assetSlot, void* asset) override;
        void CancelAssetOperations(IO::AssetSlot& assetSlot, void* asset) override;

    private:
        struct Impl;
        Impl* m_impl = nullptr;
    };
} // namespace FE::Graphics
