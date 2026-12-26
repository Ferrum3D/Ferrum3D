#include <Core/IO/Artifact.h>
#include <EntityAssetCatalog.h>
#include <EntityTestTypes.h>
#include <Framework/Entities/EntityWorldAsset.h>
#include <gtest/gtest.h>

using namespace FE;
using namespace FE::Framework;
using namespace FE::Framework::Tests;

namespace
{
    template<class T>
    void WaitUntilReady(const IO::Asset<T>& asset)
    {
        for (uint32_t iteration = 0; iteration < 5000 && asset.GetState() == IO::AssetState::kLoading; ++iteration)
        {
            IO::AssetManager::Tick();
            Threading::Sleep(1);
        }

        ASSERT_TRUE(asset) << asset.GetError().data();
    }


    struct CollectionAssetsIntegration : testing::Test
    {
        EntityAssetCatalog m_catalog;

        void Pump(EntityWorld& world, MaterializationToken token)
        {
            for (uint32_t iteration = 0; iteration < 5000; ++iteration)
            {
                IO::AssetManager::Tick();
                world.BeginUpdate();
                EXPECT_TRUE(world.EndUpdate());
                if (world.GetMaterializationStatus(token).m_state != MaterializationState::kPending)
                    return;

                Threading::Sleep(1);
            }
            FAIL() << "Materialization did not complete";
        }
    };
} // namespace

TEST_F(CollectionAssetsIntegration, ImportedDefinitionsReleaseWhileNestedRuntimeDependenciesRemain)
{
    const auto leaf = m_catalog.Build("leaf.asset", Number{ 73 });
    const auto nested = m_catalog.Build("nested.asset", AssetComponent{ IO::Link<Number>(leaf), {} });
    const auto soft = Uuid::Random();
    EntityCollection collection;
    EntityRecord record;
    record.m_uuid = Uuid::Random();
    ASSERT_TRUE(record.AddComponent(
        CollectionAssets{ IO::Link<AssetComponent>(nested), IO::Link<Number, IO::DependencyKind::kSoft>(soft) }));
    collection.m_entities.push_back(std::move(record));
    const auto definitionId = m_catalog.Build("collection.asset", collection);
    AssetBuilder::AssetFile file;
    ASSERT_TRUE(AssetBuilder::LoadAssetFile(m_catalog.m_directory / "collection.asset", file));
    const auto& dependencies = file.m_artifacts.front().m_dependencies;
    ASSERT_EQ(dependencies.size(), 2);
    EXPECT_EQ(dependencies[0].m_assetId, nested);
    EXPECT_EQ(dependencies[0].m_expectedTypeId, Rtti::GetTypeID<AssetComponent>());
    EXPECT_EQ(dependencies[0].m_kind, IO::DependencyKind::kHard);
    EXPECT_EQ(dependencies[1].m_assetId, soft);
    EXPECT_EQ(dependencies[1].m_kind, IO::DependencyKind::kSoft);
    IO::ArtifactStore::SetCatalogSource(m_catalog.m_directory);
    IO::AssetManager::Init();
    auto shutdown = festd::defer([] {
        IO::AssetManager::Shutdown();
    });
    EntityWorld world;
    auto& registry = world.CreateRegistry();
    const auto first = world.SpawnCollection(registry, definitionId);
    const auto second = world.SpawnCollection(registry, definitionId);
    Pump(world, first);
    Pump(world, second);
    ASSERT_EQ(world.GetMaterializationStatus(first).m_state, MaterializationState::kReady);
    ASSERT_EQ(world.GetMaterializationStatus(second).m_state, MaterializationState::kReady);
    IO::AssetManager::Tick();
    // Only the assets that the entities refer to stay loaded, without the definition and the soft dependency.
    EXPECT_FALSE(IO::AssetManager::Find<EntityCollection>(definitionId));
    EXPECT_TRUE(IO::AssetManager::Find<AssetComponent>(nested));
    EXPECT_EQ(IO::AssetManager::GetAssetCountForTests(), 2);
    {
        const IO::Asset<Number> number = IO::AssetManager::Find<Number>(leaf);
        ASSERT_TRUE(number);
        EXPECT_EQ(number->m_value, 73);
    }
    world.CancelMaterialization(first);
    IO::AssetManager::Tick();
    EXPECT_TRUE(IO::AssetManager::Find<AssetComponent>(nested));
    EXPECT_EQ(IO::AssetManager::GetAssetCountForTests(), 2);
    world.RemoveRegistry(registry);
    IO::AssetManager::Tick();
    EXPECT_EQ(IO::AssetManager::GetAssetCountForTests(), 0);
}


