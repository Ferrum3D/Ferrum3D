#pragma once
#include <Core/IO/Artifact.h>
#include <Core/IO/AssetManager.h>
#include <Graphics/Assets/Assets.h>

namespace FE::Graphics::Core
{
    struct AsyncCopyQueue;
    struct Device;
    struct GraphicsQueue;
    struct ResourcePool;
} // namespace FE::Graphics::Core

namespace FE::Graphics
{
    //! Explicit LOD residency controller. Requests use finest-first indices: LOD 0 is the original mesh.
    struct MeshStreamer final : public IO::Streamer
    {
        MeshStreamer(Core::Device* device, Core::ResourcePool* resourcePool, Core::AsyncCopyQueue* asyncCopyQueue,
                     Core::GraphicsQueue* graphicsQueue);
        ~MeshStreamer() override;

        MeshStreamer(const MeshStreamer&) = delete;
        MeshStreamer& operator=(const MeshStreamer&) = delete;

        //! Makes the requested LOD and all coarser LODs resident. Asset residency indices remain least-detailed-first.
        //! The request also applies to the versions of the asset that hot reload loads later.
        void SetResidentLod(const MeshAsset& asset, uint32_t lodIndex);

        IO::AssetLoadStatus BeginLoad(const IO::ArtifactRecord& artifact, void* asset) override;
        IO::AssetLoadStatus PollLoad(void* asset) override;
        bool Unload(const IO::ArtifactRecord& artifact, void* asset, IO::AssetUnloadMode mode) override;
        void Tick() override;

    private:
        struct Impl;
        Impl* m_impl = nullptr;
    };
} // namespace FE::Graphics
