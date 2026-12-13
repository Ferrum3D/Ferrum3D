#include <Core/IO/AssetFile.h>
#include <Core/IO/BaseIO.h>
#include <DevTools/BuiltinCommands.h>
#include <DevTools/CommandHost.h>
#include <DevTools/RenderingCommands.h>
#include <DevTools/ValuePathText.h>
#include <GameFramework/Components/TransformComponents.h>
#include <gtest/gtest.h>

using namespace FE;
using namespace FE::Commands;
using GameFramework::NonUniformScaleComponent;
using GameFramework::TransformComponent;

namespace
{
    const Uuid kRoot("2f4a9c1e-7b3d-4e8a-9c1f-5d6e7a8b9c01");
    const Uuid kChild("2f4a9c1e-7b3d-4e8a-9c1f-5d6e7a8b9c02");


    struct CommandFixture : testing::Test
    {
        Framework::EntityWorld m_world;
        Framework::EntityRegistry& m_registry = m_world.CreateRegistry(Uuid::Random());
        CommandHost m_host;

        void SetUp() override
        {
            m_host.Attach(m_world);
        }

        void TearDown() override
        {
            m_host.Detach();
        }

        template<class T>
        Result Run(T command, const RequestOptions& options = { Source::kTest })
        {
            return m_host.Execute(command, options);
        }

        //! Creates the entity and, unless disabled, adds a transform in a second transaction.
        void Create(const Uuid uuid, const Uuid parent = Uuid::kNull, const bool addTransform = true)
        {
            CreateEntityCommand command;
            command.m_name = Env::Name("Entity");
            command.m_uuid = uuid;
            command.m_parent = parent;
            command.m_registry = m_registry.GetKey();
            ASSERT_TRUE(Run(std::move(command)).IsSuccess());

            if (!addTransform)
                return;

            AddComponentCommand add;
            add.m_entity = uuid;
            add.m_component = Rtti::GetTypeID<TransformComponent>();
            ASSERT_TRUE(Run(std::move(add)).IsSuccess());
        }

        Result SetTranslation(const Uuid entity, const Vector3 translation, const InteractionID interaction = {})
        {
            SetComponentCommand command;
            command.m_entity = entity;
            command.m_component = Rtti::GetTypeID<TransformComponent>();
            command.m_path = "local";
            command.m_value.Emplace<Transform>(Transform::Translation(translation));
            return Run(std::move(command), { Source::kTest, interaction });
        }

        Vector3 GetTranslation(const Uuid entity) const
        {
            const auto* component = m_world.Find(entity, false)->FindComponent<const TransformComponent>();
            return component ? component->m_local.Translation() : Vector3(-1, -1, -1);
        }

        uint32_t CountTransactions() const
        {
            uint32_t count = 0;
            m_host.GetHistory().VisitTransactions([&count](const TransactionInfo& info) {
                count += !info.m_isUndone;
                return true;
            });

            return count;
        }
    };
} // namespace


TEST(RecordLog, WalksRecordsInBothDirectionsAndTruncates)
{
    RecordLog log;
    RecordWriter payload;
    payload.Write(uint32_t{ 7 });
    const LogPosition first = log.Append(Rtti::TypeID::kNull, RecordFlags::kNone, 1, payload.GetBytes());
    payload.WriteString("tail");
    const LogPosition second = log.Append(Rtti::TypeID::kNull, RecordFlags::kSoft, 1, payload.GetBytes());

    EXPECT_EQ(log.GetNext(first), second);
    EXPECT_EQ(log.GetPrevious(second), first);
    EXPECT_EQ(log.GetPrevious(first), kInvalidLogPosition);
    EXPECT_EQ(log.GetPrevious(log.GetEnd()), second);
    EXPECT_EQ(log.GetPayload(second).size(), payload.GetBytes().size());

    RecordReader reader(log.GetPayload(second));
    festd::string_view text;
    EXPECT_EQ(reader.Read<uint32_t>(), 7u);
    ASSERT_TRUE(reader.ReadString(text));
    EXPECT_EQ(text, "tail");
    EXPECT_FALSE(reader.ReadString(text));

    log.Truncate(second);
    EXPECT_EQ(log.GetEnd(), second);
    log.EvictBefore(second);
    EXPECT_EQ(log.GetByteSize(), 0u);
    EXPECT_EQ(log.GetBegin(), second);
}


