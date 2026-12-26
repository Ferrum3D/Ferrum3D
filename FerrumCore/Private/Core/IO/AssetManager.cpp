#include <Core/IO/Artifact.h>
#include <Core/IO/AssetManager.h>
#include <Core/IO/Async.h>
#include <Core/IO/DirectoryWatcher.h>
#include <Core/Jobs/Jobs.h>
#include <Core/Logging/Logger.h>
#include <Core/Threading/Mutex.h>
#include <Core/Threading/Thread.h>
#include <Core/Time/BaseTime.h>
#include <festd/unordered_map.h>
#include <festd/vector.h>

namespace FE::IO
{
    namespace
    {
        struct AssetEntry;


        enum class LoadStage : uint8_t
        {
            //! The loading job owns the version.
            kReadingFiles,

            //! Hard dependencies are loading.
            kWaitingForDependencies,

            //! The streamer returned AssetLoadStatus::kPending.
            kStreaming,

            kFinished,
        };


        //! One load of the files of an asset. The first makes the asset ready, hot reload adds more.
        //!
        //! The loading job owns everything that is not marked as locked and passes it to the main thread by adding the version
        //! to Impl::m_finishedJobs. It is a chain of jobs rather than one that waits for its reads: decompression runs in jobs
        //! too, and could not start if waiting jobs occupied every fiber.
        struct AssetVersion final
        {
            AssetEntry* m_entry = nullptr;

            //! Signaled at the end of the loading job.
            Rc<WaitGroup> m_job = WaitGroup::Create();
            AssetVersion* m_nextFinishedJob = nullptr;

            ResolvedDataSource m_metadataSource;
            festd::pmr::vector<std::byte> m_readBuffer;

            ArtifactRecord m_artifact;
            const Rtti::Type* m_type = nullptr;
            void* m_object = nullptr;
            festd::string m_error;

            //! In the order of the hard dependencies of the artifact. Each element owns a reference.
            festd::inline_vector<AssetEntry*, 4> m_dependencies;

            //! Main thread.
            LoadStage m_stage = LoadStage::kReadingFiles;
            uint32_t m_pendingDependencyCount = 0;

            //! Main thread. Index in Impl::m_streamingLoads during LoadStage::kStreaming.
            uint32_t m_streamingIndex = kInvalidIndex;

            //! Main thread. Set between Streamer::BeginLoad and a successful Streamer::Unload.
            Streamer* m_streamer = nullptr;

            //! Locked. The read in progress.
            Rc<Async::IController> m_controller;

            //! Written by the main thread under the lock.
            bool m_isCanceled = false;

#if FE_DEVELOPMENT
            //! Number of AssetPin that use the object. Only grows under the lock while the version is current.
            std::atomic<uint32_t> m_pinCount = 0;

            //! Another version was current when this one started loading.
            bool m_isReload = false;

            //! Main thread. The load failed because it would add a dependency cycle.
            bool m_hasDependencyCycle = false;

            //! Main thread. Impl::m_replacementCount when the streamer started to use the dependencies.
            uint64_t m_streamerReplacementCount = 0;
#endif
        };


        struct AssetEntry final : public Internal::AssetRecord
        {
            //! Written under the lock.
            AssetVersion* m_current = nullptr;
            AssetVersion* m_loading = nullptr;

            //! Locked. Waiting in Impl::m_releasedEntries.
            bool m_isReleased = false;

            //! Locked. The manager is gone, so the last pointer deletes the entry.
            bool m_isOrphaned = false;

            //! Locked. Loading, current and unloading versions; a retired entry is deleted after the last of them.
            uint32_t m_versionCount = 0;

            //! Main thread. No pointers are left and Impl::m_entries does not contain the entry anymore.
            bool m_isRetired = false;

            //! Main thread. Loads that continue when the asset is ready or failed.
            festd::vector<AssetVersion*> m_waitingLoads;

            //! Main thread. The latest HasDependencyCycle that reached this entry.
            uint64_t m_visitIndex = 0;

#if FE_DEVELOPMENT
            //! Main thread. Impl::m_replacementCount after hot reload replaced the object the last time.
            uint64_t m_replacementIndex = 0;
#endif
        };


        //! Guards the state marked as locked in entries, versions and the manager. It outlives managers, because asset pointers
        //! can be released by any thread during and after the shutdown.
        Threading::Mutex GAssetMutex;

        constexpr festd::string_view kShutdownError = "the asset manager has shut down";


        bool IsPinned([[maybe_unused]] const AssetVersion& version)
        {
#if FE_DEVELOPMENT
            return version.m_pinCount.load(std::memory_order_acquire) > 0;
#else
            return false;
#endif
        }


        void DestroyVersion(AssetVersion* version)
        {
            FE_PROFILER_ZONE();

            FE_Assert(!IsPinned(*version), "Asset pins must be released before the asset manager shuts down");
            if (version->m_object)
            {
                if (version->m_type->m_destructor)
                    version->m_type->m_destructor(version->m_object);

                Memory::DefaultFree(version->m_object);
            }

            Memory::DefaultDelete(version);
        }


        //! Result of loading an asset while there is no manager to load it.
        AssetEntry* CreateOrphanedEntry(const AssetID assetId)
        {
            AssetEntry* entry = Memory::DefaultNew<AssetEntry>();
            entry->m_assetId = assetId;
            entry->m_isOrphaned = true;
            entry->m_error = kShutdownError;
            entry->m_refCount.store(1, std::memory_order_relaxed);
            entry->m_state.store(AssetState::kFailed, std::memory_order_release);
            return entry;
        }


        bool ConstructObject(AssetVersion& version)
        {
            const Rtti::Type* type = version.m_type;
            if (type == nullptr || !type->m_deserialize)
                return false;

            const bool isTrivial = (type->m_flags & Rtti::TypeFlags::kTrivial) != Rtti::TypeFlags::kNone;
            if (!type->m_defaultConstructor && !isTrivial)
                return false;

            version.m_object = Memory::DefaultAllocate(type->m_size, type->m_alignment);
            if (type->m_defaultConstructor)
                type->m_defaultConstructor(version.m_object);
            else
                std::memset(version.m_object, 0, type->m_size);

            return true;
        }


#if FE_DEVELOPMENT
        //! Tools often publish several files in quick succession, so wait until the artifacts directory has been quiet.
        constexpr double kArtifactReloadDelaySeconds = 0.2;
#endif
    } // namespace


