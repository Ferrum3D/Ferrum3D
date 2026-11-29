#include <AssetBuilder/AssetFile.h>
#include <AssetBuilder/AssetPipeline.h>
#include <AssetBuilder/Reflection.gen.h>
#include <DevTools/BuiltinCommands.h>
#include <DevTools/CommandHost.h>
#include <GameFramework/Components/TransformComponents.h>
#include <GameFramework/Reflection.gen.h>
#include <gtest/gtest.h>

using namespace FE;

namespace
{
    struct PipelineBuilder final : public Commands::AssetBuildService
    {
        IO::Path m_outputDirectory;
        festd::vector<IO::AssetID> m_published;

        bool BuildAsset(const IO::Path& assetFile) override
        {
            AssetBuilder::BuildAssetSettings settings;
            settings.m_assetFile = assetFile;
            settings.m_outputDirectory = m_outputDirectory;
            settings.m_publishedProducts = &m_published;
            return AssetBuilder::BuildAsset(settings);
        }
    };
} // namespace


TEST(EditorWorldSaving, SavedWorldsBuildWithTheAssetPipeline)
{
    CallLinkerAnchor_AssetBuilder();
    CallLinkerAnchor_GameFramework();

    const IO::Path directory = IO::Path(FE_EDITOR_TEST_OUTPUT) / Fmt::Format("{}", Uuid::Random());
    ASSERT_EQ(IO::Directory::Create(directory), IO::ResultCode::kSuccess);
    const IO::Path path = directory / "World.asset";
    ASSERT_TRUE(AssetBuilder::ImportAsset({ {}, path, Rtti::GetTypeID<Framework::EntityWorldAsset>() }));

    AssetBuilder::AssetFile file;
    ASSERT_TRUE(AssetBuilder::LoadAssetFile(path, file));
    ASSERT_FALSE(file.m_artifacts.empty());
    const IO::AssetID worldID = file.m_artifacts.front().m_assetId;

    Framework::EntityWorld world;
    ASSERT_TRUE(world.Components().Register<GameFramework::TransformComponent>());
    world.CreateRegistry(Uuid::Random());

    Commands::CommandHost host;
    PipelineBuilder builder;
    builder.m_outputDirectory = directory;
    host.SetAssetBuildService(&builder);
    host.Attach(world);
    host.GetWorld().SetSource(path, worldID, Framework::EntityWorldAsset{});

    const Uuid entity = Uuid::Random();
    Commands::CreateEntityCommand create;
    create.m_name = Env::Name("Saved");
    create.m_uuid = entity;
    ASSERT_TRUE(host.Execute(create).IsSuccess());

    Commands::AddComponentCommand add;
    add.m_entity = entity;
    add.m_component = Rtti::GetTypeID<GameFramework::TransformComponent>();
    ASSERT_TRUE(host.Execute(add).IsSuccess());

    Commands::SaveWorldCommand save;
    ASSERT_TRUE(host.Execute(save).IsSuccess()) << host.GetLastError().data();
    EXPECT_NE(festd::find(builder.m_published, worldID), builder.m_published.end());

    AssetBuilder::AssetFile saved;
    ASSERT_TRUE(AssetBuilder::LoadAssetFile(path, saved));
    const auto* definition = saved.m_artifacts.front().m_buildSettings.TryGet<Framework::EntityWorldAsset>();
    ASSERT_NE(definition, nullptr);
    ASSERT_EQ(definition->m_registries.size(), 1u);
    ASSERT_EQ(definition->m_registries.front().m_entities.m_entities.size(), 1u);
    EXPECT_EQ(definition->m_registries.front().m_entities.m_entities.front().m_name, "Saved");

    host.Detach();
}
