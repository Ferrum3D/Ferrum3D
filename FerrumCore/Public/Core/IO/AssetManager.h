#pragma once
#include <Core/IO/Assets.h>
#include <Core/Jobs/Base.h>

namespace FE::IO
{
    struct ArtifactRecord;

    enum class AssetFinalizeResult : uint8_t
    {
        kSucceeded,
        kPending,
        kFailed,
    };


    //! @brief How a published asset reacts when a hard dependency publishes a new generation during hot reload.
    enum class DependencyReloadPolicy : uint8_t
    {
        //! The asset reads the dependency through its handle each time and sees the new generation by itself.
        kNone,

        //! Streamer::OnDependencyReplaced updates the published asset in place.
        kNotify,

        //! The asset is reloaded after the dependency, so that it finalizes against the new generation.
        kReload,
    };


    //! @brief Type-specific publication/finalization hook for decoded asset candidates.
    //!
    //! Hooks execute from AssetManager::Tick on the main thread. Pending work is polled on later ticks, and failure prevents
    //! publication of the candidate.
    struct Streamer
    {
        virtual ~Streamer() = default;

        //! @brief Start or perform type-specific finalization for a deserialized candidate.
        //!
        //! The artifact is immutable and belongs to this generation of the asset. It stays valid until CancelFinalize or
        //! OnAssetDestroyed returns for the candidate, so streamers may keep a reference to it. A reload finalizes the next
        //! generation with its own artifact while this one may still be in use.
        virtual AssetFinalizeResult FinalizeAssetLoading(AssetSlot& assetSlot, const ArtifactRecord& artifact,
                                                         void* candidate) = 0;

        //! @brief Poll whether previously started asynchronous finalization has completed.
        virtual AssetFinalizeResult PollFinalize(AssetSlot& assetSlot, void* candidate) = 0;

        //! @brief Synchronously cancel pending finalization and release every asynchronous use of candidate before returning.
        virtual void CancelFinalize(AssetSlot& assetSlot, void* candidate) = 0;

        //! @brief Advance residency requests and type-specific asynchronous work once per AssetManager tick.
        virtual void Tick() {}

        //! @brief True while background I/O or subsystem work still references a published or retiring asset.
        virtual bool HasRunningOperations(const AssetSlot&, const void*) const
        {
            return false;
        }

        //! @brief Release streamer bookkeeping immediately before the asset object is destroyed.
        virtual void OnAssetDestroyed(AssetSlot&, void*) {}

        //! @brief Synchronously stop every operation referencing asset. Used while AssetManager shuts down.
        virtual void CancelAssetOperations(AssetSlot&, void*) {}

        //! @brief True when finalization needs dependencies to be published before it can start.
        virtual bool RequiresFinalizedDependencies() const
        {
            return false;
        }

        //! @brief Choose how assets of this type react to a replaced hard dependency of the given type.
        virtual DependencyReloadPolicy GetDependencyReloadPolicy(Rtti::TypeID) const
        {
            return DependencyReloadPolicy::kNone;
        }

        //! @brief Update a published asset after a hard dependency published a new generation. Called for kNotify only.
        virtual void OnDependencyReplaced(AssetSlot&, void*, AssetSlot&) {}
    };


    //! @brief No-op finalizer used by asset types that need no specialized publication work.
    struct DefaultStreamer final : public Streamer
    {
        AssetFinalizeResult FinalizeAssetLoading(AssetSlot& assetSlot, const ArtifactRecord& artifact, void* candidate) override;
        AssetFinalizeResult PollFinalize(AssetSlot& assetSlot, void* candidate) override;
        void CancelFinalize(AssetSlot& assetSlot, void* candidate) override;
    };


    //! @brief Process-wide coordinator for stable slots, shared load operations, and residency acquisitions.
    //!
    //! LoadAsset is thread-safe and starts asynchronous wavefront metadata discovery. Per-asset operations are coalesced globally,
    //! while every returned AssetRequest owns an independent deduplicated residency contribution for its hard closure. Tick is
    //! advances type finalization and opens publication gates for usable groups.
    struct AssetManager final
    {
        //! @brief Initialize process-wide manager state before issuing requests.
        static void Init();

