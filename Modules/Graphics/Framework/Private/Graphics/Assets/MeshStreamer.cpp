#include <Core/Threading/Thread.h>
#include <Graphics/Assets/MeshStreamer.h>
#include <Graphics/Assets/MeshStreamingOperation.h>
#include <Graphics/Core/GraphicsQueue.h>
#include <festd/unordered_map.h>
#include <festd/vector.h>

namespace FE::Graphics
{
    struct MeshStreamer::Impl final
    {
        struct Entry final
        {
            MeshAsset* m_asset = nullptr;
            const IO::ArtifactRecord* m_artifact = nullptr;
            uint32_t m_requestedLod = 0;

            //! The most detailed LOD asked for in finest-first order; invalid until the first request.
            uint32_t m_finestLod = kInvalidIndex;
            bool m_initializing = true;
            bool m_failed = false;
            bool m_unloading = false;
        };

        Impl(Core::Device* device, Core::ResourcePool* resourcePool, Core::AsyncCopyQueue* asyncCopyQueue,
             Core::GraphicsQueue* graphicsQueue)
            : m_device(device)
            , m_resourcePool(resourcePool)
            , m_asyncCopyQueue(asyncCopyQueue)
            , m_graphicsQueue(graphicsQueue)
        {
            FE_Assert(device && resourcePool && asyncCopyQueue && graphicsQueue);
        }

        ~Impl()
        {
            for (auto& [asset, entry] : m_entries)
                Cancel(entry);
        }

        void RequestLod(Entry& entry, const uint32_t finestLod)
        {
            const uint32_t lodCount = entry.m_asset->m_lodErrors.size();
            if (lodCount == 0)
                return;

            entry.m_finestLod = finestLod;
            entry.m_requestedLod = lodCount - Math::Min(finestLod, lodCount - 1) - 1;
            entry.m_failed = false;
        }

        void Start(Entry& entry)
        {
            MeshAsset& asset = *entry.m_asset;
            if (asset.m_residentLod == kInvalidIndex)
            {
                asset.m_currentOperation = CreateMeshStreamingOperation_CreateResource(asset,
                                                                                       *entry.m_artifact,
                                                                                       entry.m_requestedLod,
                                                                                       m_device,
                                                                                       m_resourcePool,
                                                                                       m_asyncCopyQueue);
            }
            else if (entry.m_requestedLod > asset.m_residentLod)
            {
                const uint32_t requestedLod = Math::Min(entry.m_requestedLod, asset.m_residentLod + 1);
                asset.m_currentOperation = CreateMeshStreamingOperation_StreamIn(asset,
                                                                                 *entry.m_artifact,
                                                                                 requestedLod,
                                                                                 m_device,
                                                                                 m_resourcePool,
                                                                                 m_asyncCopyQueue);
            }
            else
            {
                asset.m_currentOperation = CreateMeshStreamingOperation_StreamOut(asset,
                                                                                  *entry.m_artifact,
                                                                                  entry.m_requestedLod,
                                                                                  m_device,
                                                                                  m_resourcePool,
                                                                                  m_asyncCopyQueue);
            }
        }

        void Complete(Entry& entry)
        {
            MeshAsset& asset = *entry.m_asset;
            MeshStreamingOperation* operation = asset.m_currentOperation;
            Rc<Core::Buffer> buffer = operation->TakeBuffer();
            m_graphicsQueue->PublishShaderRead(buffer.Get());
            asset.m_buffer = std::move(buffer);
            asset.m_residentLod = operation->GetTargetIndex();
            operation->Destroy();
            asset.m_currentOperation = nullptr;
        }

        void Fail(Entry& entry)
        {
            MeshAsset& asset = *entry.m_asset;
            entry.m_failed = true;
            if (!entry.m_initializing)
                entry.m_requestedLod = asset.m_residentLod;
            asset.m_currentOperation->Destroy();
            asset.m_currentOperation = nullptr;
        }

        void Cancel(Entry& entry)
        {
            MeshStreamingOperation* operation = entry.m_asset->m_currentOperation;
            if (!operation)
                return;

            operation->Cancel();
            operation->Destroy();
            entry.m_asset->m_currentOperation = nullptr;
        }

        Entry* Find(const void* asset)
        {
            const auto iter = m_entries.find(asset);
            return iter == m_entries.end() ? nullptr : &iter->second;
        }

        Entry& Add(const IO::ArtifactRecord& artifact, MeshAsset* asset)
        {
            Entry& entry = m_entries[asset];
            entry.m_asset = asset;
            entry.m_artifact = &artifact;
            m_versions[artifact.m_assetId].push_back(asset);
            return entry;
        }

