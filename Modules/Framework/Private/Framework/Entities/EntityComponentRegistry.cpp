#include <Core/RTTI/Reflection.h>
#include <Framework/Entities/EntityComponentRegistry.h>
#include <Framework/Entities/EntityWorld.h>

namespace FE::Framework
{
    void ComponentLoadingContext::Require(const IO::AssetID id, const Rtti::TypeID expectedType) const
    {
        m_world.RequireAsset(m_entity, id, expectedType);
    }


    EntityComponentRegistry::EntityComponentRegistry()
    {
        for (const Rtti::Type& type : Rtti::TypeRegistry::GetTypes())
        {
            const auto* descriptor = type.TryGetAttribute<ComponentDescriptor>();
            if (descriptor == nullptr)
                continue;

            auto* entry = Memory::DefaultNew<EntityComponentInfo>();
            descriptor->m_describe(*entry);
            entry->m_policy = descriptor->m_policy;
            m_entries.push_back(entry);
        }

        for (const EntityComponentInfo* runtime : m_entries)
        {
            const auto* descriptor = runtime->m_type->TryGetAttribute<ComponentDescriptor>();
            if (!descriptor->m_companionOf.IsValid())
                continue;

            auto* authored = const_cast<EntityComponentInfo*>(FindUnlocked(descriptor->m_companionOf.Get()));
            FE_Assert(authored, "A runtime companion requires its authored type to be a component");
            FE_Assert(runtime->m_type->m_defaultConstructor, "Runtime companions must be default-constructible");
            authored->m_runtimeCompanions.push_back(runtime->m_type->m_id);
        }
    }


    EntityComponentRegistry::~EntityComponentRegistry()
    {
        for (auto* entry : m_entries)
            Memory::DefaultDelete(entry);
    }


    const EntityComponentInfo* EntityComponentRegistry::Find(const Rtti::TypeID id) const
    {
        std::lock_guard lock{ m_lock };
        return FindUnlocked(id);
    }


    const EntityComponentInfo* EntityComponentRegistry::FindUnlocked(const Rtti::TypeID id) const
    {
        for (const auto* entry : m_entries)
        {
            if (entry->m_type->m_id == id)
                return entry;
        }

        return nullptr;
    }
} // namespace FE::Framework