        //! @brief Drain dispatched work and completions, invalidate requests, and release manager-owned generation storage.
        //!
        //! Stable slots remain allocated until non-owning handles that survived shutdown are released. Concrete AssetRead pins
        //! must be released before shutdown.
        static void Shutdown();

        //! @brief Acquire a root asset and asynchronously load its transitive hard-dependency closure.
        [[nodiscard]] static AssetRequest LoadAsset(AssetID assetId);

        //! @brief Acquire a root with a runtime type constraint, validated during metadata discovery.
        [[nodiscard]] static AssetRequest LoadAsset(AssetID assetId, Rtti::TypeID expectedTypeId);

#if FE_DEVELOPMENT
        //! @brief Explicitly build and publish a fresh acyclic generation while preserving the usable current generation on failure.
        //!
        //! The asset must already have a published generation, and must not be part of a reference cycle. An invalid request is
        //! returned when those preconditions are not met. Dependents are not affected; see Tick for automatic reloads.
        [[nodiscard]] static AssetRequest ReloadAsset(AssetID assetId);
#endif

        //! @brief Find the stable slot reserved for an asset, or null if the asset has never participated in a request.
        [[nodiscard]] static AssetSlot* FindAssetSlot(AssetID assetId);

        //! @brief Register a non-owning type-specific finalizer. Registration must remain valid until unregistered or Shutdown.
        static void RegisterStreamer(Rtti::TypeID typeId, Streamer* streamer);

        //! @brief Borrow a registered type-specific streamer at a main-thread boundary; return null when none is registered.
        [[nodiscard]] static Streamer* FindStreamer(Rtti::TypeID typeId);

        //! @brief Remove a matching type-specific streamer before its lifetime ends.
        static void UnregisterStreamer(Rtti::TypeID typeId, Streamer* streamer);

        //! @brief Typed-link convenience overload; the link's runtime handle does not contribute residency.
        template<class T, DependencyKind TKind = DependencyKind::kHard>
        [[nodiscard]] static AssetRequest LoadAsset(const Link<T, TKind>& link)
        {
            return LoadAsset(link.GetAssetID(), Rtti::GetTypeID<T>());
        }

        //! @brief Execute main-thread finalization and publication work.
        //!
        //! In development builds this also watches the catalog's artifacts directory. A replaced metadata file, or a replaced
        //! data file used by a published generation, reloads that asset; dependents then follow their streamer's
        //! DependencyReloadPolicy.
        static void Tick();

        //! @brief Tick on the main thread until every valid request completes, e.g. for assets that startup cannot go on
        //! without.
        //!
        //! Between ticks the thread sleeps until a background load has work for Tick; it polls only while a streamer finalizes
        //! asynchronously, such as a GPU upload.
        static void TickUntilCompleted(festd::span<const AssetRequest> requests);

#if FE_DEVELOPMENT
        //! @brief Install deterministic discovery barriers for tests; both groups are retained until replaced or cleared.
        //!
        //! A metadata job signals entered immediately before waiting on resume. Null groups disable the corresponding action.
        static void SetDiscoveryBarrierForTests(WaitGroup* entered, WaitGroup* resume);

        //! @brief Return how many physical metadata reads were started for an asset in the current manager lifetime.
        [[nodiscard]] static uint32_t GetMetadataReadCountForTests(AssetID assetId);

        //! @brief True after a zero-demand published generation has been detached and awaits outstanding read holds.
        [[nodiscard]] static bool IsRetiringForTests(AssetID assetId);

        //! @brief Number of concrete generations destroyed through the main-thread retirement path.
        [[nodiscard]] static uint32_t GetRetiredGenerationCountForTests();
#endif

    private:
        friend struct AssetRequest;
        friend const void* Internal::AcquireAssetGeneration(AssetSlot* slot, void*& generationToken);

        //! Increment the public-copy count of an opaque acquisition record.
        static void AddRequestRef(Internal::AssetAcquisition* acquisition);

        //! Release a public copy and, on the final copy, its recorded residency membership.
        static void ReleaseRequest(Internal::AssetAcquisition* acquisition);

        //! Transition a pending acquisition to canceled without canceling work shared by other acquisitions.
        static void CancelRequest(Internal::AssetAcquisition* acquisition);

        struct Impl;
        static Impl* GImpl;
    };
} // namespace FE::IO