    struct AssetManager::Impl final
    {
        using ReadCallback = void (Impl::*)(AssetVersion& version);

        // Any thread.
        AssetEntry& AcquireLocked(AssetID assetId, AssetVersion*& startedVersion);
        AssetVersion& AddVersionLocked(AssetEntry& entry);
        void ReleaseLocked(AssetEntry& entry);
        void StartJob(AssetVersion& version);

        // Loading jobs.
        void ReadMetadata(AssetVersion& version);
        void OnMetadataRead(AssetVersion& version);
        bool DecodeMetadata(AssetVersion& version);
        bool AcquireDependencies(AssetVersion& version);
        void ReadPayload(AssetVersion& version);
        void OnPayloadRead(AssetVersion& version);
        void DecodePayload(AssetVersion& version);
        void StartRead(AssetVersion& version, Async::Batch&& batch, ReadCallback callback);
        bool FinishRead(AssetVersion& version);
        void FinishJob(AssetVersion& version);

        // Main thread.
        void Tick();
        void Shutdown();
        void UpdateLoads();
        void TakeFinishedJobs();
        void WaitForDependencies(AssetVersion& version);
        [[nodiscard]] bool HasDependencyCycle(const AssetVersion& version);
        void PollStreamers();
        void StartStreaming(AssetVersion& version);
        AssetLoadStatus BeginStreaming(AssetVersion& version);
        bool CheckDependencies(AssetVersion& version);
        void FinishLoading(AssetVersion& version, AssetLoadStatus status);
        void Publish(AssetVersion& version);
        void Fail(AssetVersion& version);
        void WakeWaitingLoads(AssetEntry& entry);
        void StopLoadingLocked(AssetVersion& version);
        void RemoveStreamingLoad(AssetVersion& version);
        void CancelLocked(AssetVersion& version);
        void RetireReleasedEntries();
        void UpdateUnloads();
        bool UnloadFromStreamer(AssetVersion& version, AssetUnloadMode mode);
        void ReleaseDependencies(AssetVersion& version);
        void FinishUnloading(AssetVersion& version);
        void DeleteEntry(AssetEntry* entry);

#if FE_DEVELOPMENT
        void OnReloadPublished(AssetVersion& replacedVersion);
        void OnReloadFailed(AssetVersion& version);
        void UpdateHotReload();
        void PollArtifactChanges();
        void QueueChangedAssets();
        void QueueDependents();
        void StartPendingReloads();
        void DropCyclicReloads();
        [[nodiscard]] bool IsReloadingLocked(AssetID assetId) const;
#endif

        // Locked.
        festd::unordered_dense_map<AssetID, AssetEntry*> m_entries;
        festd::vector<AssetEntry*> m_releasedEntries;
        bool m_isShuttingDown = false;

        //! Linked list of versions whose job has finished. Jobs do not touch the manager after adding a version.
        std::atomic<AssetVersion*> m_finishedJobs = nullptr;

        // Main thread.
        festd::unordered_dense_map<Rtti::TypeID, Streamer*> m_streamers;
        festd::vector<Streamer*> m_tickedStreamers;
        festd::vector<AssetVersion*> m_readyLoads;
        festd::vector<AssetVersion*> m_streamingLoads;
        festd::vector<AssetVersion*> m_unloads;
        uint64_t m_visitIndex = 0;

#if FE_DEVELOPMENT
        // Locked.
        uint32_t m_entryCount = 0;
        festd::unordered_dense_map<AssetID, uint32_t> m_loadCounts;
        Rc<WaitGroup> m_loadBarrierEntered;
        Rc<WaitGroup> m_loadBarrierResume;

        // Main thread.
        Path m_watchedCatalog;
        Rc<DirectoryWatcher> m_artifactWatcher;
        festd::vector<Path> m_changedArtifactFiles;
        uint64_t m_lastArtifactChangeTicks = 0;
        bool m_artifactChangesDropped = false;
        festd::unordered_dense_set<AssetID> m_pendingReloads;

        //! Errors of reloads that would add a dependency cycle, which another reload in progress may still break.
        festd::unordered_dense_map<AssetID, festd::string> m_cyclicReloads;

        //! Number of versions with m_isReload that are still loading.
        uint32_t m_reloadCount = 0;

        //! Number of objects replaced by hot reload, and how many of them QueueDependents has handled.
        uint64_t m_replacementCount = 0;
        uint64_t m_handledReplacementCount = 0;
#endif
    };

    AssetManager::Impl* AssetManager::GImpl = nullptr;


    AssetEntry& AssetManager::Impl::AcquireLocked(const AssetID assetId, AssetVersion*& startedVersion)
    {
        AssetEntry* entry = nullptr;
        const auto iter = m_entries.find(assetId);
        if (iter == m_entries.end())
        {
            entry = Memory::DefaultNew<AssetEntry>();
            entry->m_assetId = assetId;
            m_entries.insert({ assetId, entry });
            startedVersion = &AddVersionLocked(*entry);
#if FE_DEVELOPMENT
            ++m_entryCount;
#endif
        }
        else
        {
            entry = iter->second;

            // Nobody uses the failed asset anymore, so this is a new attempt even if Tick did not retire the entry yet.
            const bool isUnused = entry->m_refCount.load(std::memory_order_acquire) == 0;
            if (isUnused && entry->m_state.load(std::memory_order_acquire) == AssetState::kFailed)
            {
                entry->m_error.clear();
                entry->m_state.store(AssetState::kLoading, std::memory_order_release);
                startedVersion = &AddVersionLocked(*entry);
            }
        }

        entry->m_refCount.fetch_add(1, std::memory_order_relaxed);
        return *entry;
    }


