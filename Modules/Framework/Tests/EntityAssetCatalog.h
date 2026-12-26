#pragma once
#include <AssetBuilder/AssetFile.h>
#include <AssetBuilder/AssetPipeline.h>
#include <Core/IO/AssetManager.h>
#include <Core/Strings/Format.h>
#include <Core/Threading/Thread.h>
#include <gtest/gtest.h>

namespace FE::Framework::Tests
{
    //! A catalog in the build tree for assets built from values.
    struct EntityAssetCatalog final
    {
        IO::Path m_directory = IO::Path(FE_ENTITY_ASSET_TEST_OUTPUT) / Fmt::Format("{}", Uuid::Random());

        template<class T>
        IO::AssetID Build(const char* name, const T& value) const
        {
            const IO::Path path = m_directory / name;
            EXPECT_TRUE(AssetBuilder::ImportAsset({ {}, path, Rtti::GetTypeID<T>() }));
            AssetBuilder::AssetFile file;
            EXPECT_TRUE(AssetBuilder::LoadAssetFile(path, file));
            auto& artifact = file.m_artifacts.front();
            artifact.m_buildSettings.Emplace<T>(value);
            const auto id = artifact.m_assetId;
            EXPECT_TRUE(AssetBuilder::SaveAssetFile(path, file));
            // Reimport preserves the authored value and discovers nested links through its generated serializer.
            EXPECT_TRUE(AssetBuilder::ImportAsset({ {}, path, Rtti::GetTypeID<T>() }));
            EXPECT_TRUE(AssetBuilder::BuildAsset({ path, {}, m_directory }));
            return id;
        }
    };


    //! Assets only make progress in AssetManager::Tick, so the ones that entities wait for stay pending until this is called.
    template<class T>
    void FinishLoading(const IO::AssetID id)
    {
        const IO::Asset<T> asset = IO::AssetManager::Load<T>(id);
        for (uint32_t iteration = 0; iteration < 5000 && asset.GetState() == IO::AssetState::kLoading; ++iteration)
        {
            IO::AssetManager::Tick();
            Threading::Sleep(1);
        }

        EXPECT_EQ(asset.GetState(), IO::AssetState::kReady) << asset.GetError().data();
    }


    //! Unload the assets nobody uses and compare the number of the remaining ones.
    inline void ExpectAssetCount(const uint32_t count)
    {
        for (uint32_t iteration = 0; iteration < 5000; ++iteration)
        {
            IO::AssetManager::Tick();
            if (IO::AssetManager::GetAssetCountForTests() <= count)
                break;

            Threading::Sleep(1);
        }

        EXPECT_EQ(IO::AssetManager::GetAssetCountForTests(), count);
    }
} // namespace FE::Framework::Tests