TEST(RecordLog, RecordsSpanChunksWithoutMoving)
{
    RecordLog log;
    festd::vector<LogPosition> positions;
    festd::vector<std::byte> filler(16 * 1024, std::byte{ 0x5a });
    const std::byte* first = nullptr;
    for (uint32_t index = 0; index < 200; ++index)
    {
        RecordWriter payload;
        payload.Write(index);
        payload.WriteBytes(filler.data(), filler.size());
        positions.push_back(log.Append(Rtti::TypeID::kNull, RecordFlags::kNone, index, payload.GetBytes()));
        if (index == 0)
            first = log.GetPayload(positions.front()).data();
    }

    // A record larger than a chunk gets a chunk of its own.
    festd::vector<std::byte> large(RecordLog::kChunkByteSize + 100, std::byte{ 0x11 });
    RecordWriter largePayload;
    largePayload.WriteBytes(large.data(), large.size());
    const LogPosition largePosition = log.Append(Rtti::TypeID::kNull, RecordFlags::kNone, 200, largePayload.GetBytes());
    EXPECT_EQ(log.GetPayload(largePosition).size(), large.size());

    LogPosition position = log.GetBegin();
    for (uint32_t index = 0; index < 200; ++index)
    {
        ASSERT_EQ(position, positions[index]);
        RecordReader reader(log.GetPayload(position));
        EXPECT_EQ(reader.Read<uint32_t>(), index);
        EXPECT_EQ(log.GetHeader(position).m_transaction, index);
        position = log.GetNext(position);
    }

    EXPECT_EQ(position, largePosition);
    EXPECT_EQ(log.GetPrevious(largePosition), positions.back());
    EXPECT_EQ(log.GetPayload(positions.front()).data(), first);

    log.Truncate(positions[150]);
    EXPECT_EQ(log.GetEnd(), positions[150]);
    EXPECT_EQ(log.GetPrevious(log.GetEnd()), positions[149]);
    const LogPosition appended = log.Append(Rtti::TypeID::kNull, RecordFlags::kNone, 7, {});
    EXPECT_EQ(appended, positions[150]);
    EXPECT_EQ(log.GetPrevious(appended), positions[149]);

    log.EvictBefore(positions[100]);
    EXPECT_EQ(log.GetBegin(), positions[100]);
    EXPECT_EQ(log.GetPrevious(positions[100]), kInvalidLogPosition);
    RecordReader reader(log.GetPayload(positions[120]));
    EXPECT_EQ(reader.Read<uint32_t>(), 120u);
}


TEST(RecordLog, ValuesRoundTripThroughSerialization)
{
    TransformComponent component{ Transform::Translation(Vector3(1, 2, 3)) };
    RecordWriter writer;
    ASSERT_TRUE(writer.WriteValue(&Rtti::GetType<TransformComponent>(), &component));
    ASSERT_TRUE(writer.WriteValue(nullptr, nullptr));

    RecordReader reader(writer.GetBytes());
    Rtti::Any value;
    ASSERT_TRUE(reader.ReadValue(value));
    ASSERT_NE(value.TryGet<TransformComponent>(), nullptr);
    EXPECT_EQ(value.TryGet<TransformComponent>()->m_local.Translation(), Vector3(1, 2, 3));
    ASSERT_TRUE(reader.ReadValue(value));
    EXPECT_FALSE(value.HasValue());
}


TEST(ValuePathText, ParsesAndFormatsFieldPaths)
{
    TransformComponent component;
    Rtti::ValuePath path;
    festd::string error;
    const Rtti::ValueRef local = ParseValuePath(Rtti::GetType<TransformComponent>(), &component, "local", path, error);
    ASSERT_TRUE(static_cast<bool>(local)) << error.c_str();
    EXPECT_EQ(local.m_value, &component.m_local);
    EXPECT_EQ(path.size(), 1u);

    festd::string text;
    ASSERT_TRUE(FormatValuePath(Rtti::GetType<TransformComponent>(), &component, path, text));
    EXPECT_EQ(text, "local");

    EXPECT_TRUE(static_cast<bool>(ParseValuePath(Rtti::GetType<TransformComponent>(), &component, "m_local", path, error)));
    EXPECT_FALSE(static_cast<bool>(ParseValuePath(Rtti::GetType<TransformComponent>(), &component, "missing", path, error)));
    EXPECT_FALSE(error.empty());
}


