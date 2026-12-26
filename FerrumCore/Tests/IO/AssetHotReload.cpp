#include <Core/IO/Artifact.h>
#include <Core/IO/AssetManager.h>
#include <Core/IO/FileStream.h>
#include <Core/IO/MemoryStream.h>
#include <Core/Math/Uuid.h>
#include <Core/Serialization/JsonSerialization.h>
#include <Core/Serialization/Serialization.h>
#include <Core/Threading/Thread.h>
#include <IO/AssetTestTypes.h>
#include <gtest/gtest.h>

namespace FE::IO::Tests
{
    namespace
    {
        const AssetID kLeaf("21212121-2121-4121-8121-212121212121");
        const AssetID kRoot("23232323-2323-4323-8323-232323232323");
        const AssetID kUnloaded("25252525-2525-4525-8525-252525252525");


        template<class T>
        festd::pmr::vector<std::byte> ToJson(const T& value)
        {
            festd::pmr::vector<std::byte> bytes;
            WriteOnlyVectorStream stream(bytes);
            Serialization::JsonFormat format;
            Serialization::SerializationContext context(&stream, format);
            EXPECT_EQ(context.Store(value), Serialization::ResultCode::kSuccess);
            return bytes;
        }


        void WriteBytes(const Path& path, const festd::span<const std::byte> bytes)
        {
            ASSERT_EQ(Directory::CreateParent(path), ResultCode::kSuccess);

            auto stream = FileStream::Open(path, OpenMode::kCreate);
            ASSERT_TRUE(stream);
            ASSERT_EQ(stream.value()->WriteFromBuffer(bytes.data(), bytes.size()), bytes.size());
            stream.value()->Close();
        }


        //! Replace a file atomically, like the asset builder publishes metadata.
        void ReplaceBytes(const Path& path, const festd::span<const std::byte> bytes)
        {
            Path temporaryPath = path;
            temporaryPath.append(".tmp");
            WriteBytes(temporaryPath, bytes);
            ASSERT_EQ(File::Replace(temporaryPath, path), ResultCode::kSuccess);
        }


        void RemoveDirectoryTree(const Path& root)
        {
            festd::vector<Path> files;
            festd::vector<Path> directories;
            Directory::TraverseRecursively(root, [&files, &directories](const DirectoryEntry& entry) {
                if (Bit::AnySet(entry.m_attributes, FileAttributeFlags::kDirectory))
                    directories.push_back(Path{ entry.m_path });
                else
                    files.push_back(Path{ entry.m_path });

                return true;
            });

            for (const Path& file : files)
                File::Delete(file);

            for (auto iter = directories.rbegin(); iter != directories.rend(); ++iter)
                Directory::Delete(*iter);

            Directory::Delete(root);
        }


        festd::pmr::vector<std::byte> Compress(const festd::span<const std::byte> bytes, const Compression::Method method)
        {
            const Compression::Compressor compressor = Compression::Compressor::Create(method);
            festd::pmr::vector<std::byte> result;
            result.resize(static_cast<uint32_t>(compressor.GetBounds(bytes.size())));
            const Compression::CompressionResult compressed =
                compressor.Compress(bytes.data(), bytes.size(), result.data(), result.size());
            EXPECT_EQ(compressed.m_result, Compression::ResultCode::kSuccess);
            result.resize(static_cast<uint32_t>(compressed.m_compressedSize));
            return result;
        }


        //! Records the order in which assets load and the dependency they load with.
        struct ReloadStreamer final : public Streamer
        {
            ReloadStreamer()
            {
                AssetManager::RegisterStreamer(Rtti::GetTypeID<SyntheticAsset>(), this);
            }

            AssetLoadStatus BeginLoad(const ArtifactRecord& artifact, void* asset) override
            {
                const auto* object = static_cast<const SyntheticAsset*>(asset);
                const Asset<SyntheticAsset> dependency = AssetManager::Find(object->m_dependency);
                m_loads.push_back({ artifact.m_assetId, object->m_value, dependency ? dependency->m_value : 0 });
                return AssetLoadStatus::kSucceeded;
            }

