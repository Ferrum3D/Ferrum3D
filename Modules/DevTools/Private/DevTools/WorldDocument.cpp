#include <Core/RTTI/Traversal.h>
#include <Core/Strings/Format.h>
#include <DevTools/CommandContext.h>
#include <DevTools/Ops.h>
#include <DevTools/ValuePathText.h>
#include <DevTools/WorldDocument.h>
#include <Framework/Entities/WorldService.h>
#include <algorithm>

namespace FE::Commands
{
    namespace
    {
        //! Entity records keep names as text, because they are serialized.
        Env::Name ToName(const festd::string& text)
        {
            return text.empty() ? Env::Name::kEmpty : Env::Name(text.substr_ascii(0));
        }


        Uuid GetParentUuid(const Framework::Entity& entity)
        {
            const Framework::Entity* parent = entity.GetParent();
            return parent ? parent->GetUuid() : Uuid::kNull;
        }


        bool IsSameOrAncestor(const Framework::Entity& candidate, const Framework::Entity* entity)
        {
            for (const Framework::Entity* current = entity; current; current = current->GetParent())
            {
                if (current == &candidate)
                    return true;
            }

            return false;
        }


        Result NotFound(const Uuid entity)
        {
            return Result::Failure(ResultCode::kNotFound, Fmt::Format("Entity {} does not exist", entity));
        }


        const Framework::EntityWorldRegistryDefinition* FindRegistry(const Framework::EntityWorldAsset& definition,
                                                                     const Uuid key)
        {
            for (const Framework::EntityWorldRegistryDefinition& registry : definition.m_registries)
            {
                if (registry.m_key == key)
                    return &registry;
            }

            return nullptr;
        }


        bool IsPlacementMember(const Framework::EntityWorldRegistrySnapshot& group, const Uuid entity)
        {
            for (const Framework::EntityPlacementSnapshot& placement : group.m_placements)
            {
                if (festd::find(placement.m_members, entity) != placement.m_members.end())
                    return true;
            }

            return false;
        }
    } // namespace


    bool CopyAuthored(const Rtti::Type& type, const void* source, Rtti::Any& result)
    {
        result.Reset();
        if (!type.m_defaultConstructor || !type.m_destructor || !result.Emplace(type))
            return false;

        if (!Rtti::CopyValue(type, source, result.GetValue(), Rtti::VisitFlags::kSkipTransient))
        {
            result.Reset();
            return false;
        }

        return true;
    }


    void WorldDocument::SetSource(const IO::Path& assetFile, const IO::AssetID asset,
                                  const Framework::EntityWorldAsset& definition)
    {
        m_sourcePath = assetFile;
        m_sourceAsset = asset;
        m_sourceDefinition = definition;
    }


    void WorldDocument::ClearSource()
    {
        m_sourcePath = {};
        m_sourceAsset = IO::AssetID::kNull;
        m_sourceDefinition = {};
    }


    bool WorldDocument::CaptureDefinition(Framework::EntityWorldAsset& result, uint32_t& skippedPlacements)
    {
        skippedPlacements = 0;
        if (m_world == nullptr)
            return Fail("No world is open");

        Framework::EntityWorldSnapshotAsset snapshot;
        if (!m_world->CaptureSnapshot(snapshot))
            return Fail(m_world->GetLastError());

        Framework::EntityWorldAsset definition;
        definition.m_systems = m_sourceDefinition.m_systems;
        definition.m_services = m_sourceDefinition.m_services;
        CaptureServiceSettings(definition.m_services);

        for (Framework::EntityWorldRegistrySnapshot& group : snapshot.m_registries)
        {
            Framework::EntityWorldRegistryDefinition& registry = definition.m_registries.emplace_back();
            registry.m_key = group.m_key;
            if (const auto* source = FindRegistry(m_sourceDefinition, group.m_key))
                registry.m_placements = source->m_placements;

            // Placed entities are recreated by their placements, so writing them here would duplicate them on load.
            skippedPlacements += group.m_placements.size();
            for (Framework::EntityRecord& record : group.m_entities.m_entities)
            {
                if (!IsPlacementMember(group, record.m_uuid))
                    registry.m_entities.m_entities.push_back(std::move(record));
            }
        }

        if (!definition.Validate())
            return Fail("The captured world is not a valid definition");

        result = std::move(definition);
        return true;
    }


