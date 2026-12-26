#include <Graphics/Assets/MaterialStreamer.h>
#include <Graphics/Materials/MaterialInstance.h>

namespace FE::Graphics
{
    MaterialStreamer::MaterialStreamer(MaterialParameterAllocator* allocator, Core::PipelineFactory* pipelineFactory)
        : m_allocator(allocator)
        , m_pipelineFactory(pipelineFactory)
    {
    }


    IO::AssetLoadStatus MaterialStreamer::BeginLoad(const IO::ArtifactRecord&, void* asset)
    {
        auto* instance = static_cast<MaterialInstanceAsset*>(asset);
        FE_Assert(instance->m_runtime == nullptr);

        IO::AssetPin material{ IO::AssetManager::Find(instance->m_material) };
        if (!material)
            return IO::AssetLoadStatus::kFailed;

        instance->m_runtime =
            Memory::DefaultNew<MaterialInstanceRuntime>(std::move(material), instance, m_allocator, m_pipelineFactory);
        return IO::AssetLoadStatus::kSucceeded;
    }


    bool MaterialStreamer::Unload(const IO::ArtifactRecord&, void* asset, IO::AssetUnloadMode)
    {
        auto* instance = static_cast<MaterialInstanceAsset*>(asset);
        if (instance->m_runtime)
            Memory::DefaultDelete(instance->m_runtime);

        instance->m_runtime = nullptr;
        return true;
    }


    bool MaterialStreamer::ReloadsWithDependency(const Rtti::TypeID dependencyTypeId) const
    {
        // The runtime is built from the material once, while the state of textures is read every frame.
        return dependencyTypeId == Rtti::GetTypeID<MaterialAsset>();
    }
} // namespace FE::Graphics