    AssetVersion& AssetManager::Impl::AddVersionLocked(AssetEntry& entry)
    {
        AssetVersion* version = Memory::DefaultNew<AssetVersion>();
        version->m_entry = &entry;
        entry.m_loading = version;
        ++entry.m_versionCount;
#if FE_DEVELOPMENT
        version->m_isReload = entry.m_current != nullptr;
        ++m_loadCounts[entry.m_assetId];
#endif
        return *version;
    }


    void AssetManager::Impl::ReleaseLocked(AssetEntry& entry)
    {
        const uint32_t previousRefCount = entry.m_refCount.fetch_sub(1, std::memory_order_acq_rel);
        FE_Assert(previousRefCount > 0, "Asset reference count underflow");

        // The entry stays available until the next Tick, so that handing an asset over does not reload it.
        if (previousRefCount > 1 || entry.m_isReleased)
            return;

        entry.m_isReleased = true;
        m_releasedEntries.push_back(&entry);
    }


    void AssetManager::Impl::StartJob(AssetVersion& version)
    {
        Jobs::DispatchBackground([this, &version] {
            ReadMetadata(version);
        });
    }


    void AssetManager::Impl::ReadMetadata(AssetVersion& version)
    {
        FE_PROFILER_ZONE();

#if FE_DEVELOPMENT
        Rc<WaitGroup> entered;
        Rc<WaitGroup> resume;
        {
            std::lock_guard lock{ GAssetMutex };
            entered = m_loadBarrierEntered;
            resume = m_loadBarrierResume;
        }

        if (entered)
            entered->Signal();
        if (resume)
            resume->Wait();
#endif

        version.m_metadataSource = ArtifactStore::ResolveMeta(version.m_entry->m_assetId);
        Async::Batch batch(version.m_metadataSource);
        batch.ReadAppendToEnd(version.m_readBuffer);
        StartRead(version, std::move(batch), &Impl::OnMetadataRead);
    }


    void AssetManager::Impl::OnMetadataRead(AssetVersion& version)
    {
        FE_PROFILER_ZONE();

        // Dependencies start loading as soon as they are known, in parallel with the payload.
        if (DecodeMetadata(version) && AcquireDependencies(version))
            ReadPayload(version);
        else
            FinishJob(version);
    }


    bool AssetManager::Impl::DecodeMetadata(AssetVersion& version)
    {
        const AssetID assetId = version.m_entry->m_assetId;
        const ResolvedDataSource& source = version.m_metadataSource;
        if (!FinishRead(version))
        {
            version.m_error = Fmt::Format("{}: failed to read metadata from '{}'", assetId, source.m_filePath);
            return false;
        }

        ArtifactDecodeResult artifact =
            ArtifactStore::Decode(version.m_readBuffer, ArtifactResolutionContext{ assetId, ArtifactID::kNull, source });
        if (!artifact)
        {
            const ArtifactMetadataError& error = artifact.error();
            version.m_error = Fmt::Format("{}: invalid metadata in '{}': {}", assetId, error.m_source, error.m_message);
            return false;
        }

        version.m_artifact = std::move(artifact.value());
        version.m_type = Rtti::TypeRegistry::FindType(version.m_artifact.m_assetTypeId);
        return true;
    }


    bool AssetManager::Impl::AcquireDependencies(AssetVersion& version)
    {
        FE_PROFILER_ZONE();

        festd::inline_vector<AssetVersion*, 8> startedVersions;
        {
            std::lock_guard lock{ GAssetMutex };
            if (version.m_isCanceled)
                return false;

            for (const ArtifactDependencyRecord& dependency : version.m_artifact.m_dependencies)
            {
                if (dependency.m_kind != DependencyKind::kHard)
                    continue;

                AssetVersion* startedVersion = nullptr;
                version.m_dependencies.push_back(&AcquireLocked(dependency.m_assetId, startedVersion));
                if (startedVersion)
                    startedVersions.push_back(startedVersion);
            }
        }

        for (AssetVersion* startedVersion : startedVersions)
            StartJob(*startedVersion);

        return true;
    }


    void AssetManager::Impl::ReadPayload(AssetVersion& version)
    {
        const ArtifactPayloadRecord& payload = version.m_artifact.m_payloads.front();

        size_t byteSize = 0;
        for (const ArtifactChunkRecord& chunk : payload.m_chunks)
            byteSize += static_cast<size_t>(chunk.m_uncompressedSize);

        FE_Assert(byteSize <= Constants::kMaxU32);
        version.m_readBuffer.clear();
        version.m_readBuffer.reserve(static_cast<uint32_t>(byteSize));

        Async::Batch batch(payload.m_resolvedDataSource);
        for (const ArtifactChunkRecord& chunk : payload.m_chunks)
        {
            batch.ReadAppend(version.m_readBuffer,
                             chunk.m_compressionMethod,
                             chunk.m_compressedSize,
                             chunk.m_uncompressedSize,
                             chunk.m_offsetInPayload);
        }

        StartRead(version, std::move(batch), &Impl::OnPayloadRead);
    }


    void AssetManager::Impl::OnPayloadRead(AssetVersion& version)
    {
        FE_PROFILER_ZONE();

        DecodePayload(version);
        version.m_readBuffer = {};
        FinishJob(version);
    }


    void AssetManager::Impl::DecodePayload(AssetVersion& version)
    {
        const AssetID assetId = version.m_entry->m_assetId;
        const ArtifactPayloadRecord& payload = version.m_artifact.m_payloads.front();
        if (!FinishRead(version))
        {
            version.m_error = Fmt::Format("{}: failed to read artifact {} from '{}'",
                                          assetId,
                                          version.m_artifact.m_artifactId,
                                          payload.m_resolvedDataSource.m_filePath);
            return;
        }

        if (!VerifyPayloadChecksums(version.m_readBuffer, payload))
        {
            version.m_error = Fmt::Format("{}: payload checksum mismatch", assetId);
            return;
        }

        if (!ConstructObject(version))
        {
            version.m_error = Fmt::Format("{}: the asset type cannot be constructed and deserialized", assetId);
            return;
        }

        festd::inline_string error;
        if (!DeserializePrimaryPayload(version.m_readBuffer, *version.m_type, version.m_object, error))
            version.m_error = Fmt::Format("{}: {}", assetId, error);
    }