            bool ReloadsWithDependency(const Rtti::TypeID dependencyTypeId) const override
            {
                EXPECT_EQ(dependencyTypeId, Rtti::GetTypeID<SyntheticAsset>());
                return m_reloadsWithDependency;
            }

            struct Load final
            {
                AssetID m_assetId;
                uint32_t m_value = 0;
                uint32_t m_dependencyValue = 0;
            };

            bool m_reloadsWithDependency = true;
            festd::vector<Load> m_loads;
        };


        //! A temporary catalog with an asset manager that watches it.
        struct AssetHotReloadTest : testing::Test
        {
            void SetUp() override
            {
                m_root = Directory::GetExecutableDirectory() / Fmt::FixedFormat("AssetHotReloadTests/{}", Uuid::Random());
                ASSERT_EQ(Directory::Create(m_root / "artifacts"), ResultCode::kSuccess);
                ArtifactStore::SetCatalogSource(m_root);
                AssetManager::Init();
            }

            void TearDown() override
            {
                AssetManager::Shutdown();
                m_streamer.reset();
                ArtifactStore::SetCatalogSource(Path(FE_CORE_TEST_SOURCE_DIR) / "Fixtures/Artifacts");
                RemoveDirectoryTree(m_root);
            }

            ReloadStreamer& AddStreamer()
            {
                m_streamer = festd::make_unique<ReloadStreamer>();
                return *m_streamer;
            }

            //! Publish a SyntheticAsset artifact the way the asset builder does: data first, then metadata.
            ArtifactID Publish(const AssetID assetId, const uint32_t value, const AssetID dependency = AssetID::kNull,
                               const Compression::Method compressionMethod = Compression::Method::kNone)
            {
                SyntheticAsset asset;
                asset.m_value = value;
                asset.m_dependency.SetAssetID(dependency);
                const festd::pmr::vector<std::byte> payload = ToJson(asset);

                festd::pmr::vector<std::byte> data = payload;
                if (compressionMethod != Compression::Method::kNone)
                    data = Compress(payload, compressionMethod);

                const ArtifactID artifactId = Uuid::Random();
                WriteBytes(ArtifactStore::ResolveData(artifactId).m_filePath, data);

                ArtifactChunkRecord chunk;
                chunk.m_compressedSize = data.size();
                chunk.m_uncompressedSize = payload.size();
                chunk.m_compressionMethod = compressionMethod;
                chunk.m_checksum.m_current = Crc32::Compute(payload.data(), payload.size());

                ArtifactPayloadRecord payloadRecord;
                payloadRecord.m_resolvedDataSource.m_byteSize = data.size();
                payloadRecord.m_chunks.push_back(chunk);

                ArtifactRecord record;
                record.m_artifactId = artifactId;
                record.m_assetId = assetId;
                record.m_assetTypeId = Rtti::GetTypeID<SyntheticAsset>();
                record.m_payloads.push_back(std::move(payloadRecord));
                if (dependency.IsValid())
                    record.m_dependencies.push_back({ dependency, Rtti::GetTypeID<SyntheticAsset>(), DependencyKind::kHard });

                ReplaceBytes(ArtifactStore::ResolveMeta(assetId).m_filePath, ToJson(record));
                return artifactId;
            }

            Path m_root;

            // Streamers have to live until shutdown.
            festd::unique_ptr<ReloadStreamer> m_streamer;
        };


        //! Tick long enough for a change that is expected to have no effect to be picked up.
        void TickFor(const uint32_t iterationCount)
        {
            for (uint32_t iteration = 0; iteration < iterationCount; ++iteration)
            {
                AssetManager::Tick();
                Threading::Sleep(5);
            }
        }


        Asset<SyntheticAsset> LoadAndWait(const AssetID assetId)
        {
            Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(assetId);
            (void)WaitUntilLoaded(asset);
            return asset;
        }
    } // namespace


