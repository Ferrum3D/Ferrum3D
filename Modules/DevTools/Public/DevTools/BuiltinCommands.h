#pragma once
#include <DevTools/Command.h>
#include <festd/vector.h>

namespace FE::Commands
{
    struct FE_META(Commands::Name("entity.create") + Commands::Description("Create an entity; returns its UUID"))
        CreateEntityCommand final : public Command
    {
        FE_RTTI("E69D4222-5735-412C-868E-7132637B7119");
        FE_RTTI_Reflect();

        Env::Name m_name;
        //! Parent entity; null creates a root.
        Uuid m_parent = Uuid::kNull;
        //! Identity of the new entity; null generates a random one.
        Uuid m_uuid = Uuid::kNull;
        //! Registry key; null uses the parent's registry, or the first authored registry.
        Uuid m_registry = Uuid::kNull;
        bool m_active = true;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("entity.destroy") + Commands::Description("Destroy an entity and its descendants"))
        DestroyEntityCommand final : public Command
    {
        FE_RTTI("A75AC580-2DFA-4C54-ACE0-CE297B385902");
        FE_RTTI_Reflect();

        Uuid m_entity = Uuid::kNull;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("entity.rename") + Commands::Description("Rename an entity")) RenameEntityCommand final
        : public Command
    {
        FE_RTTI("E3E7641F-8AF6-4622-AB87-F6F19938B842");
        FE_RTTI_Reflect();

        Uuid m_entity = Uuid::kNull;
        Env::Name m_name;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("entity.set_parent")
                   + Commands::Description("Attach an entity to a parent, or detach it with a null parent"))
        SetParentCommand final : public Command
    {
        FE_RTTI("D378D80F-2BB5-4E36-A491-D5ABF18D565A");
        FE_RTTI_Reflect();

        Uuid m_entity = Uuid::kNull;
        Uuid m_parent = Uuid::kNull;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("entity.set_active") + Commands::Description("Activate or deactivate an entity"))
        SetActiveCommand final : public Command
    {
        FE_RTTI("4A6B9E46-6DF7-4414-9BF6-396BAFB779CF");
        FE_RTTI_Reflect();

        Uuid m_entity = Uuid::kNull;
        bool m_active = true;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("component.add")
                   + Commands::Description("Add a component; without a value it is default-constructed"))
        AddComponentCommand final : public Command
    {
        FE_RTTI("D5DD6C25-EC6E-4AFC-A1E5-7D30A3EA0471");
        FE_RTTI_Reflect();

        Uuid m_entity = Uuid::kNull;
        Rtti::TypeID m_component = Rtti::TypeID::kNull;
        Rtti::Any m_value;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("component.remove") + Commands::Description("Remove a component")) RemoveComponentCommand final
        : public Command
    {
        FE_RTTI("0A8488CB-C80B-485F-BF15-04774F0D2A87");
        FE_RTTI_Reflect();

        Uuid m_entity = Uuid::kNull;
        Rtti::TypeID m_component = Rtti::TypeID::kNull;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("component.set")
                   + Commands::Description("Set a component, or a value nested in it, e.g. local.translation"))
        SetComponentCommand final : public Command
    {
        FE_RTTI("ED237260-3034-4371-9B94-DEE035DF87E9");
        FE_RTTI_Reflect();

        Uuid m_entity = Uuid::kNull;
        Rtti::TypeID m_component = Rtti::TypeID::kNull;
        //! Field path inside the component; empty replaces the whole component.
        festd::string m_path;
        Rtti::Any m_value;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("service.set") + Commands::Description("Apply settings to a world service"))
        SetServiceCommand final : public Command
    {
        FE_RTTI("6095CEA8-C9FD-41A9-9BEB-089D491201FF");
        FE_RTTI_Reflect();

        Rtti::TypeID m_service = Rtti::TypeID::kNull;
        Rtti::Any m_configuration;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("selection.set") + Commands::Description("Replace the selection")
                   + Commands::Flags(Commands::CommandFlags::kRuntime)) SetSelectionCommand final : public Command
    {
        FE_RTTI("20F27235-8B14-47CA-8BAE-6F698B7E8D98");
        FE_RTTI_Reflect();

        festd::vector<Uuid> m_entities;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("world.save") + Commands::Description("Save the world into the asset it was loaded from")
                   + Commands::Flags(Commands::CommandFlags::kNoHistory)) SaveWorldCommand final : public Command
    {
        FE_RTTI("2FD75A95-518F-4A43-B8DF-3C70C83A5D6B");
        FE_RTTI_Reflect();

        //! Build the saved asset's artifacts with the host's asset build service.
        bool m_build = true;

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("history.undo") + Commands::Description("Undo the last transaction")
                   + Commands::Flags(Commands::CommandFlags::kNoHistory | Commands::CommandFlags::kRuntime)) UndoCommand final
        : public Command
    {
        FE_RTTI("A31D57A9-CD7C-4466-86F8-DC8F448FE76F");
        FE_RTTI_Reflect();

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("history.redo") + Commands::Description("Redo the last undone transaction")
                   + Commands::Flags(Commands::CommandFlags::kNoHistory | Commands::CommandFlags::kRuntime)) RedoCommand final
        : public Command
    {
        FE_RTTI("77C12CD6-E2EB-40CF-A647-C0E7930D3E15");
        FE_RTTI_Reflect();

        Result Execute(Context& context) override;
    };
} // namespace FE::Commands