TEST_F(CommandFixture, RegistryFindsBuiltinCommands)
{
    const CommandInfo* info = m_host.GetRegistry().Find("component.set");
    ASSERT_NE(info, nullptr);
    EXPECT_EQ(info->m_type, &Rtti::GetType<SetComponentCommand>());
    EXPECT_FALSE(info->m_description.empty());

    const CommandInfo* undo = m_host.GetRegistry().Find("history.undo");
    ASSERT_NE(undo, nullptr);
    EXPECT_TRUE(festd::to_underlying(undo->m_flags & CommandFlags::kNoHistory));
}


TEST_F(CommandFixture, RenderingCommandsNeedAGraphicsSceneAndACamera)
{
    Create(kRoot);
    const LogPosition historyEnd = m_host.GetHistory().GetEnd();

    SetRenderingSettingsCommand settings;
    EXPECT_EQ(Run(std::move(settings)).m_code, ResultCode::kNotFound);

    GetRenderingStatisticsCommand statistics;
    EXPECT_EQ(Run(std::move(statistics)).m_code, ResultCode::kNotFound);

    // The entity has a transform but no camera.
    PlaceCameraCommand place;
    place.m_entity = kRoot;
    EXPECT_FALSE(Run(std::move(place)).IsSuccess());
    EXPECT_EQ(FindCamera(m_host.GetWorld(), Uuid::kNull), nullptr);
    EXPECT_EQ(m_host.GetHistory().GetEnd(), historyEnd);
}


TEST_F(CommandFixture, ComponentEditsUndoAndRedo)
{
    Create(kRoot, Uuid::kNull, false);
    AddComponentCommand add;
    add.m_entity = kRoot;
    add.m_component = Rtti::GetTypeID<TransformComponent>();
    ASSERT_TRUE(Run(std::move(add)).IsSuccess());
    ASSERT_TRUE(SetTranslation(kRoot, Vector3(4, 5, 6)).IsSuccess());
    EXPECT_EQ(GetTranslation(kRoot), Vector3(4, 5, 6));
    EXPECT_EQ(CountTransactions(), 3u);

    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_EQ(GetTranslation(kRoot), Vector3(0, 0, 0));
    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_EQ(m_world.Find(kRoot, false)->FindComponent<const TransformComponent>(), nullptr);

    ASSERT_TRUE(m_host.Redo().IsSuccess());
    ASSERT_TRUE(m_host.Redo().IsSuccess());
    EXPECT_EQ(GetTranslation(kRoot), Vector3(4, 5, 6));
    EXPECT_FALSE(m_host.Redo().IsSuccess());
}


TEST_F(CommandFixture, InteractionsMergeIntoOneTransaction)
{
    Create(kRoot);
    ASSERT_TRUE(SetTranslation(kRoot, Vector3(1, 0, 0)).IsSuccess());

    const InteractionID drag = m_host.BeginInteraction();
    for (int32_t step = 1; step <= 5; ++step)
        ASSERT_TRUE(SetTranslation(kRoot, Vector3(1, static_cast<float>(step), 0), drag).IsSuccess());

    m_host.EndInteraction(drag);
    m_host.Drain();
    EXPECT_EQ(CountTransactions(), 4u);
    EXPECT_EQ(GetTranslation(kRoot), Vector3(1, 5, 0));

    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_EQ(GetTranslation(kRoot), Vector3(1, 0, 0));
}


TEST_F(CommandFixture, EnqueuedCommandsRunWhenDrained)
{
    Create(kRoot);
    RenameEntityCommand rename;
    rename.m_entity = kRoot;
    rename.m_name = Env::Name("Renamed");
    m_host.Enqueue(std::move(rename));
    EXPECT_STREQ(m_world.Find(kRoot, false)->GetName().c_str(), "Entity");

    m_host.Drain();
    EXPECT_STREQ(m_world.Find(kRoot, false)->GetName().c_str(), "Renamed");
    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_STREQ(m_world.Find(kRoot, false)->GetName().c_str(), "Entity");
}