    void AssetManager::Impl::StartRead(AssetVersion& version, Async::Batch&& batch, const ReadCallback callback)
    {
        const Rc<WaitGroup> completion = WaitGroup::Create();
        batch.SetCompletionWaitGroup(completion.Get());

        const Rc<Async::IController> controller = Async::Read(std::move(batch));
        {
            std::lock_guard lock{ GAssetMutex };
            version.m_controller = controller;
            if (version.m_isCanceled)
                controller->Cancel();
        }

        Jobs::DispatchBackground({ completion }, [this, &version, callback] {
            (this->*callback)(version);
        });
    }


    bool AssetManager::Impl::FinishRead(AssetVersion& version)
    {
        Rc<Async::IController> controller;
        {
            std::lock_guard lock{ GAssetMutex };
            controller = std::move(version.m_controller);
            version.m_controller.Reset();
        }

        return controller->GetStatus() == Async::Status::kSucceeded;
    }


    void AssetManager::Impl::FinishJob(AssetVersion& version)
    {
        // The main thread can destroy the version as soon as it is in the list.
        const Rc<WaitGroup> job = version.m_job;
        AssetVersion* next = m_finishedJobs.load(std::memory_order_relaxed);
        do
        {
            version.m_nextFinishedJob = next;
        }
        while (!m_finishedJobs.compare_exchange_weak(next, &version, std::memory_order_release, std::memory_order_relaxed));

        job->Signal();
    }


    void AssetManager::Impl::Tick()
    {
        FE_PROFILER_ZONE();

        // Drop unused assets first, so that they are canceled rather than published.
        RetireReleasedEntries();
        UpdateLoads();
        UpdateUnloads();
#if FE_DEVELOPMENT
        UpdateHotReload();
#endif
    }


    void AssetManager::Impl::UpdateLoads()
    {
        FE_PROFILER_ZONE();

        PollStreamers();
        TakeFinishedJobs();

        // Finishing an asset makes the ones that waited for it ready, so whole chains complete in one tick.
        while (!m_readyLoads.empty())
        {
            AssetVersion& version = *m_readyLoads.back();
            m_readyLoads.pop_back();
            StartStreaming(version);
        }
    }


    void AssetManager::Impl::TakeFinishedJobs()
    {
        AssetVersion* version = m_finishedJobs.exchange(nullptr, std::memory_order_acquire);
        while (version)
        {
            AssetVersion* next = version->m_nextFinishedJob;
            if (version->m_isCanceled)
                version->m_stage = LoadStage::kFinished;
            else
                WaitForDependencies(*version);

            version = next;
        }
    }


    void AssetManager::Impl::WaitForDependencies(AssetVersion& version)
    {
        version.m_stage = LoadStage::kWaitingForDependencies;

        // The asset builder rejects cycles, but the catalog can combine artifacts from different builds. Assets of a cycle would
        // wait for each other forever, or keep each other loaded if hot reload completed the cycle.
        if (version.m_error.empty() && HasDependencyCycle(version))
        {
            version.m_error = Fmt::Format("{}: hard dependencies form a cycle", version.m_entry->m_assetId);
#if FE_DEVELOPMENT
            version.m_hasDependencyCycle = true;
#endif
        }

        if (version.m_error.empty())
        {
            for (AssetEntry* dependency : version.m_dependencies)
            {
                if (dependency->m_state.load(std::memory_order_relaxed) != AssetState::kLoading)
                    continue;

                dependency->m_waitingLoads.push_back(&version);
                ++version.m_pendingDependencyCount;
            }
        }

        if (version.m_pendingDependencyCount == 0)
            m_readyLoads.push_back(&version);
    }


    bool AssetManager::Impl::HasDependencyCycle(const AssetVersion& version)
    {
        FE_PROFILER_ZONE();

        // Assets that are ready cannot depend on one that was never published, so only waiting loads are visited, unless a
        // reload in progress adds dependencies to ready assets. The last version of a cycle to get here sees all of it.
        bool visitsReadyAssets = false;
#if FE_DEVELOPMENT
        visitsReadyAssets = m_reloadCount > 0;
#endif

        ++m_visitIndex;
        festd::inline_vector<const AssetVersion*, 16> stack;
        stack.push_back(&version);
        while (!stack.empty())
        {
            const AssetVersion* visitedVersion = stack.back();
            stack.pop_back();
            for (AssetEntry* dependency : visitedVersion->m_dependencies)
            {
                if (dependency == version.m_entry)
                    return true;

                if (std::exchange(dependency->m_visitIndex, m_visitIndex) == m_visitIndex)
                    continue;

                if (dependency->m_loading && dependency->m_loading->m_stage != LoadStage::kReadingFiles)
                    stack.push_back(dependency->m_loading);
                if (dependency->m_current && visitsReadyAssets)
                    stack.push_back(dependency->m_current);
            }
        }

        return false;
    }


    void AssetManager::Impl::PollStreamers()
    {
        FE_PROFILER_ZONE();

        for (uint32_t index = 0; index < m_streamingLoads.size();)
        {
            AssetVersion& version = *m_streamingLoads[index];
            const AssetLoadStatus status = version.m_streamer->PollLoad(version.m_object);
            if (status == AssetLoadStatus::kPending)
            {
                ++index;
                continue;
            }

            RemoveStreamingLoad(version);
            FinishLoading(version, status);
        }
    }


    void AssetManager::Impl::StartStreaming(AssetVersion& version)
    {
        const bool canStream = version.m_error.empty() && CheckDependencies(version);
        const AssetLoadStatus status = canStream ? BeginStreaming(version) : AssetLoadStatus::kFailed;
        if (status != AssetLoadStatus::kPending)
        {
            FinishLoading(version, status);
            return;
        }

        version.m_stage = LoadStage::kStreaming;
        version.m_streamingIndex = m_streamingLoads.size();
        m_streamingLoads.push_back(&version);
    }


