#include <Core/RTTI/ReflectionContext.h>
#include <Core/Strings/Format.h>
#include <DevTools/BuiltinCommands.h>
#include <DevTools/CommandHost.h>

namespace FE::Commands
{
    namespace
    {
        const Rtti::Type* FindComponentType(const Rtti::TypeID component, const Rtti::Any& value)
        {
            if (component != Rtti::TypeID::kNull)
                return Rtti::TypeRegistry::FindType(component);

            return value.GetType();
        }
    } // namespace


    Result CreateEntityCommand::Execute(Context& context)
    {
        CreateEntityDesc desc;
        desc.m_uuid = m_uuid;
        desc.m_parent = m_parent;
        desc.m_registry = m_registry;
        desc.m_name = m_name;
        desc.m_active = m_active;

        Uuid created = Uuid::kNull;
        Result result = context.m_world.CreateEntity(context, desc, created);
        if (result.IsSuccess())
            result.m_output.Copy(Rtti::ResolveType<Uuid>(), &created);

        return result;
    }


    Result DestroyEntityCommand::Execute(Context& context)
    {
        return context.m_world.DestroyEntity(context, m_entity);
    }


    Result RenameEntityCommand::Execute(Context& context)
    {
        return context.m_world.Rename(context, m_entity, m_name);
    }


    Result SetParentCommand::Execute(Context& context)
    {
        return context.m_world.SetParent(context, m_entity, m_parent);
    }


    Result SetActiveCommand::Execute(Context& context)
    {
        return context.m_world.SetActive(context, m_entity, m_active);
    }


    Result AddComponentCommand::Execute(Context& context)
    {
        const Rtti::Type* type = FindComponentType(m_component, m_value);
        if (type == nullptr)
            return Result::Failure(ResultCode::kInvalidArguments, "Name a component type or pass a value");

        if (m_value.HasValue() && m_value.GetType() != type)
            return Result::Failure(ResultCode::kInvalidArguments, Fmt::Format("The value is not a {}", type->m_name));

        const Framework::Entity* entity = context.m_world.Find(m_entity);
        if (entity && context.m_world.GetAuthoredComponent(*entity, type->m_id))
        {
            return Result::Failure(ResultCode::kInvalidArguments,
                                   Fmt::Format("Entity {} already has a {} component", m_entity, type->m_name));
        }

        Rtti::Any value;
        if (m_value.HasValue())
            value = m_value;
        else if (!value.Emplace(*type))
            return Result::Failure(ResultCode::kInvalidArguments, Fmt::Format("{} cannot be constructed", type->m_name));

        return context.m_world.SetComponent(context, m_entity, *type, value.GetValue());
    }


    Result RemoveComponentCommand::Execute(Context& context)
    {
        return context.m_world.RemoveComponent(context, m_entity, m_component);
    }


    Result SetComponentCommand::Execute(Context& context)
    {
        const Rtti::Type* type = FindComponentType(m_component, m_value);
        if (type == nullptr || !m_value.HasValue())
            return Result::Failure(ResultCode::kInvalidArguments, "Name a component type and pass a value");

        return context.m_world.SetComponentValue(context, m_entity, *type, m_path, *m_value.GetType(), m_value.GetValue());
    }


    Result SetServiceCommand::Execute(Context& context)
    {
        return context.m_world.SetServiceConfiguration(context, m_service, m_configuration);
    }


    Result SetSelectionCommand::Execute(Context& context)
    {
        context.m_selection.Set(context, m_entities);
        return Result::Success();
    }


    Result UndoCommand::Execute(Context& context)
    {
        return context.m_host.Undo();
    }


    Result RedoCommand::Execute(Context& context)
    {
        return context.m_host.Redo();
    }
} // namespace FE::Commands