TEST_F(CommandFixture, DestroyUndoRestoresTheSubtreeWithItsIdentities)
{
    Create(kRoot);
    Create(kChild, kRoot);
    ASSERT_TRUE(SetTranslation(kChild, Vector3(0, 2, 0)).IsSuccess());

    DestroyEntityCommand destroy;
    destroy.m_entity = kRoot;
    ASSERT_TRUE(Run(std::move(destroy)).IsSuccess());
    EXPECT_EQ(m_world.Find(kRoot, false), nullptr);
    EXPECT_EQ(m_world.Find(kChild, false), nullptr);

    ASSERT_TRUE(m_host.Undo().IsSuccess());
    const Framework::Entity* root = m_world.Find(kRoot, false);
    const Framework::Entity* child = m_world.Find(kChild, false);
    ASSERT_NE(root, nullptr);
    ASSERT_NE(child, nullptr);
    EXPECT_EQ(child->GetParent(), root);
    EXPECT_EQ(GetTranslation(kChild), Vector3(0, 2, 0));

    ASSERT_TRUE(m_host.Redo().IsSuccess());
    EXPECT_EQ(m_world.Find(kChild, false), nullptr);
}


TEST_F(CommandFixture, HierarchyAndActivationUndo)
{
    Create(kRoot);
    Create(kChild);

    SetParentCommand parent;
    parent.m_entity = kChild;
    parent.m_parent = kRoot;
    ASSERT_TRUE(Run(std::move(parent)).IsSuccess());
    EXPECT_EQ(m_world.Find(kChild, false)->GetParent(), m_world.Find(kRoot, false));

    SetParentCommand cycle;
    cycle.m_entity = kRoot;
    cycle.m_parent = kChild;
    EXPECT_EQ(Run(std::move(cycle)).m_code, ResultCode::kInvalidArguments);

    SetActiveCommand deactivate;
    deactivate.m_entity = kChild;
    deactivate.m_active = false;
    ASSERT_TRUE(Run(std::move(deactivate)).IsSuccess());
    EXPECT_FALSE(m_world.Find(kChild, false)->IsActive());

    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_TRUE(m_world.Find(kChild, false)->IsActive());
    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_EQ(m_world.Find(kChild, false)->GetParent(), nullptr);
}


TEST_F(CommandFixture, FailedCommandsLeaveNoTransaction)
{
    Create(kRoot);
    const uint32_t transactions = CountTransactions();

    EXPECT_EQ(SetTranslation(kChild, Vector3(1, 1, 1)).m_code, ResultCode::kNotFound);

    SetComponentCommand wrongType;
    wrongType.m_entity = kRoot;
    wrongType.m_component = Rtti::GetTypeID<TransformComponent>();
    wrongType.m_path = "local";
    wrongType.m_value.Emplace<Vector3>(Vector3(1, 1, 1));
    EXPECT_FALSE(Run(std::move(wrongType)).IsSuccess());

    EXPECT_EQ(CountTransactions(), transactions);
    EXPECT_FALSE(m_host.GetLastError().empty());
}


TEST_F(CommandFixture, SelectionChangesDoNotMakeTheWorldDirty)
{
    Create(kRoot);
    m_host.GetHistory().MarkSaved();
    EXPECT_FALSE(m_host.GetHistory().IsDirty());

    SetSelectionCommand select;
    select.m_entities.push_back(kRoot);
    ASSERT_TRUE(Run(std::move(select)).IsSuccess());
    EXPECT_EQ(m_host.GetSelection().GetPrimary(), kRoot);
    EXPECT_FALSE(m_host.GetHistory().IsDirty());

    ASSERT_TRUE(SetTranslation(kRoot, Vector3(3, 0, 0)).IsSuccess());
    EXPECT_TRUE(m_host.GetHistory().IsDirty());

    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_FALSE(m_host.GetHistory().IsDirty());
    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_EQ(m_host.GetSelection().GetPrimary(), Uuid::kNull);
}


