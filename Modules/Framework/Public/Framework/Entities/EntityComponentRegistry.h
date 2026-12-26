#pragma once
#include <Core/IO/AssetManager.h>
#include <Core/Threading/SpinLock.h>
#include <Framework/Entities/Base.h>
#include <festd/vector.h>
#include <mutex>

namespace FE::Framework
{
    //! @brief Lifecycle access to the entity and its owning world services.
    struct ComponentContext
    {
        //! @brief Entity currently undergoing the lifecycle operation.
        Entity& m_entity;
        EntityWorld& m_world;
    };


    //! @brief Loading-hook context used to contribute asynchronous hard dependencies.
    struct ComponentLoadingContext : ComponentContext
    {
        //! @brief Keep an asset loaded for the component until it is unloaded; the component is not ready before the asset.
        //! Repeated calls for the same asset are allowed, and null IDs are ignored.
        void Require(IO::AssetID id, Rtti::TypeID expectedType) const;
    };


    //! @brief Storage policy selected before any instances of the component are created.
    struct ComponentPolicy final
    {
        //! @brief Exclude runtime-only state from authored component records.
        bool m_transient = false;
    };


    //! @brief World-owned stable metadata connecting RTTI operations and optional paired lifecycle hooks.
    struct EntityComponentInfo final
    {
        //! @brief Prepare initialization or activation without blocking.
        using Stage = LifecycleResult (*)(void*, ComponentContext&);
        //! @brief Undo the corresponding initialized or activated state.
        using Undo = void (*)(void*, ComponentContext&);

        const Rtti::Type* m_type = nullptr;
        ComponentPolicy m_policy;

        //! @brief Loading hook that may contribute asset dependencies and remain pending.
        using Load = LifecycleResult (*)(void*, ComponentLoadingContext&);
        //! @brief Undo hook paired with Load.
        using Unload = void (*)(void*, ComponentLoadingContext&);

        //! @brief Optional asynchronous loading adapter.
        Load m_load = nullptr;
        //! @brief Release state acquired by the loading adapter.
        Unload m_unload = nullptr;

        //! @brief Prepare this component's runtime state after required assets are ready; sibling hook order is unspecified.
        Stage m_init = nullptr;
        //! @brief Undo initialization; component hook order is unspecified.
        Undo m_shutdown = nullptr;
        //! @brief Prepare publication; failure leaves the subtree unpublished.
        Stage m_activate = nullptr;
        //! @brief Undo activation before unloading or destruction.
        Undo m_deactivate = nullptr;

        //! @brief Transient default-constructed columns added to authored layouts.
        festd::vector<Rtti::TypeID> m_runtimeCompanions;
    };


    namespace Internal
    {
        //! @brief Fill the type and paired lifecycle hooks of a component; the policy is left to the caller.
        template<class T>
        void DescribeComponent(EntityComponentInfo& entry)
        {
            const Rtti::Type& type = Rtti::GetType<T>();
            FE_Assert(type.m_moveConstructor && type.m_destructor,
                      "Chunk components require RTTI move construction and destruction");

            constexpr bool hasLoad = requires(T& component, ComponentLoadingContext& context) {
                { component.Load(context) } -> std::same_as<LifecycleResult>;
            };
            constexpr bool hasUnload = requires(T& component, ComponentLoadingContext& context) {
                { component.Unload(context) } -> std::same_as<void>;
            };
            constexpr bool hasInit = requires(T& component, ComponentContext& context) {
                { component.Init(context) } -> std::same_as<LifecycleResult>;
            };
            constexpr bool hasShutdown = requires(T& component, ComponentContext& context) {
                { component.Shutdown(context) } -> std::same_as<void>;
            };
            constexpr bool hasActivate = requires(T& component, ComponentContext& context) {
                { component.Activate(context) } -> std::same_as<LifecycleResult>;
            };
            constexpr bool hasDeactivate = requires(T& component, ComponentContext& context) {
                { component.Deactivate(context) } -> std::same_as<void>;
            };

            static_assert(hasLoad == hasUnload, "Load/Unload must be paired and use ComponentLoadingContext");
            static_assert(hasInit == hasShutdown, "Init/Shutdown must be paired and use ComponentContext");
            static_assert(hasActivate == hasDeactivate, "Activate/Deactivate must be paired and use ComponentContext");
            // A named but unsupported hook is an error, rather than a silently ignored lifecycle method.
            static_assert(!requires { &T::Load; } || hasLoad, "Load must return LifecycleResult");
            static_assert(!requires { &T::Unload; } || hasUnload, "Unload must return void");
            static_assert(!requires { &T::Init; } || hasInit, "Init must return LifecycleResult");
            static_assert(!requires { &T::Shutdown; } || hasShutdown, "Shutdown must return void");
            static_assert(!requires { &T::Activate; } || hasActivate, "Activate must return LifecycleResult");
            static_assert(!requires { &T::Deactivate; } || hasDeactivate, "Deactivate must return void");

            entry.m_type = &type;

            if constexpr (hasLoad)
            {
                entry.m_load = [](void* component, ComponentLoadingContext& context) {
                    return static_cast<T*>(component)->Load(context);
                };
                entry.m_unload = [](void* component, ComponentLoadingContext& context) {
                    static_cast<T*>(component)->Unload(context);
                };
            }

            if constexpr (hasInit)
            {
                entry.m_init = [](void* component, ComponentContext& context) {
                    return static_cast<T*>(component)->Init(context);
                };
                entry.m_shutdown = [](void* component, ComponentContext& context) {
                    static_cast<T*>(component)->Shutdown(context);
                };
            }

            if constexpr (hasActivate)
            {
                entry.m_activate = [](void* component, ComponentContext& context) {
                    return static_cast<T*>(component)->Activate(context);
                };
                entry.m_deactivate = [](void* component, ComponentContext& context) {
                    static_cast<T*>(component)->Deactivate(context);
                };
            }
        }
    } // namespace Internal