    AssetLoadStatus AssetManager::Impl::BeginStreaming(AssetVersion& version)
    {
        FE_PROFILER_ZONE();

        const AssetEntry& entry = *version.m_entry;
        if (entry.m_current && entry.m_typeId != version.m_artifact.m_assetTypeId)
        {
            version.m_error = Fmt::Format("{}: hot reload cannot change the asset type", entry.m_assetId);
            return AssetLoadStatus::kFailed;
        }

        version.m_streamer = FindStreamer(version.m_artifact.m_assetTypeId);
        if (version.m_streamer == nullptr)
            return AssetLoadStatus::kSucceeded;

#if FE_DEVELOPMENT
        version.m_streamerReplacementCount = m_replacementCount;
#endif
        return version.m_streamer->BeginLoad(version.m_artifact, version.m_object);
    }


    bool AssetManager::Impl::CheckDependencies(AssetVersion& version)
    {
        const AssetID assetId = version.m_entry->m_assetId;
        uint32_t dependencyIndex = 0;
        for (const ArtifactDependencyRecord& dependency : version.m_artifact.m_dependencies)
        {
            if (dependency.m_kind != DependencyKind::kHard)
                continue;

            const AssetEntry& entry = *version.m_dependencies[dependencyIndex++];
            if (entry.m_state.load(std::memory_order_relaxed) == AssetState::kFailed)
            {
                version.m_error = Fmt::Format("{} -> {}", assetId, entry.m_error);
                return false;
            }

            if (dependency.m_expectedTypeId.IsValid() && dependency.m_expectedTypeId != entry.m_typeId)
            {
                version.m_error = Fmt::Format("{} -> {}: the dependency has an unexpected type", assetId, entry.m_assetId);
                return false;
            }
        }

        return true;
    }


    void AssetManager::Impl::FinishLoading(AssetVersion& version, const AssetLoadStatus status)
    {
        version.m_stage = LoadStage::kFinished;
        if (status == AssetLoadStatus::kSucceeded)
        {
            Publish(version);
            return;
        }

        if (version.m_error.empty())
            version.m_error = Fmt::Format("{}: the streamer failed to load the asset", version.m_entry->m_assetId);

        Fail(version);
    }


    void AssetManager::Impl::Publish(AssetVersion& version)
    {
        AssetEntry& entry = *version.m_entry;
        AssetVersion* replacedVersion = entry.m_current;
        {
            std::lock_guard lock{ GAssetMutex };
            entry.m_loading = nullptr;
            entry.m_current = &version;
        }

        // Other threads read the type without synchronization once the asset is ready, and hot reload cannot change it.
        if (replacedVersion == nullptr)
            entry.m_typeId = version.m_artifact.m_assetTypeId;

        entry.m_object.store(version.m_object, std::memory_order_release);
        entry.m_version.fetch_add(1, std::memory_order_release);
        entry.m_state.store(AssetState::kReady, std::memory_order_release);
        WakeWaitingLoads(entry);

#if FE_DEVELOPMENT
        if (replacedVersion)
            OnReloadPublished(*replacedVersion);
#else
        FE_Assert(replacedVersion == nullptr);
#endif
    }


    void AssetManager::Impl::Fail(AssetVersion& version)
    {
        AssetEntry& entry = *version.m_entry;
        {
            std::lock_guard lock{ GAssetMutex };
            entry.m_loading = nullptr;
        }

        m_unloads.push_back(&version);

#if FE_DEVELOPMENT
        if (version.m_isReload)
        {
            OnReloadFailed(version);
            return;
        }

        // The files changed while they were being read, so load them again before giving up.
        if (m_pendingReloads.contains(entry.m_assetId))
            return;
#endif

        entry.m_error = std::move(version.m_error);
        entry.m_state.store(AssetState::kFailed, std::memory_order_release);
        WakeWaitingLoads(entry);
    }


    void AssetManager::Impl::WakeWaitingLoads(AssetEntry& entry)
    {
        for (AssetVersion* version : entry.m_waitingLoads)
        {
            if (--version->m_pendingDependencyCount == 0)
                m_readyLoads.push_back(version);
        }

        entry.m_waitingLoads.clear();
    }


    void AssetManager::Impl::StopLoadingLocked(AssetVersion& version)
    {
        FE_AssertDebug(m_readyLoads.empty());

        CancelLocked(version);
        m_unloads.push_back(&version);
#if FE_DEVELOPMENT
        if (version.m_isReload)
            --m_reloadCount;
#endif

        // The loading job still owns the version. TakeFinishedJobs changes the stage when it ends.
        if (version.m_stage == LoadStage::kReadingFiles)
            return;

        if (version.m_stage == LoadStage::kStreaming)
            RemoveStreamingLoad(version);

        if (version.m_pendingDependencyCount > 0)
        {
            for (AssetEntry* dependency : version.m_dependencies)
            {
                festd::erase_if(dependency->m_waitingLoads, [&version](const AssetVersion* waitingLoad) {
                    return waitingLoad == &version;
                });
            }
        }

        version.m_stage = LoadStage::kFinished;
    }


    void AssetManager::Impl::RemoveStreamingLoad(AssetVersion& version)
    {
        AssetVersion* last = m_streamingLoads.back();
        last->m_streamingIndex = version.m_streamingIndex;
        m_streamingLoads[version.m_streamingIndex] = last;
        m_streamingLoads.pop_back();
        version.m_streamingIndex = kInvalidIndex;
    }


    void AssetManager::Impl::CancelLocked(AssetVersion& version)
    {
        version.m_isCanceled = true;
        if (version.m_controller)
            version.m_controller->Cancel();
    }