TEST_F(CollectionAssetsIntegration, PersistentAssetDuplicateCancellationAndReload)
{
    EntityCollection collection;
    EntityRecord record;
    record.m_uuid = Uuid::Random();
    ASSERT_TRUE(record.AddComponent(Number{ 91 }));
    collection.m_entities.push_back(std::move(record));
    const auto collectionId = m_catalog.Build("collection.asset", collection);
    EntityCollectionInstanceAsset placement;
    placement.m_collection = IO::Link<EntityCollection>(collectionId);
    ASSERT_TRUE(placement.UpdateBindings(collection));
    const auto placementId = m_catalog.Build("placement.asset", placement);
    IO::ArtifactStore::SetCatalogSource(m_catalog.m_directory);
    IO::AssetManager::Init();
    auto shutdown = festd::defer([] {
        IO::AssetManager::Shutdown();
    });
    EntityWorld world;
    auto& registry = world.CreateRegistry();
    auto canceled = world.LoadPlacement(registry, placementId);
    EXPECT_EQ(canceled, world.LoadPlacement(registry, placementId));
    world.CancelMaterialization(canceled);
    auto first = world.LoadPlacement(registry, placementId);
    EXPECT_EQ(first, world.LoadPlacement(registry, placementId));
    Pump(world, first);
    ASSERT_EQ(world.GetMaterializationStatus(first).m_state, MaterializationState::kReady);
    EXPECT_EQ(world.GetEntityCount(), 2);
    const auto oldId = world.Find(placement.m_bindings.front().m_entityUuid)->GetID();
    world.RemoveRegistry(registry);
    auto& reloadedOwner = world.CreateRegistry();
    auto reloaded = world.LoadPlacement(reloadedOwner, placementId);
    Pump(world, reloaded);
    ASSERT_EQ(world.GetMaterializationStatus(reloaded).m_state, MaterializationState::kReady);
    const auto* entity = world.Find(placement.m_bindings.front().m_entityUuid);
    ASSERT_NE(entity, nullptr);
    EXPECT_NE(entity->GetID(), oldId);
    EXPECT_EQ(entity->FindComponent<const Number>()->m_value, 91);
    EXPECT_TRUE(world.IsPlacementMember(*entity));
}

TEST_F(CollectionAssetsIntegration, WrongAssetTypeFailsOnlyTheEntityThatExpectsIt)
{
    const auto id = m_catalog.Build("number.asset", Number{ 31 });
    IO::ArtifactStore::SetCatalogSource(m_catalog.m_directory);
    IO::AssetManager::Init();
    auto cleanup = festd::defer([] {
        IO::AssetManager::Shutdown();
    });
    EntityWorld world;
    world.Components().Register<AssetComponent>();
    auto& registry = world.CreateRegistry();
    const Uuid valid = Uuid::Random();
    const Uuid invalid = Uuid::Random();
    EntityCommandList commands(world);
    commands.AddComponent(commands.CreateEntity(registry, {}, valid), AssetComponent{ IO::Link<Number>(id), {} });
    commands.AddComponent(commands.CreateEntity(registry, {}, invalid), CollectionAssets{ IO::Link<AssetComponent>(id), {} });
    world.Submit(std::move(commands));
    ASSERT_TRUE(world.CommitBootstrap());
    EXPECT_EQ(IO::AssetManager::GetAssetCountForTests(), 1);
    FinishLoading<Number>(id);
    ASSERT_TRUE(world.CommitBootstrap());
    EXPECT_NE(world.Find(valid), nullptr);
    ASSERT_NE(world.Find(invalid, false), nullptr);
    EXPECT_TRUE(world.Find(invalid, false)->HasFailed());

    EntityCommandList destroy(world);
    destroy.Destroy(world.Find(valid)->GetID());
    world.Submit(std::move(destroy));
    ASSERT_TRUE(world.CommitBootstrap());
    ExpectAssetCount(0);
}