TEST_F(CommandFixture, ByteBudgetEvictsTheOldestTransactions)
{
    Create(kRoot);
    for (int32_t step = 0; step < 32; ++step)
        ASSERT_TRUE(SetTranslation(kRoot, Vector3(static_cast<float>(step), 0, 0)).IsSuccess());

    const uint64_t size = m_host.GetHistory().GetByteSize();
    m_host.GetHistory().SetByteBudget(size / 4);
    EXPECT_LE(m_host.GetHistory().GetByteSize(), size / 4);

    uint32_t undone = 0;
    while (m_host.Undo().IsSuccess())
        ++undone;

    EXPECT_GT(undone, 0u);
    EXPECT_LT(undone, 34u);
    EXPECT_NE(GetTranslation(kRoot), Vector3(31, 0, 0));
}


TEST_F(CommandFixture, FailedEditsKeepTheRedoHistory)
{
    Create(kRoot);
    ASSERT_TRUE(SetTranslation(kRoot, Vector3(2, 0, 0)).IsSuccess());
    ASSERT_TRUE(m_host.Undo().IsSuccess());

    EXPECT_EQ(SetTranslation(kChild, Vector3(1, 1, 1)).m_code, ResultCode::kNotFound);
    EXPECT_TRUE(m_host.GetHistory().CanRedo());

    ASSERT_TRUE(m_host.Redo().IsSuccess());
    EXPECT_EQ(GetTranslation(kRoot), Vector3(2, 0, 0));
}


TEST_F(CommandFixture, FailedUndoRevertsItsOpsAndKeepsTheCursor)
{
    Create(kRoot);
    m_host.BeginTransaction(Source::kTest, Env::Name("Edit"));

    RenameEntityCommand rename;
    rename.m_entity = kRoot;
    rename.m_name = Env::Name("Renamed");
    ASSERT_TRUE(Run(std::move(rename)).IsSuccess());
    ASSERT_TRUE(SetTranslation(kRoot, Vector3(3, 0, 0)).IsSuccess());
    m_host.EndTransaction();

    // Removing the component behind the history's back makes undoing the translation fail.
    Framework::EntityCommandList commands(m_world);
    commands.RemoveComponent<TransformComponent>(m_world.Find(kRoot, false)->GetID());
    ASSERT_TRUE(m_world.Apply(std::move(commands)));

    const uint32_t transactions = CountTransactions();
    EXPECT_FALSE(m_host.Undo().IsSuccess());
    EXPECT_EQ(CountTransactions(), transactions);
    EXPECT_STREQ(m_world.Find(kRoot, false)->GetName().c_str(), "Renamed");
}


TEST_F(CommandFixture, AttachingDiscardsQueuedRequests)
{
    Create(kRoot);
    RenameEntityCommand rename;
    rename.m_entity = kRoot;
    rename.m_name = Env::Name("Renamed");
    m_host.Enqueue(std::move(rename));

    m_host.Detach();
    m_host.Attach(m_world);
    m_host.Drain();
    EXPECT_STREQ(m_world.Find(kRoot, false)->GetName().c_str(), "Entity");
}


TEST_F(CommandFixture, UnknownRegistriesAreRejected)
{
    CreateEntityCommand command;
    command.m_name = Env::Name("Entity");
    command.m_uuid = kRoot;
    command.m_registry = Uuid::Random();
    EXPECT_FALSE(Run(std::move(command)).IsSuccess());
    EXPECT_EQ(m_world.Find(kRoot, false), nullptr);
}


TEST_F(CommandFixture, DestroyUndoKeepsTheRequestedActivation)
{
    Create(kRoot);
    Create(kChild, kRoot);

    SetActiveCommand deactivate;
    deactivate.m_entity = kRoot;
    deactivate.m_active = false;
    ASSERT_TRUE(Run(std::move(deactivate)).IsSuccess());
    ASSERT_FALSE(m_world.Find(kChild, false)->IsActive());
    ASSERT_TRUE(m_world.Find(kChild, false)->WantsActive());

    DestroyEntityCommand destroy;
    destroy.m_entity = kRoot;
    ASSERT_TRUE(Run(std::move(destroy)).IsSuccess());
    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_FALSE(m_world.Find(kRoot, false)->WantsActive());
    EXPECT_TRUE(m_world.Find(kChild, false)->WantsActive());

    // Reactivating the root publishes the child again.
    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_TRUE(m_world.Find(kRoot, false)->IsActive());
    EXPECT_TRUE(m_world.Find(kChild, false)->IsActive());
}