    void AssetManager::Impl::RetireReleasedEntries()
    {
        FE_PROFILER_ZONE();

        festd::inline_vector<AssetEntry*, 8> failedEntries;
        {
            std::lock_guard lock{ GAssetMutex };
            for (AssetEntry* entry : m_releasedEntries)
            {
                entry->m_isReleased = false;
                if (entry->m_refCount.load(std::memory_order_acquire) > 0)
                    continue;

                // From here on nobody can get the entry. Loading the asset again makes a new one.
                m_entries.erase(entry->m_assetId);
                entry->m_isRetired = true;
                if (entry->m_loading)
                    StopLoadingLocked(*entry->m_loading);

                if (entry->m_current)
                    m_unloads.push_back(entry->m_current);

                entry->m_loading = nullptr;
                entry->m_current = nullptr;
                entry->m_object.store(nullptr, std::memory_order_relaxed);
                if (entry->m_versionCount == 0)
                    failedEntries.push_back(entry);
            }

            m_releasedEntries.clear();
        }

        for (AssetEntry* entry : failedEntries)
            DeleteEntry(entry);
    }


    void AssetManager::Impl::UpdateUnloads()
    {
        FE_PROFILER_ZONE();

        // Unloading an asset releases its dependencies, which are then added to the end and unload too. Versions before the
        // index have to wait for the next tick.
        uint32_t index = 0;
        while (true)
        {
            RetireReleasedEntries();
            if (index == m_unloads.size())
                break;

            while (index < m_unloads.size())
            {
                AssetVersion& version = *m_unloads[index];
                const bool isInUse = version.m_stage == LoadStage::kReadingFiles || IsPinned(version);
                if (isInUse || !UnloadFromStreamer(version, AssetUnloadMode::kDeferred))
                {
                    ++index;
                    continue;
                }

                m_unloads[index] = m_unloads.back();
                m_unloads.pop_back();
                ReleaseDependencies(version);
                FinishUnloading(version);
            }
        }
    }


    bool AssetManager::Impl::UnloadFromStreamer(AssetVersion& version, const AssetUnloadMode mode)
    {
        if (version.m_streamer == nullptr)
            return true;

        if (!version.m_streamer->Unload(version.m_artifact, version.m_object, mode))
        {
            FE_Assert(mode == AssetUnloadMode::kDeferred, "The streamer must unload the asset immediately");
            return false;
        }

        version.m_streamer = nullptr;
        return true;
    }


    void AssetManager::Impl::ReleaseDependencies(AssetVersion& version)
    {
        std::lock_guard lock{ GAssetMutex };
        for (AssetEntry* dependency : version.m_dependencies)
            ReleaseLocked(*dependency);

        version.m_dependencies.clear();
    }


    void AssetManager::Impl::FinishUnloading(AssetVersion& version)
    {
        AssetEntry* entry = version.m_entry;
        DestroyVersion(&version);

        bool isLastVersion = false;
        {
            std::lock_guard lock{ GAssetMutex };
            isLastVersion = --entry->m_versionCount == 0;
        }

        // A failed asset has no versions either, but it is still in use.
        if (entry->m_isRetired && isLastVersion)
            DeleteEntry(entry);
    }


    void AssetManager::Impl::DeleteEntry(AssetEntry* entry)
    {
        Memory::DefaultDelete(entry);
#if FE_DEVELOPMENT
        std::lock_guard lock{ GAssetMutex };
        --m_entryCount;
#endif
    }


    void AssetManager::Impl::Shutdown()
    {
        FE_PROFILER_ZONE();

        festd::vector<Rc<WaitGroup>> jobs;
        {
            // From here on only the main thread adds or changes entries. Canceled jobs do not load more dependencies.
            std::lock_guard lock{ GAssetMutex };
            m_isShuttingDown = true;
            for (const auto& [assetId, entry] : m_entries)
            {
                if (entry->m_loading)
                {
                    CancelLocked(*entry->m_loading);
                    m_unloads.push_back(entry->m_loading);
                }
            }
        }

        for (const AssetVersion* version : m_unloads)
            jobs.push_back(version->m_job);

        if (!jobs.empty())
            WaitGroup::WaitAll(jobs);

        festd::vector<AssetEntry*> entries;
        for (const auto& [assetId, entry] : m_entries)
        {
            entries.push_back(entry);
            if (entry->m_current)
                m_unloads.push_back(entry->m_current);
        }

        // Runtime state can refer to other assets, so all of it is released before any object is destroyed.
        for (AssetVersion* version : m_unloads)
            UnloadFromStreamer(*version, AssetUnloadMode::kImmediate);

        for (AssetEntry* entry : entries)
        {
            std::lock_guard lock{ GAssetMutex };
            entry->m_object.store(nullptr, std::memory_order_release);
            entry->m_loading = nullptr;
            entry->m_current = nullptr;
            if (entry->m_state.load(std::memory_order_relaxed) != AssetState::kFailed)
            {
                entry->m_error = kShutdownError;
                entry->m_state.store(AssetState::kFailed, std::memory_order_release);
            }
        }

        for (AssetVersion* version : m_unloads)
        {
            ReleaseDependencies(*version);
            FinishUnloading(*version);
        }

        // Pointers released before this do not delete their entry, and the ones released later do.
        std::lock_guard lock{ GAssetMutex };
        for (AssetEntry* entry : entries)
        {
            if (entry->m_refCount.load(std::memory_order_acquire) == 0)
                Memory::DefaultDelete(entry);
            else
                entry->m_isOrphaned = true;
        }

        GImpl = nullptr;
    }


#if FE_DEVELOPMENT
    void AssetManager::Impl::OnReloadPublished(AssetVersion& replacedVersion)
    {
        AssetEntry& entry = *replacedVersion.m_entry;
        entry.m_replacementIndex = ++m_replacementCount;
        m_unloads.push_back(&replacedVersion);
        --m_reloadCount;

        // The replaced version may have been the one that closed a cycle. Every retry needs another published reload, so this
        // cannot go on forever.
        for (const auto& [assetId, error] : m_cyclicReloads)
            m_pendingReloads.insert(assetId);

        m_cyclicReloads.clear();
        Logger::LogInfo("Reloaded asset {}", entry.m_assetId);
    }