    TEST_F(AssetHotReloadTest, ReplacedMetadataReloadsOnlyLoadedAssets)
    {
        Publish(kLeaf, 1);
        Publish(kUnloaded, 1);
        const Asset<SyntheticAsset> asset = LoadAndWait(kLeaf);
        ASSERT_TRUE(asset);
        ASSERT_EQ(asset->m_value, 1u);

        Publish(kLeaf, 2);
        Publish(kUnloaded, 2);
        ASSERT_TRUE(TickUntil([&asset] {
            return asset->m_value == 2;
        }));
        EXPECT_EQ(asset.GetVersion(), 2);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kUnloaded), 0);
    }


    TEST_F(AssetHotReloadTest, ReplacedDataFileReloadsTheAsset)
    {
        const ArtifactID artifactId = Publish(kLeaf, 1);
        const Asset<SyntheticAsset> asset = LoadAndWait(kLeaf);
        ASSERT_TRUE(asset);

        // Restoring the same bytes, e.g. from version control, must still reach the runtime.
        SyntheticAsset content;
        content.m_value = 1;
        ReplaceBytes(ArtifactStore::ResolveData(artifactId).m_filePath, ToJson(content));
        EXPECT_TRUE(TickUntil([&asset] {
            return asset.GetVersion() == 2;
        }));
        EXPECT_EQ(asset->m_value, 1u);
    }


    TEST_F(AssetHotReloadTest, BrokenMetadataKeepsTheCurrentObjectUntilFixed)
    {
        Publish(kLeaf, 1);
        const Asset<SyntheticAsset> asset = LoadAndWait(kLeaf);
        ASSERT_TRUE(asset);

        constexpr festd::string_view kGarbage = "not metadata";
        ReplaceBytes(ArtifactStore::ResolveMeta(kLeaf).m_filePath,
                     festd::span{ reinterpret_cast<const std::byte*>(kGarbage.data()), kGarbage.size() });
        ASSERT_TRUE(TickUntil([] {
            return AssetManager::GetLoadCountForTests(kLeaf) == 2;
        }));
        TickFor(50);
        ASSERT_TRUE(asset);
        EXPECT_EQ(asset.GetVersion(), 1);
        EXPECT_EQ(asset->m_value, 1u);

        Publish(kLeaf, 3);
        EXPECT_TRUE(TickUntil([&asset] {
            return asset->m_value == 3;
        }));
    }


    TEST_F(AssetHotReloadTest, DependentsReloadAfterTheirDependency)
    {
        ReloadStreamer& streamer = AddStreamer();
        Publish(kLeaf, 1);
        Publish(kRoot, 10, kLeaf);
        const Asset<SyntheticAsset> root = LoadAndWait(kRoot);
        ASSERT_TRUE(root);
        streamer.m_loads.clear();

        Publish(kLeaf, 2);
        ASSERT_TRUE(TickUntil([&root] {
            return root.GetVersion() == 2;
        }));

        ASSERT_EQ(streamer.m_loads.size(), 2u);
        EXPECT_EQ(streamer.m_loads[0].m_assetId, kLeaf);
        EXPECT_EQ(streamer.m_loads[1].m_assetId, kRoot);
        EXPECT_EQ(streamer.m_loads[1].m_dependencyValue, 2u);
        EXPECT_EQ(root->m_value, 10u);
    }


    TEST_F(AssetHotReloadTest, DependentsStayLoadedUnlessTheirStreamerAsks)
    {
        ReloadStreamer& streamer = AddStreamer();
        streamer.m_reloadsWithDependency = false;
        Publish(kLeaf, 1);
        Publish(kRoot, 10, kLeaf);
        const Asset<SyntheticAsset> root = LoadAndWait(kRoot);
        ASSERT_TRUE(root);

        Publish(kLeaf, 2);
        ASSERT_TRUE(TickUntil([&root] {
            return AssetManager::Find(root->m_dependency)->m_value == 2;
        }));
        TickFor(50);
        EXPECT_EQ(root.GetVersion(), 1);
    }


    TEST_F(AssetHotReloadTest, DependentChangedWithItsDependencyReloadsOnceAfterIt)
    {
        ReloadStreamer& streamer = AddStreamer();
        Publish(kLeaf, 1);
        Publish(kRoot, 10, kLeaf);
        const Asset<SyntheticAsset> root = LoadAndWait(kRoot);
        ASSERT_TRUE(root);
        streamer.m_loads.clear();

        // The dependent is published first, so a naive reload would load it with the old dependency.
        Publish(kRoot, 20, kLeaf);
        Publish(kLeaf, 2);
        ASSERT_TRUE(TickUntil([&root] {
            return root->m_value == 20;
        }));
        TickFor(100);

        EXPECT_EQ(root.GetVersion(), 2);
        ASSERT_EQ(streamer.m_loads.size(), 2u);
        EXPECT_EQ(streamer.m_loads[0].m_assetId, kLeaf);
        EXPECT_EQ(streamer.m_loads[1].m_assetId, kRoot);
        EXPECT_EQ(streamer.m_loads[1].m_dependencyValue, 2u);
    }


    TEST_F(AssetHotReloadTest, DependencyAddedByAReloadStaysLoaded)
    {
        Publish(kLeaf, 7);
        Publish(kRoot, 1);
        Asset<SyntheticAsset> root = LoadAndWait(kRoot);
        ASSERT_TRUE(root);

        Publish(kRoot, 2, kLeaf);
        ASSERT_TRUE(TickUntil([&root] {
            return root->m_value == 2;
        }));
        TickFor(20);
        {
            const Asset<SyntheticAsset> leaf = AssetManager::Find(root->m_dependency);
            ASSERT_TRUE(leaf);
            EXPECT_EQ(leaf->m_value, 7u);
        }

        // A dependency removed by a reload is unloaded together with the object that referred to it.
        Publish(kRoot, 3);
        ASSERT_TRUE(TickUntil([&root] {
            return root->m_value == 3;
        }));
        AssetManager::Tick();
        EXPECT_FALSE(AssetManager::Find<SyntheticAsset>(kLeaf));
        root.Reset();
        AssetManager::Tick();
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
    }


    TEST_F(AssetHotReloadTest, PinKeepsTheDependenciesOfTheReplacedObject)
    {
        Publish(kLeaf, 7);
        Publish(kRoot, 1, kLeaf);
        const Asset<SyntheticAsset> root = LoadAndWait(kRoot);
        ASSERT_TRUE(root);

        AssetPin pin{ root };
        Publish(kRoot, 2);
        ASSERT_TRUE(TickUntil([&root] {
            return root->m_value == 2;
        }));
        TickFor(5);
        EXPECT_EQ(pin->m_value, 1u);
        EXPECT_TRUE(AssetManager::Find(pin->m_dependency));

        pin.Reset();
        AssetManager::Tick();
        EXPECT_FALSE(AssetManager::Find<SyntheticAsset>(kLeaf));
        EXPECT_EQ(root->m_value, 2u);
    }


    TEST_F(AssetHotReloadTest, ReloadThatAddsACycleKeepsTheCurrentObject)
    {
        Publish(kLeaf, 1);
        Publish(kRoot, 10, kLeaf);
        Asset<SyntheticAsset> root = LoadAndWait(kRoot);
        ASSERT_TRUE(root);

        Publish(kLeaf, 2, kRoot);
        ASSERT_TRUE(TickUntil([] {
            return AssetManager::GetLoadCountForTests(kLeaf) == 2;
        }));
        TickFor(50);
        EXPECT_EQ(AssetManager::Find(root->m_dependency)->m_value, 1u);
        root.Reset();
        AssetManager::Tick();
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
    }


    TEST_F(AssetHotReloadTest, ErrorsContainTheWholeDependencyPath)
    {
        Publish(kRoot, 1, kLeaf);
        Publish(kLeaf, 1, kUnloaded);
        const Asset<SyntheticAsset> root = LoadAndWait(kRoot);
        ASSERT_EQ(root.GetState(), AssetState::kFailed);

        const festd::fixed_string path = Fmt::FixedFormat("{} -> {} -> {}: ", kRoot, kLeaf, kUnloaded);
        EXPECT_TRUE(root.GetError().starts_with(path)) << root.GetError().data();
    }


    TEST_F(AssetHotReloadTest, ReloadThatReversesADependencyIsRetried)
    {
        Publish(kLeaf, 1);
        Publish(kRoot, 10, kLeaf);
        const Asset<SyntheticAsset> root = LoadAndWait(kRoot);
        const Asset<SyntheticAsset> leaf = AssetManager::Load<SyntheticAsset>(kLeaf);
        ASSERT_TRUE(root && leaf);

        // The leaf reloads first and forms a cycle with the current version of the root.
        Publish(kLeaf, 2, kRoot);
        Publish(kRoot, 20);
        EXPECT_TRUE(TickUntil([&root, &leaf] {
            return root->m_value == 20 && leaf->m_value == 2;
        }));
        TickFor(50);
        EXPECT_EQ(leaf.GetVersion(), 2);
        EXPECT_EQ(root.GetVersion(), 2);
    }


    TEST_F(AssetHotReloadTest, LoadsMoreCompressedAssetsThanThereAreFibers)
    {
        constexpr uint32_t kAssetCount = 192;
        festd::vector<Asset<SyntheticAsset>> assets;
        festd::vector<AssetID> assetIds;
        for (uint32_t index = 0; index < kAssetCount; ++index)
        {
            assetIds.push_back(Uuid::Random());
            Publish(assetIds.back(), index, AssetID::kNull, Compression::Method::kZstd);
        }

        for (const AssetID assetId : assetIds)
            assets.push_back(AssetManager::Load<SyntheticAsset>(assetId));

        for (uint32_t index = 0; index < kAssetCount; ++index)
        {
            ASSERT_EQ(WaitUntilLoaded(assets[index]), AssetState::kReady) << assets[index].GetError().data();
            EXPECT_EQ(assets[index]->m_value, index);
        }
    }


    TEST_F(AssetHotReloadTest, FailedAssetIsLoadedAgainOnceNobodyUsesIt)
    {
        Asset<SyntheticAsset> asset = LoadAndWait(kLeaf);
        ASSERT_EQ(asset.GetState(), AssetState::kFailed);

        // The failed asset still has a user, which must not see it change.
        Publish(kLeaf, 5);
        Asset<SyntheticAsset> second = AssetManager::Load<SyntheticAsset>(kLeaf);
        EXPECT_EQ(second.GetState(), AssetState::kFailed);

        // No tick happens between the last release and the next load.
        second.Reset();
        asset.Reset();
        asset = AssetManager::Load<SyntheticAsset>(kLeaf);
        EXPECT_EQ(asset.GetState(), AssetState::kLoading);
        ASSERT_EQ(WaitUntilLoaded(asset), AssetState::kReady) << asset.GetError().data();
        EXPECT_EQ(asset->m_value, 5u);

        asset.Reset();
        AssetManager::Tick();
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
    }


    TEST_F(AssetHotReloadTest, FailedAssetCanBeLoadedAfterItIsFixed)
    {
        Asset<SyntheticAsset> asset = LoadAndWait(kLeaf);
        ASSERT_EQ(asset.GetState(), AssetState::kFailed);

        asset.Reset();
        AssetManager::Tick();
        Publish(kLeaf, 5);
        asset = LoadAndWait(kLeaf);
        ASSERT_TRUE(asset) << asset.GetError().data();
        EXPECT_EQ(asset->m_value, 5u);
    }
} // namespace FE::IO::Tests
