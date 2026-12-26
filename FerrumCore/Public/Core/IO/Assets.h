#pragma once
#include <Core/IO/BaseIO.h>
#include <Core/RTTI/RTTI.h>
#include <Core/RTTI/Shape.h>
#include <Core/Serialization/Serialization.h>

namespace FE::IO
{
    //! @brief The state of a loaded asset.
    enum class AssetState : uint8_t
    {
        //! The files of the asset or of its hard dependencies are being read or finalized.
        kLoading,

        //! The asset and all of its hard dependencies can be used.
        kReady,

        //! The asset could not be loaded. Loading it again retries once every pointer to the failed asset is released.
        kFailed,
    };


    namespace Internal
    {
        //! @brief The part of a loaded asset that asset pointers read without locks. Owned by AssetManager.
        struct AssetRecord
        {
            AssetID m_assetId;

            //! Type of the object. Set before the object is published and never changes.
            Rtti::TypeID m_typeId;

            std::atomic<const void*> m_object = nullptr;
            std::atomic<uint32_t> m_refCount = 0;
            std::atomic<uint32_t> m_version = 0;
            std::atomic<AssetState> m_state = AssetState::kLoading;

            //! Set before the state changes to kFailed.
            festd::string m_error;
        };


        //! @brief Release a reference. The final one makes AssetManager::Tick unload the asset.
        void ReleaseAssetRecord(AssetRecord& record);


        struct PinnedObject final
        {
            const void* m_object = nullptr;

            //! Null when objects are never replaced, because hot reload is disabled.
            std::atomic<uint32_t>* m_pinCount = nullptr;
        };


        //! @brief Get the current object of an asset, or null, and count a pin that keeps hot reload from unloading it.
        [[nodiscard]] PinnedObject PinAssetObject(AssetRecord& record);


        //! @brief Reference counting and queries shared by typed and untyped asset pointers.
        struct AssetBase
        {
            //! @brief True when the pointer refers to an asset, whether or not it is loaded.
            [[nodiscard]] bool IsValid() const
            {
                return m_record != nullptr;
            }

            [[nodiscard]] AssetID GetAssetID() const
            {
                return m_record ? m_record->m_assetId : AssetID::kNull;
            }

            //! @brief Number of times the asset was published; increases when hot reload replaces the object.
            [[nodiscard]] uint32_t GetVersion() const
            {
                return m_record ? m_record->m_version.load(std::memory_order_acquire) : 0;
            }

            //! @brief Release the asset and make the pointer empty.
            void Reset()
            {
                if (AssetRecord* record = std::exchange(m_record, nullptr))
                    ReleaseAssetRecord(*record);
            }

            //! @brief True when both pointers refer to the same asset or both are empty.
            friend bool operator==(const AssetBase& lhs, const AssetBase& rhs)
            {
                return lhs.m_record == rhs.m_record;
            }

        protected:
            AssetBase() = default;

            //! Takes over a reference that was already counted.
            explicit AssetBase(AssetRecord* record)
                : m_record(record)
            {
            }

            ~AssetBase()
            {
                Reset();
            }

            AssetBase(const AssetBase& other)
                : m_record(other.m_record)
            {
                if (m_record)
                    m_record->m_refCount.fetch_add(1, std::memory_order_relaxed);
            }

            AssetBase(AssetBase&& other) noexcept
                : m_record(std::exchange(other.m_record, nullptr))
            {
            }

            AssetBase& operator=(const AssetBase& other)
            {
                AssetBase copy(other);
                std::swap(m_record, copy.m_record);
                return *this;
            }

            AssetBase& operator=(AssetBase&& other) noexcept
            {
                if (this != &other)
                {
                    Reset();
                    m_record = std::exchange(other.m_record, nullptr);
                }

                return *this;
            }

            [[nodiscard]] const void* FindObject(Rtti::TypeID expectedTypeId) const;
            [[nodiscard]] AssetState GetState(Rtti::TypeID expectedTypeId) const;
            [[nodiscard]] festd::string_view GetError(Rtti::TypeID expectedTypeId) const;

            AssetRecord* m_record = nullptr;
        };
    } // namespace Internal


    template<class T>
    struct AssetPin;


    //! @brief Reference-counted pointer that keeps an asset and its hard dependencies loaded.
    //!
    //! Get returns the current object, or null until the asset is ready. AssetManager::Tick can replace the object when hot reload
    //! is enabled, and destroys the previous one. So get the object again after every tick, and do not use it on threads that
    //! run during Tick. AssetPin allows both.
    //!
    //! Pointers may outlive the AssetManager; they report kFailed after its shutdown.
    template<class T>
    struct Asset final : public Internal::AssetBase
    {
        Asset() = default;