    void AssetManager::Impl::OnReloadFailed(AssetVersion& version)
    {
        --m_reloadCount;

        // One rebuild can reverse a dependency. Either asset then forms a cycle with the current version of the other one.
        const bool canBreakCycle = m_reloadCount > 0 || !m_pendingReloads.empty();
        if (version.m_hasDependencyCycle && canBreakCycle)
            m_cyclicReloads.insert_or_assign(version.m_entry->m_assetId, std::move(version.m_error));
        else
            Logger::LogError("Failed to reload asset {}", version.m_error);
    }


    void AssetManager::Impl::UpdateHotReload()
    {
        FE_PROFILER_ZONE();

        PollArtifactChanges();
        QueueDependents();
        StartPendingReloads();
        DropCyclicReloads();
    }


    void AssetManager::Impl::PollArtifactChanges()
    {
        FE_PROFILER_ZONE();

        const Path catalog = ArtifactStore::GetCatalogSource();
        if (catalog != m_watchedCatalog)
        {
            // Changes reported for a previous catalog do not refer to assets of the new one.
            m_watchedCatalog = catalog;
            m_changedArtifactFiles.clear();
            m_artifactChangesDropped = false;
            m_artifactWatcher.Reset();
            if (!catalog.empty())
                m_artifactWatcher = DirectoryWatcher::Create(catalog / "artifacts");
        }

        if (!m_artifactWatcher)
            return;

        const uint32_t previousChangeCount = m_changedArtifactFiles.size();
        const bool isComplete = m_artifactWatcher->PollChanges(m_changedArtifactFiles);
        if (!isComplete)
            m_artifactChangesDropped = true;

        if (!isComplete || m_changedArtifactFiles.size() != previousChangeCount)
            m_lastArtifactChangeTicks = Platform::GetTicks();

        if (m_changedArtifactFiles.empty() && !m_artifactChangesDropped)
            return;

        const double secondsSinceChange =
            static_cast<double>(Platform::GetTicks() - m_lastArtifactChangeTicks) * Platform::GetSecondsPerTick();
        if (secondsSinceChange < kArtifactReloadDelaySeconds)
            return;

        QueueChangedAssets();
        m_changedArtifactFiles.clear();
        m_artifactChangesDropped = false;
    }


    void AssetManager::Impl::QueueChangedAssets()
    {
        FE_PROFILER_ZONE();

        festd::vector<Path> changedDataFiles;
        for (const Path& file : m_changedArtifactFiles)
        {
            const AssetID assetId = ArtifactStore::ParseMetaPath(file);
            if (assetId.IsValid())
                m_pendingReloads.insert(assetId);
            else
                changedDataFiles.push_back(file);
        }

        if (m_artifactChangesDropped)
            Logger::LogWarning("Artifact change notifications were dropped, reloading every loaded asset");
        else if (changedDataFiles.empty())
            return;

        // Data files are immutable once published, so a write to one means it was replaced by hand. Only assets that are loaded
        // now read it again; everything else picks up the file when it next loads.
        std::lock_guard lock{ GAssetMutex };
        for (const auto& [assetId, entry] : m_entries)
        {
            if (entry->m_current == nullptr)
                continue;

            if (m_artifactChangesDropped)
            {
                m_pendingReloads.insert(assetId);
                continue;
            }

            for (const ArtifactPayloadRecord& payload : entry->m_current->m_artifact.m_payloads)
            {
                const Path payloadFile = NormalizePath(payload.m_resolvedDataSource.m_filePath);
                if (festd::find_index(changedDataFiles, payloadFile) != kInvalidIndex)
                {
                    m_pendingReloads.insert(assetId);
                    break;
                }
            }
        }
    }


    void AssetManager::Impl::QueueDependents()
    {
        FE_PROFILER_ZONE();

        if (m_handledReplacementCount == m_replacementCount)
            return;

        std::lock_guard lock{ GAssetMutex };
        for (const auto& [assetId, entry] : m_entries)
        {
            // A load that has not reached the streamer yet will use the new objects anyway.
            const AssetVersion* version = entry->m_loading ? entry->m_loading : entry->m_current;
            if (version == nullptr || version->m_streamer == nullptr)
                continue;

            const uint64_t usedReplacementCount = Math::Max(version->m_streamerReplacementCount, m_handledReplacementCount);
            for (const AssetEntry* dependency : version->m_dependencies)
            {
                const bool isReplaced = dependency->m_replacementIndex > usedReplacementCount;
                if (isReplaced && version->m_streamer->ReloadsWithDependency(dependency->m_typeId))
                {
                    m_pendingReloads.insert(assetId);
                    break;
                }
            }
        }

        m_handledReplacementCount = m_replacementCount;
    }


    void AssetManager::Impl::StartPendingReloads()
    {
        FE_PROFILER_ZONE();

        if (m_pendingReloads.empty())
            return;

        festd::inline_vector<AssetID, 8> finishedReloads;
        festd::inline_vector<AssetVersion*, 8> startedVersions;
        {
            std::lock_guard lock{ GAssetMutex };
            for (const AssetID assetId : m_pendingReloads)
            {
                const auto iter = m_entries.find(assetId);
                AssetEntry* entry = iter == m_entries.end() ? nullptr : iter->second;
                if (entry == nullptr || entry->m_state.load(std::memory_order_relaxed) == AssetState::kFailed)
                {
                    finishedReloads.push_back(assetId);
                    continue;
                }

                // A load in progress may have read the previous files, so it is followed by another one.
                if (entry->m_loading)
                    continue;

                // Dependencies reload first, so that the streamer uses their new objects.
                bool isWaiting = false;
                if (entry->m_current)
                {
                    for (const AssetEntry* dependency : entry->m_current->m_dependencies)
                        isWaiting |= IsReloadingLocked(dependency->m_assetId);
                }

                if (isWaiting)
                    continue;

                AssetVersion& version = AddVersionLocked(*entry);
                if (version.m_isReload)
                    ++m_reloadCount;

                startedVersions.push_back(&version);
                finishedReloads.push_back(assetId);
            }
        }

        for (const AssetID assetId : finishedReloads)
            m_pendingReloads.erase(assetId);

        for (AssetVersion* version : startedVersions)
            StartJob(*version);
    }


