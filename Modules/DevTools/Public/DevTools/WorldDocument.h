#pragma once
#include <Core/IO/Path.h>
#include <DevTools/Command.h>
#include <Framework/Entities/EntityCollection.h>
#include <Framework/Entities/EntityCommandList.h>
#include <Framework/Entities/EntityWorld.h>
#include <Framework/Entities/EntityWorldAsset.h>

namespace FE::Commands
{
    struct CreateEntityDesc final
    {
        //! Identity of the new entity; null generates a random one.
        Uuid m_uuid = Uuid::kNull;
        Uuid m_parent = Uuid::kNull;
        //! Registry key; null uses the parent's registry, or the first authored registry of the world.
        Uuid m_registry = Uuid::kNull;
        Env::Name m_name;
        bool m_active = true;
    };


    //! @brief The edited world's authored state; the only writer of authored entities while a command host is attached.
    //!
    //! Recorded edits apply immediately with EntityWorld::Apply and append ops to the context's transaction. Write functions
    //! apply the state stored in ops and record nothing; undo and redo use them. Entities are addressed by UUID, because
    //! runtime IDs change when undo recreates a destroyed entity.
    struct WorldDocument final
    {
        void Attach(Framework::EntityWorld* world)
        {
            m_world = world;
        }

        [[nodiscard]] Framework::EntityWorld* GetWorld() const
        {
            return m_world;
        }

        //! @brief Remember the asset the world was loaded from; saving writes the authored state back into it.
        //!
        //! The definition is the one stored in the asset, before an application added its own systems and services.
        void SetSource(const IO::Path& assetFile, IO::AssetID asset, const Framework::EntityWorldAsset& definition);
        void ClearSource();

        [[nodiscard]] bool HasSource() const
        {
            return m_sourceAsset.IsValid();
        }

        [[nodiscard]] const IO::Path& GetSourcePath() const
        {
            return m_sourcePath;
        }

        [[nodiscard]] IO::AssetID GetSourceAsset() const
        {
            return m_sourceAsset;
        }

        //! @brief The authored state as a definition: the source's systems, its services with their current settings, and
        //! the entities of every persistent registry.
        //!
        //! Entities of placed collections are not written; their placements stay as they are in the source.
        //! @param skippedPlacements Receives the number of placements whose entities were left out.
        bool CaptureDefinition(Framework::EntityWorldAsset& result, uint32_t& skippedPlacements);

        //! @brief Find an entity, including inactive ones.
        [[nodiscard]] Framework::Entity* Find(Uuid entity) const;

        //! @brief Newest authored value of a component: a replacement waiting for preparation, otherwise the live value.
        [[nodiscard]] const void* GetAuthoredComponent(const Framework::Entity& entity, Rtti::TypeID type) const;

        [[nodiscard]] Framework::WorldService* FindService(Rtti::TypeID type) const;

        //! @brief Add a component or replace its value.
        Result SetComponent(Context& context, Uuid entity, const Rtti::Type& type, const void* value);
        //! @brief Replace a value nested in a component; an empty path replaces the whole component.
        Result SetComponentValue(Context& context, Uuid entity, const Rtti::Type& component, festd::string_view path,
                                 const Rtti::Type& valueType, const void* value);
        Result RemoveComponent(Context& context, Uuid entity, Rtti::TypeID type);
        Result CreateEntity(Context& context, const CreateEntityDesc& desc, Uuid& created);
        Result DestroyEntity(Context& context, Uuid entity);
        Result Rename(Context& context, Uuid entity, Env::Name name);
        Result SetParent(Context& context, Uuid entity, Uuid parent);
        Result SetActive(Context& context, Uuid entity, bool active);
        Result SetServiceConfiguration(Context& context, Rtti::TypeID service, const Rtti::Any& configuration);

        //! @brief Replace or add a component; an empty value removes it.
        bool WriteComponent(Uuid entity, Rtti::TypeID type, const Rtti::Any& value);
        //! @brief Replace a value nested in a component.
        bool WriteComponentValue(Uuid entity, Rtti::TypeID component, festd::string_view path, const Rtti::Any& value);
        //! @brief Create the entities of a collection with their UUIDs; roots attach to their recorded parents if present.
        bool WriteEntities(Uuid registry, const Framework::EntityCollection& entities);
        bool EraseEntity(Uuid entity);
        bool WriteName(Uuid entity, Env::Name name);
        bool WriteParent(Uuid entity, Uuid parent);
        bool WriteActive(Uuid entity, bool active);
        bool WriteServiceConfiguration(Rtti::TypeID service, const Rtti::Any& configuration);

        //! @brief Copy the authored state of an entity and its descendants, parents before children.
        bool CaptureSubtree(const Framework::Entity& root, Framework::EntityCollection& result);

        [[nodiscard]] festd::string_view GetLastError() const
        {
            return m_error;
        }

    private:
        //! @brief Placed entities are read-only: placements recreate them on load, so saving would lose their edits.
        Result RequireEditable(const Framework::Entity& entity) const;
        Result RequireEditableSubtree(const Framework::Entity& root) const;
        bool Apply(Framework::EntityCommandList&& commands);
        void CaptureServiceSettings(festd::vector<Framework::WorldServiceDescriptor>& services) const;
        bool Fail(festd::string_view message);
        Framework::EntityRegistry* ResolveRegistry(Uuid key, const Framework::Entity* parent) const;

        Framework::EntityWorld* m_world = nullptr;
        festd::string m_error;
        IO::Path m_sourcePath;
        IO::AssetID m_sourceAsset = IO::AssetID::kNull;
        Framework::EntityWorldAsset m_sourceDefinition;
    };


    //! @brief Copy the authored state of a value into a default-constructed value of its type; runtime fields keep defaults.
    bool CopyAuthored(const Rtti::Type& type, const void* source, Rtti::Any& result);
} // namespace FE::Commands