        //! @brief True when the asset is ready, same as Get() != nullptr.
        [[nodiscard]] explicit operator bool() const
        {
            return Get() != nullptr;
        }

        //! @brief Get the current object of the asset or nullptr if it is not ready.
        [[nodiscard]] const T* Get() const
        {
            return static_cast<const T*>(FindObject(Rtti::GetTypeID<T>()));
        }

        [[nodiscard]] const T* operator->() const
        {
            const T* object = Get();
            FE_AssertDebug(object);
            return object;
        }

        //! @brief Get the loading state; empty pointers and assets of a type other than T report kFailed.
        [[nodiscard]] AssetState GetState() const
        {
            return AssetBase::GetState(Rtti::GetTypeID<T>());
        }

        //! @brief Get the reason for kFailed, starting with the path of asset IDs to the dependency that failed.
        [[nodiscard]] festd::string_view GetError() const
        {
            return AssetBase::GetError(Rtti::GetTypeID<T>());
        }

    private:
        friend struct AssetManager;
        friend struct AssetPin<T>;

        using AssetBase::AssetBase;
    };


    //! @brief Keeps using one object of an asset, even if hot reload replaces it.
    //!
    //! The object, the runtime state that a Streamer added to it and its hard dependencies stay loaded until the pin is
    //! released, and can be used from any thread. Replaced objects occupy memory, so pins are meant for work that ends, such as
    //! a job or an operation that takes several frames. They must be released before AssetManager::Shutdown.
    template<class T>
    struct AssetPin final
    {
        AssetPin() = default;

        //! @brief Pin the current object. The pin is empty if the asset is not ready.
        explicit AssetPin(Asset<T> asset)
            : m_asset(std::move(asset))
        {
            if (m_asset)
                m_pinned = Internal::PinAssetObject(*m_asset.m_record);
        }

        ~AssetPin()
        {
            Reset();
        }

        AssetPin(const AssetPin&) = delete;
        AssetPin& operator=(const AssetPin&) = delete;

        AssetPin(AssetPin&& other) noexcept
            : m_asset(std::move(other.m_asset))
            , m_pinned(std::exchange(other.m_pinned, {}))
        {
        }

        AssetPin& operator=(AssetPin&& other) noexcept
        {
            if (this != &other)
            {
                Reset();
                m_asset = std::move(other.m_asset);
                m_pinned = std::exchange(other.m_pinned, {});
            }

            return *this;
        }

        //! @brief Release the object and make the pin empty.
        void Reset()
        {
            const Internal::PinnedObject pinned = std::exchange(m_pinned, {});
            if (pinned.m_pinCount)
                pinned.m_pinCount->fetch_sub(1, std::memory_order_release);

            m_asset.Reset();
        }

        [[nodiscard]] explicit operator bool() const
        {
            return Get() != nullptr;
        }

        //! @brief Get the pinned object or nullptr if the pin is empty.
        [[nodiscard]] const T* Get() const
        {
            return static_cast<const T*>(m_pinned.m_object);
        }

        [[nodiscard]] const T* operator->() const
        {
            FE_AssertDebug(m_pinned.m_object);
            return Get();
        }

    private:
        Asset<T> m_asset;
        Internal::PinnedObject m_pinned;
    };


    //! @brief Same as Asset<T> for code that knows the asset type only at runtime.
    struct AnyAsset final : public Internal::AssetBase
    {
        AnyAsset() = default;

        template<class T>
        AnyAsset(Asset<T> other)
            : AssetBase(std::move(other))
            , m_expectedTypeId(Rtti::GetTypeID<T>())
        {
        }

        //! @brief Get the state of the asset.
        [[nodiscard]] AssetState GetState() const
        {
            return AssetBase::GetState(m_expectedTypeId);
        }

        //! @brief Get the description of the error if the asset failed to load.
        [[nodiscard]] festd::string_view GetError() const
        {
            return AssetBase::GetError(m_expectedTypeId);
        }

        //! @brief Get the type the asset must have. Null only if nothing was ever assigned.
        [[nodiscard]] Rtti::TypeID GetExpectedTypeID() const
        {
            return m_expectedTypeId;
        }

    private:
        friend struct AssetManager;