    void AssetManager::Impl::DropCyclicReloads()
    {
        if (m_cyclicReloads.empty() || m_reloadCount > 0 || !m_pendingReloads.empty())
            return;

        for (const auto& [assetId, error] : m_cyclicReloads)
            Logger::LogError("Failed to reload asset {}", error);

        m_cyclicReloads.clear();
    }


    bool AssetManager::Impl::IsReloadingLocked(const AssetID assetId) const
    {
        if (m_pendingReloads.contains(assetId))
            return true;

        const auto iter = m_entries.find(assetId);
        return iter != m_entries.end() && iter->second->m_loading;
    }
#endif


    void Internal::ReleaseAssetRecord(AssetRecord& record)
    {
        uint32_t refCount = record.m_refCount.load(std::memory_order_relaxed);
        while (refCount > 1)
        {
            if (record.m_refCount.compare_exchange_weak(refCount, refCount - 1, std::memory_order_acq_rel))
                return;
        }

        std::lock_guard lock{ GAssetMutex };
        AssetEntry& entry = static_cast<AssetEntry&>(record);
        if (!entry.m_isOrphaned)
            AssetManager::GImpl->ReleaseLocked(entry);
        else if (entry.m_refCount.fetch_sub(1, std::memory_order_acq_rel) == 1)
            Memory::DefaultDelete(&entry);
    }


    Internal::PinnedObject Internal::PinAssetObject(AssetRecord& record)
    {
#if FE_DEVELOPMENT
        std::lock_guard lock{ GAssetMutex };
        AssetVersion* version = static_cast<AssetEntry&>(record).m_current;
        if (version == nullptr)
            return {};

        version->m_pinCount.fetch_add(1, std::memory_order_relaxed);
        return { version->m_object, &version->m_pinCount };
#else
        return { record.m_object.load(std::memory_order_acquire), nullptr };
#endif
    }


    void AssetManager::Init()
    {
        FE_PROFILER_ZONE();

        std::lock_guard lock{ GAssetMutex };
        FE_Assert(!GImpl);
        GImpl = Memory::DefaultNew<Impl>();
    }


    void AssetManager::Shutdown()
    {
        FE_PROFILER_ZONE();

        FE_Assert(GImpl && Threading::IsMainThread());
        Impl* impl = GImpl;
        impl->Shutdown();
        Memory::DefaultDelete(impl);
    }


    Internal::AssetRecord* AssetManager::AcquireRecord(const AssetID assetId)
    {
        FE_PROFILER_ZONE();

        if (!assetId.IsValid())
            return nullptr;

        Impl* impl = nullptr;
        AssetEntry* entry = nullptr;
        AssetVersion* startedVersion = nullptr;
        {
            std::lock_guard lock{ GAssetMutex };
            impl = GImpl;
            if (impl == nullptr || impl->m_isShuttingDown)
                return CreateOrphanedEntry(assetId);

            entry = &impl->AcquireLocked(assetId, startedVersion);
        }

        // The shutdown waits for the job, so the manager cannot go away before it starts.
        if (startedVersion)
            impl->StartJob(*startedVersion);

        return entry;
    }


    Internal::AssetRecord* AssetManager::FindRecord(const AssetID assetId)
    {
        if (!assetId.IsValid())
            return nullptr;

        std::lock_guard lock{ GAssetMutex };
        if (GImpl == nullptr)
            return nullptr;

        const auto iter = GImpl->m_entries.find(assetId);
        if (iter == GImpl->m_entries.end() || iter->second->m_state.load(std::memory_order_acquire) != AssetState::kReady)
            return nullptr;

        iter->second->m_refCount.fetch_add(1, std::memory_order_relaxed);
        return iter->second;
    }


    void AssetManager::RegisterStreamer(const Rtti::TypeID typeId, Streamer* streamer)
    {
        FE_Assert(GImpl && streamer && Threading::IsMainThread());
        FE_Assert(!GImpl->m_streamers.contains(typeId), "The asset type already has a streamer");

        // One streamer can serve several types.
        GImpl->m_streamers.insert({ typeId, streamer });
        if (festd::find_index(GImpl->m_tickedStreamers, streamer) == kInvalidIndex)
            GImpl->m_tickedStreamers.push_back(streamer);
    }


    Streamer* AssetManager::FindStreamer(const Rtti::TypeID typeId)
    {
        FE_Assert(GImpl && Threading::IsMainThread());
        const auto iter = GImpl->m_streamers.find(typeId);
        return iter == GImpl->m_streamers.end() ? nullptr : iter->second;
    }


    void AssetManager::Tick()
    {
        FE_PROFILER_ZONE();

        FE_Assert(GImpl && Threading::IsMainThread());
        for (Streamer* streamer : GImpl->m_tickedStreamers)
            streamer->Tick();

        GImpl->Tick();
    }


#if FE_DEVELOPMENT
    void AssetManager::ReloadAsset(const AssetID assetId)
    {
        FE_Assert(GImpl && Threading::IsMainThread());
        GImpl->m_pendingReloads.insert(assetId);
    }


    void AssetManager::SetLoadBarrierForTests(WaitGroup* entered, WaitGroup* resume)
    {
        std::lock_guard lock{ GAssetMutex };
        GImpl->m_loadBarrierEntered = entered;
        GImpl->m_loadBarrierResume = resume;
    }


    uint32_t AssetManager::GetLoadCountForTests(const AssetID assetId)
    {
        std::lock_guard lock{ GAssetMutex };
        const auto iter = GImpl->m_loadCounts.find(assetId);
        return iter == GImpl->m_loadCounts.end() ? 0 : iter->second;
    }


    uint32_t AssetManager::GetAssetCountForTests()
    {
        std::lock_guard lock{ GAssetMutex };
        return GImpl->m_entryCount;
    }
#endif
} // namespace FE::IO