        void Remove(Entry& entry)
        {
            Cancel(entry);

            const MeshAsset* asset = entry.m_asset;
            const auto versions = m_versions.find(entry.m_artifact->m_assetId);
            versions->second.erase(festd::find(versions->second, asset));
            if (versions->second.empty())
                m_versions.erase(versions);

            m_entries.erase(asset);
        }

        Core::Device* m_device = nullptr;
        Core::ResourcePool* m_resourcePool = nullptr;
        Core::AsyncCopyQueue* m_asyncCopyQueue = nullptr;
        Core::GraphicsQueue* m_graphicsQueue = nullptr;

        //! Every version of every loaded mesh by its object. Hot reload loads a new version next to the current one.
        festd::unordered_dense_map<const void*, Entry> m_entries;
        festd::unordered_dense_map<IO::AssetID, festd::inline_vector<const MeshAsset*, 2>> m_versions;
    };


    MeshStreamer::MeshStreamer(Core::Device* device, Core::ResourcePool* resourcePool, Core::AsyncCopyQueue* asyncCopyQueue,
                               Core::GraphicsQueue* graphicsQueue)
    {
        m_impl = Memory::DefaultNew<Impl>(device, resourcePool, asyncCopyQueue, graphicsQueue);
    }


    MeshStreamer::~MeshStreamer()
    {
        Memory::DefaultDelete(m_impl);
    }


    void MeshStreamer::SetResidentLod(const MeshAsset& asset, const uint32_t lodIndex)
    {
        FE_Assert(Threading::IsMainThread());
        const Impl::Entry* entry = m_impl->Find(&asset);
        FE_Assert(entry && lodIndex < asset.m_lodErrors.size());

        // A version that is being loaded by hot reload replaces this one, so it needs the same detail.
        for (const MeshAsset* version : m_impl->m_versions.find(entry->m_artifact->m_assetId)->second)
        {
            Impl::Entry& versionEntry = *m_impl->Find(version);
            if (!versionEntry.m_unloading)
                m_impl->RequestLod(versionEntry, lodIndex);
        }
    }


    IO::AssetLoadStatus MeshStreamer::BeginLoad(const IO::ArtifactRecord& artifact, void* asset)
    {
        FE_Assert(!m_impl->Find(asset));

        // Hot reload keeps the detail that was requested for the current version.
        uint32_t finestLod = kInvalidIndex;
        if (const auto versions = m_impl->m_versions.find(artifact.m_assetId); versions != m_impl->m_versions.end())
        {
            for (const MeshAsset* version : versions->second)
            {
                const Impl::Entry& versionEntry = *m_impl->Find(version);
                if (!versionEntry.m_unloading)
                    finestLod = versionEntry.m_finestLod;
            }
        }

        Impl::Entry& entry = m_impl->Add(artifact, static_cast<MeshAsset*>(asset));
        if (finestLod != kInvalidIndex)
            m_impl->RequestLod(entry, finestLod);

        return IO::AssetLoadStatus::kPending;
    }


    IO::AssetLoadStatus MeshStreamer::PollLoad(void* asset)
    {
        Impl::Entry* entry = m_impl->Find(asset);
        if (!entry || entry->m_failed)
            return IO::AssetLoadStatus::kFailed;

        if (entry->m_asset->m_currentOperation || !entry->m_asset->m_buffer)
            return IO::AssetLoadStatus::kPending;

        entry->m_initializing = false;
        return IO::AssetLoadStatus::kSucceeded;
    }


    bool MeshStreamer::Unload(const IO::ArtifactRecord&, void* asset, const IO::AssetUnloadMode mode)
    {
        auto* mesh = static_cast<MeshAsset*>(asset);
        Impl::Entry* entry = m_impl->Find(asset);
        if (mesh->m_currentOperation && mode == IO::AssetUnloadMode::kDeferred)
        {
            // Tick finishes the operation but must not start more of them.
            entry->m_unloading = true;
            return false;
        }

        if (entry)
            m_impl->Remove(*entry);

        mesh->m_buffer.Reset();
        return true;
    }


    void MeshStreamer::Tick()
    {
        for (auto& [asset, entry] : m_impl->m_entries)
        {
            MeshStreamingOperation* operation = entry.m_asset->m_currentOperation;
            if (operation)
            {
                const AssetStreamingOperationStatus status = operation->Tick();
                if (status == AssetStreamingOperationStatus::kSucceeded)
                    m_impl->Complete(entry);
                else if (status == AssetStreamingOperationStatus::kFailed)
                    m_impl->Fail(entry);
            }
            else if (!entry.m_failed && !entry.m_unloading && entry.m_asset->m_residentLod != entry.m_requestedLod)
            {
                m_impl->Start(entry);
            }
        }
    }
} // namespace FE::Graphics