    void WorldDocument::CaptureServiceSettings(festd::vector<Framework::WorldServiceDescriptor>& services) const
    {
        for (Framework::WorldServiceDescriptor& descriptor : services)
        {
            Framework::WorldService* service = FindService(descriptor.m_type);
            const Rtti::Type* type = service ? &service->RTTI_GetDynamicType() : nullptr;
            if (type && type->m_captureConfiguration)
                descriptor.m_configuration = type->m_captureConfiguration(service->RTTI_GetDynamicObject());
        }
    }


    Framework::Entity* WorldDocument::Find(const Uuid entity) const
    {
        if (m_world == nullptr || entity == Uuid::kNull)
            return nullptr;

        return m_world->Find(entity, false);
    }


    const void* WorldDocument::GetAuthoredComponent(const Framework::Entity& entity, const Rtti::TypeID type) const
    {
        if (const void* pending = m_world->FindPendingComponent(entity, type))
            return pending;

        return entity.FindComponent(type);
    }


    Framework::WorldService* WorldDocument::FindService(const Rtti::TypeID type) const
    {
        if (m_world == nullptr)
            return nullptr;

        for (Framework::WorldService* service : m_world->GetServices())
        {
            if (service->RTTI_GetDynamicType().m_id == type)
                return service;
        }

        return nullptr;
    }


    Result WorldDocument::SetComponent(Context& context, const Uuid entity, const Rtti::Type& type, const void* value)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return NotFound(entity);

        // The previous value is captured before the edit commits, which invalidates component addresses.
        RecordWriter record;
        if (context.IsRecording())
        {
            const void* before = GetAuthoredComponent(*target, type.m_id);
            record.Write(entity);
            record.Write(type.m_id);
            if (!record.WriteValue(before ? &type : nullptr, before) || !record.WriteValue(&type, value))
                return Result::Failure(ResultCode::kNotUndoable, Fmt::Format("{} cannot be serialized", type.m_name));
        }

        Rtti::Any authored;
        if (!CopyAuthored(type, value, authored))
            return Result::Failure(ResultCode::kFailed, Fmt::Format("{} cannot be copied", type.m_name));

        if (!WriteComponent(entity, type.m_id, authored))
            return Result::Failure(ResultCode::kFailed, m_error);