namespace
{
    struct CountingBuilder final : public AssetBuildService
    {
        uint32_t m_builds = 0;
        IO::Path m_lastAsset;

        bool BuildAsset(const IO::Path& assetFile) override
        {
            ++m_builds;
            m_lastAsset = assetFile;
            return true;
        }
    };
} // namespace


TEST_F(CommandFixture, SaveWritesTheAuthoredWorldIntoItsAsset)
{
    Create(kRoot);
    Create(kChild, kRoot);
    ASSERT_TRUE(SetTranslation(kChild, Vector3(1, 2, 3)).IsSuccess());

    const IO::Path directory = IO::Path(FE_DEVTOOLS_TEST_OUTPUT) / Fmt::Format("{}", Uuid::Random());
    ASSERT_EQ(IO::Directory::Create(directory), IO::ResultCode::kSuccess);
    const IO::Path path = directory / "World.asset";

    Framework::EntityWorldAsset source;
    source.m_systems.push_back(Uuid::Random());

    IO::AssetFile file;
    IO::AssetFileArtifact& artifact = file.m_artifacts.emplace_back();
    artifact.m_name = "World";
    artifact.m_assetId = Uuid::Random();
    artifact.m_assetTypeId = Rtti::GetTypeID<Framework::EntityWorldAsset>();
    artifact.m_buildSettings.Emplace<Framework::EntityWorldAsset>(source);
    ASSERT_TRUE(IO::SaveAssetDefinition(path, file));

    CountingBuilder builder;
    m_host.SetAssetBuildService(&builder);
    m_host.GetWorld().SetSource(path, artifact.m_assetId, source);
    EXPECT_TRUE(m_host.GetHistory().IsDirty());

    ASSERT_TRUE(Run(SaveWorldCommand{}).IsSuccess()) << m_host.GetLastError().data();
    EXPECT_FALSE(m_host.GetHistory().IsDirty());
    EXPECT_EQ(builder.m_builds, 1u);
    EXPECT_EQ(builder.m_lastAsset, path);

    IO::AssetFile saved;
    ASSERT_TRUE(IO::LoadAssetDefinition(path, saved));
    ASSERT_EQ(saved.m_artifacts.size(), 1u);
    const auto* definition = saved.m_artifacts.front().m_buildSettings.TryGet<Framework::EntityWorldAsset>();
    ASSERT_NE(definition, nullptr);
    EXPECT_EQ(definition->m_systems, source.m_systems);
    ASSERT_EQ(definition->m_registries.size(), 1u);
    EXPECT_EQ(definition->m_registries.front().m_key, m_registry.GetKey());

    const auto& entities = definition->m_registries.front().m_entities.m_entities;
    ASSERT_EQ(entities.size(), 2u);
    EXPECT_EQ(entities[0].m_uuid, kRoot);
    EXPECT_EQ(entities[1].m_uuid, kChild);
    EXPECT_EQ(entities[1].m_parentUuid, kRoot);
    const auto* transform = entities[1].m_components.front().TryGet<TransformComponent>();
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(transform->m_local.Translation(), Vector3(1, 2, 3));

    // Edits after saving make the world dirty until they are undone.
    ASSERT_TRUE(SetTranslation(kChild, Vector3(4, 5, 6)).IsSuccess());
    EXPECT_TRUE(m_host.GetHistory().IsDirty());
    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_FALSE(m_host.GetHistory().IsDirty());
}


TEST_F(CommandFixture, SaveRequiresASourceAsset)
{
    Create(kRoot);
    EXPECT_FALSE(Run(SaveWorldCommand{}).IsSuccess());
    EXPECT_TRUE(m_host.GetHistory().IsDirty());
}