TEST_F(CollectionAssetsIntegration, FailedDefinitionRetainsCoreDiagnosticAfterAssetRelease)
{
    const auto id = m_catalog.Build("number.asset", Number{ 31 });
    IO::ArtifactStore::SetCatalogSource(m_catalog.m_directory);
    IO::AssetManager::Init();
    auto cleanup = festd::defer([] {
        IO::AssetManager::Shutdown();
    });
    const IO::Asset<Number> loaded = IO::AssetManager::Load<Number>(id);
    ASSERT_NO_FATAL_FAILURE(WaitUntilReady(loaded));

    EntityWorld world;
    auto& registry = world.CreateRegistry();
    const auto token = world.SpawnCollection(registry, id);
    Pump(world, token);
    const auto status = world.GetMaterializationStatus(token);
    ASSERT_EQ(status.m_state, MaterializationState::kFailed);
    EXPECT_FALSE(status.m_error.empty());
    EXPECT_NE(status.m_error, "Entity asset unavailable");
    const festd::string error(status.m_error);
    IO::AssetManager::Tick();
    world.BeginUpdate();
    ASSERT_TRUE(world.EndUpdate());
    EXPECT_EQ(world.GetMaterializationStatus(token).m_error, error);
    EXPECT_EQ(world.GetEntityCount(), 0);
}


TEST_F(CollectionAssetsIntegration, WorldAndConcreteSnapshotRoundTripThroughAssets)
{
    EntityWorldAsset definition;
    auto& group = definition.m_registries.emplace_back();
    group.m_key = Uuid::Random();
    EntityRecord record;
    record.m_uuid = Uuid::Random();
    const Uuid uuid = record.m_uuid;
    ASSERT_TRUE(record.AddComponent(Number{ 31 }));
    group.m_entities.m_entities.push_back(std::move(record));
    const auto worldId = m_catalog.Build("world.asset", definition);
    IO::ArtifactStore::SetCatalogSource(m_catalog.m_directory);
    IO::AssetManager::Init();
    auto cleanup = festd::defer([] {
        IO::AssetManager::Shutdown();
    });
    IO::Asset<EntityWorldAsset> worldAsset = IO::AssetManager::Load<EntityWorldAsset>(worldId);
    ASSERT_NO_FATAL_FAILURE(WaitUntilReady(worldAsset));
    EntityWorld world;
    ASSERT_TRUE(world.LoadDefinition(*worldAsset.Get()));
    ASSERT_TRUE(world.CommitBootstrap());
    worldAsset.Reset();
    world.Find(uuid)->FindComponent<Number>()->m_value = 55;
    EntityWorldSnapshotAsset snapshot;
    ASSERT_TRUE(world.CaptureSnapshot(snapshot));
    const auto snapshotId = m_catalog.Build("snapshot.asset", snapshot);
    world.Clear();
    IO::Asset<EntityWorldSnapshotAsset> snapshotAsset = IO::AssetManager::Load<EntityWorldSnapshotAsset>(snapshotId);
    ASSERT_NO_FATAL_FAILURE(WaitUntilReady(snapshotAsset));
    EntityWorld restored;
    ASSERT_TRUE(restored.RestoreSnapshot(*snapshotAsset.Get()));
    ASSERT_TRUE(restored.CommitBootstrap());
    snapshotAsset.Reset();
    ASSERT_NE(restored.Find(uuid), nullptr);
    EXPECT_EQ(restored.Find(uuid)->FindComponent<const Number>()->m_value, 55);
    EXPECT_EQ(restored.FindRegistry(group.m_key)->GetKey(), group.m_key);
}
