#pragma once
#include <Core/IO/Assets.h>
#include <Core/Jobs/Base.h>

namespace FE::IO
{
    struct ArtifactRecord;

    //! @brief The state of an operation of a Streamer.
    enum class AssetLoadStatus : uint8_t
    {
        kSucceeded, //!< The asset is ready.
        kPending,   //!< The work continues in background.
        kFailed,    //!< The asset can't be used.
    };


    //! @brief Specifies if a Streamer is allowed to postpone unloading of an asset.
    enum class AssetUnloadMode : uint8_t
    {
        //! Background work that uses the asset may finish first; the streamer is asked again every tick until it is done.
        kDeferred,

        //! The asset manager is shutting down. Background work must be stopped before returning.
        kImmediate,
    };


    //! @brief Adds runtime state, such as GPU resources, to loaded assets of a type.
    //!
    //! The asset manager calls streamers on the main thread, from Tick and Shutdown. An asset stays with the streamer that
    //! began loading it.
    struct Streamer
    {
        virtual ~Streamer() = default;

        //! @brief Start creating the runtime state of a deserialized asset whose hard dependencies are ready.
        //!
        //! Hot reload loads the new object of an asset while the current one is still in use. The artifact and the object stay
        //! valid until Unload succeeds for them, so streamers may keep pointers to both.
        virtual AssetLoadStatus BeginLoad(const ArtifactRecord& artifact, void* asset) = 0;

        //! @brief Continue loading after BeginLoad or an earlier PollLoad returned kPending. Called once per tick.
        virtual AssetLoadStatus PollLoad([[maybe_unused]] void* asset)
        {
            return AssetLoadStatus::kSucceeded;
        }

        //! @brief Release everything the streamer added to or remembers about an asset that began loading, even if that failed.
        //!
        //! The hard dependencies of the asset are still loaded.
        //!
        //! @return False to be called again on the next tick, only allowed with AssetUnloadMode::kDeferred.
        virtual bool Unload([[maybe_unused]] const ArtifactRecord& artifact, [[maybe_unused]] void* asset,
                            [[maybe_unused]] AssetUnloadMode mode)
        {
            return true;
        }

        //! @brief Advance asynchronous work, once per AssetManager tick.
        virtual void Tick() {}

        //! @brief True if hot reload of a hard dependency must also reload the assets of this streamer that use it.
        //!
        //! Not needed for assets that look at the current object of the dependency every time they use it.
        [[nodiscard]] virtual bool ReloadsWithDependency([[maybe_unused]] const Rtti::TypeID dependencyTypeId) const
        {
            return false;
        }
    };


    //! @brief Loads assets from the catalog of ArtifactStore and shares them between everyone who needs them.
    //!
    //! Files are read and deserialized by background jobs. Tick then publishes each asset after its hard dependencies, and
    //! unloads assets once nobody points to them. Load, Find, AssetPin and releasing asset pointers are thread-safe; everything
    //! else is for the main thread.
    struct AssetManager final
    {
        //! @brief Initialize the asset manager. Call it before loading assets.
        static void Init();

        //! @brief Cancel loading and unload every asset, including the ones that are still referenced.
        //!
        //! Other threads may still load assets, which fails from now on, and release pointers. They must not use the objects of
        //! assets anymore, and every AssetPin has to be released.
        static void Shutdown();

        //! @brief Start loading an asset, or share it if it is already loaded or loading.
        //!
        //! Releasing the last pointer cancels loading. A null ID returns an empty pointer.
        template<class T>
        [[nodiscard]] static Asset<T> Load(const AssetID assetId)
        {
            return Asset<T>(AcquireRecord(assetId));
        }

        template<class T, DependencyKind TKind>
        [[nodiscard]] static Asset<T> Load(const Link<T, TKind>& link)
        {
            return Load<T>(link.GetAssetID());
        }

        //! @brief Load an asset of a type known only at runtime. The type must be valid.
        [[nodiscard]] static AnyAsset Load(const AssetID assetId, const Rtti::TypeID expectedTypeId)
        {
            FE_Assert(expectedTypeId.IsValid(), "The expected asset type is required");
            return AnyAsset(AcquireRecord(assetId), expectedTypeId);
        }

        //! @brief Get an asset that is ready, or an empty pointer. Never starts loading.
        template<class T>
        [[nodiscard]] static Asset<T> Find(const AssetID assetId)
        {
            return Asset<T>(FindRecord(assetId));
        }

        template<class T, DependencyKind TKind>
        [[nodiscard]] static Asset<T> Find(const Link<T, TKind>& link)
        {
            return Find<T>(link.GetAssetID());
        }

        //! @brief Register the streamer of an asset type, which cannot be changed later. It must stay alive until Shutdown.
        static void RegisterStreamer(Rtti::TypeID typeId, Streamer* streamer);

        //! @brief Get the streamer of an asset type, or null.
        [[nodiscard]] static Streamer* FindStreamer(Rtti::TypeID typeId);

        //! @brief Publish loaded assets and unload unused ones.
        //!
        //! Development builds also reload the assets whose files changed in the catalog, and their dependents if
        //! Streamer::ReloadsWithDependency asks for it. A failed reload keeps the current object.
        static void Tick();

#if FE_DEVELOPMENT
        //! @brief Load a new object for an asset that is loaded or loading. Does nothing for other assets.
        static void ReloadAsset(AssetID assetId);

        //! @brief Make loading jobs signal entered, then wait for resume before they read files. Null disables either.
        static void SetLoadBarrierForTests(WaitGroup* entered, WaitGroup* resume);

        //! @brief Get how many times the files of an asset were loaded since Init.
        [[nodiscard]] static uint32_t GetLoadCountForTests(AssetID assetId);

        //! @brief Get the number of assets that are loading, loaded, failed or being unloaded.
        [[nodiscard]] static uint32_t GetAssetCountForTests();
#endif

    private:
        friend void Internal::ReleaseAssetRecord(Internal::AssetRecord& record);

        //! Both return a counted reference.
        [[nodiscard]] static Internal::AssetRecord* AcquireRecord(AssetID assetId);
        [[nodiscard]] static Internal::AssetRecord* FindRecord(AssetID assetId);

        struct Impl;
        static Impl* GImpl;
    };
} // namespace FE::IO