        AnyAsset(Internal::AssetRecord* record, const Rtti::TypeID expectedTypeId)
            : AssetBase(record)
            , m_expectedTypeId(expectedTypeId)
        {
        }

        Rtti::TypeID m_expectedTypeId = Rtti::TypeID::kNull;
    };


    //! @brief Loading semantics attached to a serialized asset dependency.
    enum class DependencyKind : uint32_t
    {
        //! The dependency is loaded before the asset that refers to it and stays loaded with it. Must not form cycles.
        kHard,

        //! The reference is recorded without loading the target.
        kSoft,
    };


    //! @brief Serializable logical asset reference whose dependency behavior is encoded by TKind.
    //!
    //! The link stores identity only and never keeps an asset loaded; see AssetManager::Load and AssetManager::Find.
    template<class T, DependencyKind TKind = DependencyKind::kHard>
    struct Link final
    {
        Link() = default;

        explicit Link(const AssetID id)
            : m_id(id)
        {
        }

        //! Dependency semantics available to serialization and loading code at compile time.
        static constexpr DependencyKind kKind = TKind;

        //! @brief Get the persistent logical asset identity.
        [[nodiscard]] AssetID GetAssetID() const
        {
            return m_id;
        }

#if FE_DEVELOPMENT
        //! @brief Change the logical target.
        void SetAssetID(const AssetID id)
        {
            m_id = id;
        }
#endif

    private:
        friend struct Serialization::Serializer<Link<T, TKind>>;
        friend struct Rtti::Shape<Link<T, TKind>>;

        //! Serialized logical identity; never contains a physical path or artifact location.
        AssetID m_id = AssetID::kNull;
    };
} // namespace FE::IO


namespace FE::Serialization
{
    //! Asset links serialize only their logical ID.
    template<class T, IO::DependencyKind TKind>
    struct Serializer<IO::Link<T, TKind>>
    {
        //! @brief Write a value.
        //!
        //! @return The result code of the context.
        static ResultCode Serialize(SerializationContext& context, const IO::Link<T, TKind>& value)
        {
            return SerializeValue(context, value.m_id);
        }

        //! @brief Read a value.
        //!
        //! @return The result code of the context.
        static ResultCode Deserialize(DeserializationContext& context, IO::Link<T, TKind>& value)
        {
            return DeserializeValue(context, value.m_id);
        }

        //! @brief Get the hash that changes with the serialized structure of the type.
        static uint64_t GetSchemaHash()
        {
            return Serialization::GetSchemaHash<IO::AssetID>();
        }

        //! @brief Get the version of the type.
        static uint32_t GetVersion()
        {
            return 0;
        }
    };
} // namespace FE::Serialization


namespace FE::IO
{
    //! @brief Type attribute of values that refer to an asset, such as Link; see IO::VisitAssetReferences.
    struct AssetReference final : public Rtti::MetaAttributeBase
    {
        constexpr AssetReference(const Rtti::TypeReference assetType, const DependencyKind kind)
            : m_assetType(assetType)
            , m_kind(kind)
        {
        }

        //! Expected asset type.
        Rtti::TypeReference m_assetType;
        DependencyKind m_kind;
    };


    namespace Internal
    {
        //! Asset references are UUID handles carrying an AssetReference attribute.
        template<class T, DependencyKind TKind>
        struct AssetReferenceShape final
        {
            static constexpr AssetReference kReference{ Rtti::TypeReference::Of<T>(), TKind };
            static constexpr auto kAttributes = Rtti::DescribeAttributes(kReference);

            static void Bind(Rtti::Type& type, const Rtti::HandleShape& shape)
            {
                type.SetShape(shape);
                type.m_attributes = kAttributes;
            }
        };
    } // namespace Internal
} // namespace FE::IO


namespace FE::Rtti
{
    template<class T, IO::DependencyKind TKind>
    struct Shape<IO::Link<T, TKind>>
    {
        //! @brief Set the shape of the reflected type.
        static void Bind(Type& type)
        {
            static constexpr HandleShape kShape{
                .m_get =
                    [](const void* value) {
                        return static_cast<const IO::Link<T, TKind>*>(value)->m_id;
                    },
                .m_set =
                    [](void* value, const Uuid uuid) {
                        static_cast<IO::Link<T, TKind>*>(value)->m_id = uuid;
                    },
            };
            IO::Internal::AssetReferenceShape<T, TKind>::Bind(type, kShape);
        }
    };
} // namespace FE::Rtti