        context.Record(Ops::kComponent, record);
        return Result::Success();
    }


    Result WorldDocument::SetComponentValue(Context& context, const Uuid entity, const Rtti::Type& component,
                                            const festd::string_view path, const Rtti::Type& valueType, const void* value)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return NotFound(entity);

        const void* authored = GetAuthoredComponent(*target, component.m_id);
        if (authored == nullptr)
        {
            return Result::Failure(ResultCode::kNotFound, Fmt::Format("Entity {} has no {} component", entity, component.m_name));
        }

        Rtti::Any edited;
        if (!CopyAuthored(component, authored, edited))
            return Result::Failure(ResultCode::kFailed, Fmt::Format("{} cannot be copied", component.m_name));

        Rtti::ValuePath steps;
        festd::string error;
        const Rtti::ValueRef destination = ParseValuePath(component, edited.GetValue(), path, steps, error);
        if (!destination)
            return Result::Failure(ResultCode::kInvalidArguments, error);

        if (destination.m_type->m_id != valueType.m_id)
        {
            return Result::Failure(ResultCode::kInvalidArguments,
                                   Fmt::Format("'{}' holds {}, not {}", path, destination.m_type->m_name, valueType.m_name));
        }

        if (!Rtti::CopyValue(valueType, value, destination.m_value))
            return Result::Failure(ResultCode::kFailed, Fmt::Format("{} cannot be copied", valueType.m_name));

        if (component.m_validate && !component.m_validate(edited.GetValue()))
            return Result::Failure(ResultCode::kInvalidArguments, Fmt::Format("{} rejected the value", component.m_name));

        return SetComponent(context, entity, component, edited.GetValue());
    }


    Result WorldDocument::RemoveComponent(Context& context, const Uuid entity, const Rtti::TypeID type)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return NotFound(entity);

        const void* before = GetAuthoredComponent(*target, type);
        const Rtti::Type* componentType = Rtti::TypeRegistry::FindType(type);
        if (before == nullptr || componentType == nullptr)
            return Result::Failure(ResultCode::kNotFound, Fmt::Format("Entity {} has no component {}", entity, type));

        RecordWriter record;
        if (context.IsRecording())
        {
            record.Write(entity);
            record.Write(type);
            if (!record.WriteValue(componentType, before) || !record.WriteValue(nullptr, nullptr))
                return Result::Failure(ResultCode::kNotUndoable, Fmt::Format("{} cannot be serialized", componentType->m_name));
        }

        if (!WriteComponent(entity, type, {}))
            return Result::Failure(ResultCode::kFailed, m_error);

        context.Record(Ops::kComponent, record);
        return Result::Success();
    }


    Result WorldDocument::CreateEntity(Context& context, const CreateEntityDesc& desc, Uuid& created)
    {
        if (m_world == nullptr)
            return Result::Failure(ResultCode::kFailed, "No world is open");

        const Framework::Entity* parent = Find(desc.m_parent);
        if (desc.m_parent != Uuid::kNull && parent == nullptr)
            return NotFound(desc.m_parent);

        const Uuid uuid = desc.m_uuid == Uuid::kNull ? Uuid::Random() : desc.m_uuid;
        if (Find(uuid))
            return Result::Failure(ResultCode::kInvalidArguments, Fmt::Format("Entity {} already exists", uuid));

        const Framework::EntityRegistry* registry = ResolveRegistry(desc.m_registry, parent);
        if (registry == nullptr)
            return Result::Failure(ResultCode::kNotFound, Fmt::Format("Registry {} does not exist", desc.m_registry));

        Framework::EntityCollection entities;
        Framework::EntityRecord& entityRecord = entities.m_entities.emplace_back();
        entityRecord.m_uuid = uuid;
        entityRecord.m_parentUuid = desc.m_parent;
        entityRecord.m_name = festd::string(desc.m_name);
        entityRecord.m_active = desc.m_active;

        if (!WriteEntities(registry->GetKey(), entities))
            return Result::Failure(ResultCode::kFailed, m_error);

        created = uuid;
        if (context.IsRecording())
        {
            RecordWriter record;
            record.Write(Ops::EntitiesKind::kCreated);
            record.Write(registry->GetKey());
            record.Write(uuid);
            record.WriteValue(&Rtti::GetType<Framework::EntityCollection>(), &entities);
            context.Record(Ops::kEntities, record);
        }

        return Result::Success();
    }


    Result WorldDocument::DestroyEntity(Context& context, const Uuid entity)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return NotFound(entity);

        RecordWriter record;
        if (context.IsRecording())
        {
            Framework::EntityCollection entities;
            if (!CaptureSubtree(*target, entities))
                return Result::Failure(ResultCode::kNotUndoable, m_error);

            record.Write(Ops::EntitiesKind::kDestroyed);
            record.Write(target->GetRegistry().GetKey());
            record.Write(entity);
            if (!record.WriteValue(&Rtti::GetType<Framework::EntityCollection>(), &entities))
                return Result::Failure(ResultCode::kNotUndoable, "The entities cannot be serialized");
        }

        if (!EraseEntity(entity))
            return Result::Failure(ResultCode::kFailed, m_error);

        context.Record(Ops::kEntities, record);
        return Result::Success();
    }


    Result WorldDocument::Rename(Context& context, const Uuid entity, const Env::Name name)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return NotFound(entity);

        RecordWriter record;
        record.Write(entity);
        record.WriteName(target->GetName());
        record.WriteName(name);

        if (!WriteName(entity, name))
            return Result::Failure(ResultCode::kFailed, m_error);

        context.Record(Ops::kRename, record);
        return Result::Success();
    }


    Result WorldDocument::SetParent(Context& context, const Uuid entity, const Uuid parent)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return NotFound(entity);

        const Framework::Entity* parentEntity = Find(parent);
        if (parent != Uuid::kNull && parentEntity == nullptr)
            return NotFound(parent);

        if (IsSameOrAncestor(*target, parentEntity))
            return Result::Failure(ResultCode::kInvalidArguments, "An entity cannot become a descendant of itself");

        RecordWriter record;
        record.Write(entity);
        record.Write(GetParentUuid(*target));
        record.Write(parent);

        if (!WriteParent(entity, parent))
            return Result::Failure(ResultCode::kFailed, m_error);

        context.Record(Ops::kParent, record);
        return Result::Success();
    }


    Result WorldDocument::SetActive(Context& context, const Uuid entity, const bool active)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return NotFound(entity);

        RecordWriter record;
        record.Write(entity);
        record.Write(static_cast<uint8_t>(target->IsActive()));
        record.Write(static_cast<uint8_t>(active));

        if (!WriteActive(entity, active))
            return Result::Failure(ResultCode::kFailed, m_error);

        context.Record(Ops::kActive, record);
        return Result::Success();
    }


    Result WorldDocument::SetServiceConfiguration(Context& context, const Rtti::TypeID service, const Rtti::Any& configuration)
    {
        Framework::WorldService* target = FindService(service);
        if (target == nullptr)
            return Result::Failure(ResultCode::kNotFound, Fmt::Format("Service {} does not exist", service));

        const Rtti::Type& type = target->RTTI_GetDynamicType();
        if (!type.m_captureConfiguration || !type.m_applyConfiguration)
            return Result::Failure(ResultCode::kNotUndoable, Fmt::Format("{} applies settings at world start", type.m_name));

        const Rtti::Any before = type.m_captureConfiguration(target->RTTI_GetDynamicObject());
        const Rtti::Type* configurationType = configuration.GetType();
        if (configurationType == nullptr || configurationType != before.GetType())
            return Result::Failure(ResultCode::kInvalidArguments, Fmt::Format("{} expects other settings", type.m_name));

        if (configurationType->m_validate && !configurationType->m_validate(configuration.GetValue()))
            return Result::Failure(ResultCode::kInvalidArguments, "The settings are out of range");

        RecordWriter record;
        record.Write(service);
        if (context.IsRecording() && (!record.WriteValue(before) || !record.WriteValue(configuration)))
            return Result::Failure(ResultCode::kNotUndoable, "The settings cannot be serialized");

        if (!WriteServiceConfiguration(service, configuration))
            return Result::Failure(ResultCode::kFailed, m_error);

        context.Record(Ops::kService, record);
        return Result::Success();
    }


    bool WorldDocument::WriteComponent(const Uuid entity, const Rtti::TypeID type, const Rtti::Any& value)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return Fail("The entity does not exist");

        Framework::EntityCommandList commands(*m_world);
        if (!value.HasValue())
            commands.RemoveComponent(target->GetID(), type);
        else if (!commands.ReplaceComponent(target->GetID(), *value.GetType(), value.GetValue()))
            return Fail(Fmt::Format("{} is not a registered component", value.GetType()->m_name));

        return Apply(std::move(commands));
    }


    bool WorldDocument::WriteEntities(const Uuid registry, const Framework::EntityCollection& entities)
    {
        if (m_world == nullptr)
            return Fail("No world is open");

        if (entities.m_entities.empty())
            return true;

        const Framework::EntityRecord& root = entities.m_entities.front();
        Framework::EntityRegistry* target = ResolveRegistry(registry, Find(root.m_parentUuid));
        if (target == nullptr)
            return Fail("The registry does not exist");

        struct Created final
        {
            Uuid m_uuid;
            Framework::EntityToken m_token;
        };

        festd::vector<Created> created;
        Framework::EntityCommandList commands(*m_world);
        for (const Framework::EntityRecord& record : entities.m_entities)
        {
            if (Find(record.m_uuid))
                return Fail(Fmt::Format("Entity {} already exists", record.m_uuid));

            const Env::Name name = ToName(record.m_name);
            const Framework::EntityToken token = commands.CreateEntity(*target, name, record.m_uuid, record.m_residency);
            created.push_back({ record.m_uuid, token });

            for (const Rtti::Any& component : record.m_components)
            {
                if (!commands.ReplaceComponent(token, *component.GetType(), component.GetValue()))
                    return Fail(Fmt::Format("{} is not a registered component", component.GetType()->m_name));
            }

            // Records keep authored local values, so parents are restored without adjusting them.
            if (record.m_parentUuid != Uuid::kNull)
            {
                const auto parent = festd::find_if(created.begin(), created.end(), [&](const Created& item) {
                    return item.m_uuid == record.m_parentUuid;
                });

                if (parent != created.end())
                    commands.SetParent(token, parent->m_token, Framework::ReparentMode::kPreserveLocal);
                else if (const Framework::Entity* existing = Find(record.m_parentUuid))
                    commands.SetParent(token, existing->GetID(), Framework::ReparentMode::kPreserveLocal);
            }

            commands.SetActive(token, record.m_active);
        }

        return Apply(std::move(commands));
    }


    bool WorldDocument::EraseEntity(const Uuid entity)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return Fail("The entity does not exist");

        Framework::EntityCommandList commands(*m_world);
        commands.Destroy(target->GetID());
        return Apply(std::move(commands));
    }


    bool WorldDocument::WriteName(const Uuid entity, const Env::Name name)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return Fail("The entity does not exist");

        Framework::EntityCommandList commands(*m_world);
        commands.Rename(target->GetID(), name);
        return Apply(std::move(commands));
    }


    bool WorldDocument::WriteParent(const Uuid entity, const Uuid parent)
    {
        const Framework::Entity* target = Find(entity);
        const Framework::Entity* parentEntity = Find(parent);
        if (target == nullptr || (parent != Uuid::kNull && parentEntity == nullptr))
            return Fail("The entity does not exist");

        Framework::EntityCommandList commands(*m_world);
        if (parentEntity)
            commands.SetParent(target->GetID(), parentEntity->GetID());
        else
            commands.SetParent(target->GetID());

        return Apply(std::move(commands));
    }


    bool WorldDocument::WriteActive(const Uuid entity, const bool active)
    {
        const Framework::Entity* target = Find(entity);
        if (target == nullptr)
            return Fail("The entity does not exist");

        Framework::EntityCommandList commands(*m_world);
        commands.SetActive(target->GetID(), active);
        return Apply(std::move(commands));
    }


    bool WorldDocument::WriteServiceConfiguration(const Rtti::TypeID service, const Rtti::Any& configuration)
    {
        Framework::WorldService* target = FindService(service);
        if (target == nullptr)
            return Fail("The service does not exist");

        const Rtti::Type& type = target->RTTI_GetDynamicType();
        if (!type.m_applyConfiguration || !type.m_applyConfiguration(target->RTTI_GetDynamicObject(), configuration))
            return Fail(Fmt::Format("{} rejected the settings", type.m_name));

        return true;
    }


    bool WorldDocument::CaptureSubtree(const Framework::Entity& root, Framework::EntityCollection& result)
    {
        result.m_entities.clear();

        festd::vector<const Framework::Entity*> pending;
        pending.push_back(&root);
        while (!pending.empty())
        {
            const Framework::Entity* entity = pending.back();
            pending.pop_back();

            Framework::EntityRecord& record = result.m_entities.emplace_back();
            record.m_uuid = entity->GetUuid();
            record.m_parentUuid = GetParentUuid(*entity);
            record.m_name = festd::string(entity->GetName());
            record.m_active = entity->IsActive();

            for (const Framework::EntityComponentInfo* info : m_world->GetComponents(*entity))
            {
                if (info->m_policy.m_transient)
                    continue;

                const void* value = GetAuthoredComponent(*entity, info->m_type->m_id);
                if (value == nullptr)
                    continue;

                if (!CopyAuthored(*info->m_type, value, record.m_components.emplace_back()))
                    return Fail(Fmt::Format("{} cannot be copied", info->m_type->m_name));
            }

            // Children are pushed in reverse, so they are recorded in sibling order after their parent.
            const uint32_t firstChild = pending.size();
            for (const Framework::Entity* child = entity->GetFirstChild(); child; child = child->GetNextSibling())
                pending.push_back(child);

            std::reverse(pending.begin() + firstChild, pending.end());
        }

        return true;
    }


    bool WorldDocument::Apply(Framework::EntityCommandList&& commands)
    {
        if (m_world->Apply(std::move(commands)))
            return true;

        return Fail(m_world->GetLastError());
    }


    bool WorldDocument::Fail(const festd::string_view message)
    {
        m_error.assign(message.data(), message.size());
        return false;
    }


    Framework::EntityRegistry* WorldDocument::ResolveRegistry(const Uuid key, const Framework::Entity* parent) const
    {
        if (key != Uuid::kNull)
        {
            if (Framework::EntityRegistry* registry = m_world->FindRegistry(key))
                return registry;
        }

        if (parent)
            return &parent->GetRegistry();

        // The first persistent registry, which may still be empty, owns new roots; transient ones hold tool state.
        for (Framework::EntityRegistry* registry : m_world->GetRegistries())
        {
            if (!registry->IsTransient())
                return registry;
        }

        return &m_world->CreateRegistry(Uuid::Random());
    }
} // namespace FE::Commands
