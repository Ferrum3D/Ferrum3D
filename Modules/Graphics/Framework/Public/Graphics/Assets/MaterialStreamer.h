#pragma once
#include <Core/IO/AssetManager.h>
#include <Graphics/Assets/MaterialAssets.h>

namespace FE::Graphics::Core
{
    struct PipelineFactory;
} // namespace FE::Graphics::Core

namespace FE::Graphics
{
    struct MaterialParameterAllocator;

    struct MaterialStreamer final : public IO::Streamer
    {
        MaterialStreamer(MaterialParameterAllocator* allocator, Core::PipelineFactory* pipelineFactory);

        IO::AssetLoadStatus BeginLoad(const IO::ArtifactRecord& artifact, void* asset) override;
        bool Unload(const IO::ArtifactRecord& artifact, void* asset, IO::AssetUnloadMode mode) override;
        [[nodiscard]] bool ReloadsWithDependency(Rtti::TypeID dependencyTypeId) const override;

    private:
        MaterialParameterAllocator* m_allocator = nullptr;
        Core::PipelineFactory* m_pipelineFactory = nullptr;
    };
} // namespace FE::Graphics