    //! @brief Component bound to its reflected type; every new registry registers the types that carry it.
    struct ComponentDescriptor final : public Rtti::MetaAttributeBase
    {
        using Describe = void (*)(EntityComponentInfo&);

        Describe m_describe = nullptr;
        ComponentPolicy m_policy;
        //! @brief Authored component that this runtime state accompanies; invalid for other components.
        Rtti::TypeReference m_companionOf;
    };


    //! @brief Reflection attribute that registers a type as a component in every entity world.
    //!
    //! For example, `struct FE_META(Framework::Component()) HealthComponent final`.
    struct Component final : public Rtti::MetaAttributeBase
    {
        constexpr Component() = default;

        //! @brief Runtime-only state excluded from authored component records.
        [[nodiscard]] static constexpr Component Transient()
        {
            Component result;
            result.m_policy.m_transient = true;
            return result;
        }

        //! @brief Transient default-constructed state added to every entity that has TAuthored.
        template<class TAuthored>
        [[nodiscard]] static constexpr Component RuntimeCompanionOf()
        {
            Component result = Transient();
            result.m_companionOf = Rtti::TypeReference::Of<TAuthored>();
            return result;
        }

        //! @brief Capture the hooks of the reflected type; called by generated reflection through Rtti::BindAttributes.
        template<class T>
        [[nodiscard]] constexpr ComponentDescriptor Bind() const
        {
            ComponentDescriptor descriptor;
            descriptor.m_describe = &Internal::DescribeComponent<T>;
            descriptor.m_policy = m_policy;
            descriptor.m_companionOf = m_companionOf;
            return descriptor;
        }

        ComponentPolicy m_policy;
        Rtti::TypeReference m_companionOf;
    };


    //! @brief World-owned component registry; construction, relocation, and serialization use RTTI.
    struct EntityComponentRegistry final
    {
        ~EntityComponentRegistry();
        //! @brief Register every reflected type marked with the Component attribute.
        EntityComponentRegistry();
        EntityComponentRegistry(const EntityComponentRegistry&) = delete;
        EntityComponentRegistry& operator=(const EntityComponentRegistry&) = delete;

        //! @brief Return stable registered metadata or null; registration and lookup are synchronized.
        [[nodiscard]] const EntityComponentInfo* Find(Rtti::TypeID id) const;

        //! @brief Attach a registered transient default-constructible companion to an authored component layout.
        template<class Authored, class Runtime>
        void AddRuntimeCompanion()
        {
            std::lock_guard lock{ m_lock };

            auto* authored = const_cast<EntityComponentInfo*>(FindUnlocked(Rtti::GetTypeID<Authored>()));
            const auto* runtime = FindUnlocked(Rtti::GetTypeID<Runtime>());
            FE_Assert(authored && runtime && runtime->m_policy.m_transient && runtime->m_type->m_defaultConstructor);
            if (festd::find(authored->m_runtimeCompanions, Rtti::GetTypeID<Runtime>()) == authored->m_runtimeCompanions.end())
                authored->m_runtimeCompanions.push_back(Rtti::GetTypeID<Runtime>());
        }

        //! @brief Register reflected relocation and paired lifecycle hooks; repeated registration preserves the original policy.
        //!
        //! Types marked with the Component attribute are already registered when the registry is created.
        template<class T>
        bool Register(ComponentPolicy policy = {})
        {
            std::lock_guard lock{ m_lock };

            if (FindUnlocked(Rtti::GetTypeID<T>()))
                return true;

            auto* entry = Memory::DefaultNew<EntityComponentInfo>();
            Internal::DescribeComponent<T>(*entry);
            entry->m_policy = policy;
            m_entries.push_back(entry);
            return true;
        }

    private:
        mutable Threading::SpinLock m_lock;

        const EntityComponentInfo* FindUnlocked(Rtti::TypeID id) const;
        festd::vector<EntityComponentInfo*> m_entries;
    };
} // namespace FE::Framework
