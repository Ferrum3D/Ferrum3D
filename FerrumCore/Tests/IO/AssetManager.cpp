#include <Core/IO/Artifact.h>
#include <Core/IO/AssetManager.h>
#include <Core/Jobs/WaitGroup.h>
#include <Core/Threading/Thread.h>
#include <IO/AssetTestTypes.h>
#include <gtest/gtest.h>
#include <thread>

namespace FE::IO::Tests
{
    namespace
    {
        const AssetID kBadPayload("11111111-1111-4111-8111-111111111111");
        const AssetID kChain("22222222-2222-4222-8222-222222222222");
        const AssetID kDiamond("33333333-3333-4333-8333-333333333333");
        const AssetID kSoft("88888888-8888-4888-8888-888888888888");
        const AssetID kFixtureLeaf("12121212-1212-4212-8212-121212121212");
        const AssetID kFixtureRoot("13131313-1313-4313-8313-131313131313");
        const AssetID kCycleA("14141414-1414-4414-8414-141414141414");
        const AssetID kCycleB("15151515-1515-4515-8515-151515151515");
        const AssetID kSelfCycle("16161616-1616-4616-8616-161616161616");
        const AssetID kMissingPathRoot("17171717-1717-4717-8717-171717171717");
        const AssetID kMissing("99999999-9999-4999-8999-999999999999");


        //! Records the calls of the asset manager; the results can be changed by tests.
        struct TestStreamer final : public Streamer
        {
            TestStreamer()
            {
                AssetManager::RegisterStreamer(Rtti::GetTypeID<SyntheticAsset>(), this);
            }

            AssetLoadStatus BeginLoad(const ArtifactRecord& artifact, void* asset) override
            {
                EXPECT_TRUE(Threading::IsMainThread());
                ++m_beginCount;

                const auto* object = static_cast<const SyntheticAsset*>(asset);
                if (object->m_dependency.GetAssetID().IsValid())
                    m_hadMissingDependency |= !AssetManager::Find(object->m_dependency);

                EXPECT_TRUE(artifact.m_assetId.IsValid());
                return m_beginStatus;
            }

            AssetLoadStatus PollLoad(void* asset) override
            {
                EXPECT_TRUE(Threading::IsMainThread() && asset);
                ++m_pollCount;
                return m_pollStatus;
            }

            bool Unload(const ArtifactRecord& artifact, void* asset, const AssetUnloadMode mode) override
            {
                EXPECT_TRUE(Threading::IsMainThread() && asset);
                if (m_isBusy && mode == AssetUnloadMode::kDeferred)
                {
                    ++m_busyUnloadCount;
                    return false;
                }

                ++m_unloadCount;
                m_unloadedAssets.push_back(artifact.m_assetId);
                if (m_onUnload)
                    m_onUnload();

                return true;
            }

            void Tick() override
            {
                ++m_tickCount;
            }

            AssetLoadStatus m_beginStatus = AssetLoadStatus::kSucceeded;
            AssetLoadStatus m_pollStatus = AssetLoadStatus::kSucceeded;
            bool m_isBusy = false;
            bool m_hadMissingDependency = false;
            uint32_t m_beginCount = 0;
            uint32_t m_pollCount = 0;
            uint32_t m_unloadCount = 0;
            uint32_t m_busyUnloadCount = 0;
            uint32_t m_tickCount = 0;
            festd::vector<AssetID> m_unloadedAssets;
            festd::fixed_function<48, void()> m_onUnload;
        };


        //! Stops loading jobs before they read files until it is opened.
        struct LoadBarrier final
        {
            explicit LoadBarrier(const uint32_t jobCount = 1)
                : m_entered(WaitGroup::Create(jobCount))
                , m_resume(WaitGroup::Create())
            {
                AssetManager::SetLoadBarrierForTests(m_entered.Get(), m_resume.Get());
            }

            void WaitForJobs() const
            {
                m_entered->Wait();
                AssetManager::SetLoadBarrierForTests(nullptr, nullptr);
            }

            void Open() const
            {
                m_resume->Signal();
            }

            Rc<WaitGroup> m_entered;
            Rc<WaitGroup> m_resume;
        };


        void InitAssetManager()
        {
            ArtifactStore::SetCatalogSource(Path(FE_CORE_TEST_SOURCE_DIR) / "Fixtures/Artifacts");
            AssetManager::Init();
        }


        struct AssetManagerTest : public testing::Test
        {
            void SetUp() override
            {
                InitAssetManager();
            }

            void TearDown() override
            {
                AssetManager::SetLoadBarrierForTests(nullptr, nullptr);
                AssetManager::Shutdown();
            }

            // Streamers have to be registered until shutdown, so the fixture owns them.
            festd::unique_ptr<TestStreamer> m_streamer;

            TestStreamer& AddStreamer()
            {
                m_streamer = festd::make_unique<TestStreamer>();
                return *m_streamer;
            }
        };
    } // namespace


    TEST_F(AssetManagerTest, LoadsAnAssetWithItsHardDependencies)
    {
        TestStreamer& streamer = AddStreamer();
        streamer.m_beginStatus = AssetLoadStatus::kPending;

        const Asset<SyntheticAsset> root = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        EXPECT_TRUE(root.IsValid());
        EXPECT_EQ(root.GetAssetID(), kFixtureRoot);
        EXPECT_EQ(root.GetState(), AssetState::kLoading);
        EXPECT_EQ(root.GetVersion(), 0);
        EXPECT_FALSE(root);

        ASSERT_EQ(WaitUntilLoaded(root), AssetState::kReady) << root.GetError().data();
        ASSERT_TRUE(root);
        EXPECT_EQ(root.GetVersion(), 1);
        EXPECT_EQ(root->m_value, 9);

        const Asset<SyntheticAsset> leaf = AssetManager::Find(root->m_dependency);
        ASSERT_TRUE(leaf);
        EXPECT_EQ(leaf.GetAssetID(), kFixtureLeaf);
        EXPECT_EQ(leaf->m_value, 7);
        EXPECT_EQ(streamer.m_beginCount, 2);
        EXPECT_GE(streamer.m_pollCount, 2);
        EXPECT_FALSE(streamer.m_hadMissingDependency);
    }


    TEST_F(AssetManagerTest, FailsHardDependencyCycles)
    {
        for (const AssetID assetId : { kCycleA, kCycleB, kSelfCycle })
        {
            Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(assetId);
            EXPECT_EQ(WaitUntilLoaded(asset), AssetState::kFailed);
            EXPECT_NE(asset.GetError().find("cycle"), asset.GetError().end()) << asset.GetError().data();

            // Assets of a cycle must not keep each other alive.
            asset.Reset();
            EXPECT_TRUE(TickUntil([] {
                return AssetManager::GetAssetCountForTests() == 0;
            }));
        }
    }


    TEST_F(AssetManagerTest, FailsBadPayloads)
    {
        const Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kBadPayload);
        EXPECT_EQ(WaitUntilLoaded(asset), AssetState::kFailed);
        EXPECT_FALSE(asset.GetError().empty());
        EXPECT_EQ(asset.GetVersion(), 0);
    }


    TEST_F(AssetManagerTest, DoesNotLoadSoftDependencies)
    {
        const Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kSoft);
        (void)WaitUntilLoaded(asset);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kSoft), 1);
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 1);
    }


    TEST_F(AssetManagerTest, TypeMismatchOnlyFailsTheMismatchedPointer)
    {
        const Asset<ArtifactRecord> mismatched = AssetManager::Load<ArtifactRecord>(kFixtureLeaf);
        const AnyAsset mismatchedAny = mismatched;
        const Asset<SyntheticAsset> matching = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        const AnyAsset matchingAny = AssetManager::Load(kFixtureLeaf, Rtti::GetTypeID<SyntheticAsset>());
        ASSERT_EQ(WaitUntilLoaded(matching), AssetState::kReady);

        EXPECT_EQ(mismatched.GetState(), AssetState::kFailed);
        EXPECT_FALSE(mismatched.GetError().empty());
        EXPECT_FALSE(mismatched);
        EXPECT_EQ(mismatched.Get(), nullptr);
        EXPECT_EQ(mismatchedAny.GetState(), AssetState::kFailed);

        EXPECT_EQ(matching->m_value, 7);
        EXPECT_TRUE(matching.GetError().empty());
        EXPECT_EQ(matchingAny.GetState(), AssetState::kReady);
        EXPECT_FALSE(AssetManager::Find<ArtifactRecord>(kFixtureLeaf));
    }


    TEST_F(AssetManagerTest, FindNeverLoads)
    {
        Link<SyntheticAsset> link;
        EXPECT_FALSE(AssetManager::Find(link).IsValid());

        link.SetAssetID(kFixtureLeaf);
        EXPECT_FALSE(AssetManager::Find(link).IsValid());
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureLeaf), 0);

        const Asset<SyntheticAsset> asset = AssetManager::Load(link);
        EXPECT_FALSE(AssetManager::Find(link).IsValid());
        ASSERT_EQ(WaitUntilLoaded(asset), AssetState::kReady);
        EXPECT_EQ(AssetManager::Find(link), asset);
        EXPECT_EQ(AssetManager::Find(link).Get(), asset.Get());
    }


    TEST_F(AssetManagerTest, EmptyPointersAreSafeToUse)
    {
        Asset<SyntheticAsset> asset;
        const Asset<SyntheticAsset> copy = asset;
        asset.Reset();
        EXPECT_FALSE(asset.IsValid());
        EXPECT_FALSE(asset);
        EXPECT_EQ(asset, copy);
        EXPECT_EQ(asset.Get(), nullptr);
        EXPECT_EQ(asset.GetState(), AssetState::kFailed);
        EXPECT_EQ(asset.GetVersion(), 0);
        EXPECT_EQ(asset.GetAssetID(), AssetID::kNull);
        EXPECT_TRUE(asset.GetError().empty());
        EXPECT_FALSE(AssetManager::Load<SyntheticAsset>(AssetID::kNull).IsValid());
    }


    TEST_F(AssetManagerTest, TickIsSafeWhileJobsAddDependencies)
    {
        const LoadBarrier barrier;
        const Asset<SyntheticAsset> root = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        barrier.WaitForJobs();
        AssetManager::Tick();
        EXPECT_EQ(root.GetState(), AssetState::kLoading);

        barrier.Open();
        EXPECT_EQ(WaitUntilLoaded(root), AssetState::kReady);
    }


    TEST_F(AssetManagerTest, SharesLoadsOfTheSameAsset)
    {
        const LoadBarrier rootBarrier;
        const Asset<SyntheticAsset> first = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        rootBarrier.WaitForJobs();

        const LoadBarrier leafBarrier;
        rootBarrier.Open();
        leafBarrier.WaitForJobs();

        // The leaf is already loading as a dependency when it is requested directly.
        const Asset<SyntheticAsset> second = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        const Asset<SyntheticAsset> leaf = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        EXPECT_EQ(first, second);
        leafBarrier.Open();

        ASSERT_EQ(WaitUntilLoaded(first), AssetState::kReady);
        EXPECT_EQ(first.Get(), second.Get());
        EXPECT_TRUE(leaf);

        const Asset<SyntheticAsset> late = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        EXPECT_EQ(late.Get(), first.Get());
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureRoot), 1);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureLeaf), 1);
    }


    TEST_F(AssetManagerTest, LoadsSharedDependenciesOnce)
    {
        const Asset<SyntheticAsset> diamond = AssetManager::Load<SyntheticAsset>(kDiamond);
        EXPECT_EQ(WaitUntilLoaded(diamond), AssetState::kFailed);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kDiamond), 1);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kChain), 1);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kBadPayload), 1);
    }


    TEST_F(AssetManagerTest, EveryPointerKeepsTheAssetLoaded)
    {
        Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_EQ(WaitUntilLoaded(asset), AssetState::kReady);

        Asset<SyntheticAsset> copy = asset;
        Asset<SyntheticAsset> moved = std::move(asset);
        EXPECT_FALSE(asset.IsValid());
        EXPECT_EQ(moved, copy);

        moved.Reset();
        AssetManager::Tick();
        ASSERT_TRUE(copy);

        const Asset<SyntheticAsset>& self = copy;
        copy = self;
        AssetManager::Tick();
        ASSERT_TRUE(copy);

        AnyAsset any = copy;
        copy = {};
        AssetManager::Tick();
        EXPECT_EQ(any.GetState(), AssetState::kReady);
        EXPECT_TRUE(AssetManager::Find<SyntheticAsset>(kFixtureLeaf));

        any.Reset();
        AssetManager::Tick();
        EXPECT_FALSE(AssetManager::Find<SyntheticAsset>(kFixtureLeaf));
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
    }


    TEST_F(AssetManagerTest, ReleasingOnePointerKeepsASharedLoadRunning)
    {
        const LoadBarrier barrier;
        Asset<SyntheticAsset> released = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        const Asset<SyntheticAsset> survivor = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        barrier.WaitForJobs();
        released.Reset();
        AssetManager::Tick();
        barrier.Open();

        EXPECT_EQ(WaitUntilLoaded(survivor), AssetState::kReady);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureRoot), 1);
    }


    TEST_F(AssetManagerTest, ReleasingTheLastPointerCancelsLoading)
    {
        const TestStreamer& streamer = AddStreamer();
        const LoadBarrier barrier;
        Asset<SyntheticAsset> root = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        barrier.WaitForJobs();
        root.Reset();
        AssetManager::Tick();
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 1);

        barrier.Open();
        EXPECT_TRUE(TickUntil([] {
            return AssetManager::GetAssetCountForTests() == 0;
        }));
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureLeaf), 0);
        EXPECT_EQ(streamer.m_beginCount, 0);
    }


    TEST_F(AssetManagerTest, CanceledAssetCanBeLoadedAgainBeforeItsJobEnds)
    {
        const LoadBarrier barrier;
        Asset<SyntheticAsset> canceled = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        barrier.WaitForJobs();
        canceled.Reset();
        AssetManager::Tick();

        const Asset<SyntheticAsset> renewed = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_EQ(WaitUntilLoaded(renewed), AssetState::kReady);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureLeaf), 2);

        barrier.Open();
        EXPECT_TRUE(TickUntil([] {
            return AssetManager::GetAssetCountForTests() == 1;
        }));
        EXPECT_EQ(renewed->m_value, 7);
        EXPECT_EQ(renewed.GetVersion(), 1);
    }


    TEST_F(AssetManagerTest, StreamerFailureFailsTheAsset)
    {
        TestStreamer& streamer = AddStreamer();
        streamer.m_beginStatus = AssetLoadStatus::kPending;
        streamer.m_pollStatus = AssetLoadStatus::kFailed;

        Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        EXPECT_EQ(WaitUntilLoaded(asset), AssetState::kFailed);
        EXPECT_FALSE(asset.GetError().empty());
        EXPECT_EQ(streamer.m_unloadCount, 1);

        asset.Reset();
        AssetManager::Tick();
        EXPECT_EQ(streamer.m_unloadCount, 1);
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
    }


    TEST_F(AssetManagerTest, HandingAnAssetOverDoesNotReloadIt)
    {
        Asset<SyntheticAsset> first = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        ASSERT_EQ(WaitUntilLoaded(first), AssetState::kReady);

        const SyntheticAsset* object = first.Get();
        first.Reset();
        const Asset<SyntheticAsset> second = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        EXPECT_EQ(second.Get(), object);
        AssetManager::Tick();
        EXPECT_EQ(second.Get(), object);
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureRoot), 1);
    }


    TEST_F(AssetManagerTest, ReleaseUnloadsTheWholeClosureInOneTick)
    {
        const TestStreamer& streamer = AddStreamer();
        Asset<SyntheticAsset> root = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        ASSERT_EQ(WaitUntilLoaded(root), AssetState::kReady);

        root.Reset();
        AssetManager::Tick();
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
        ASSERT_EQ(streamer.m_unloadedAssets.size(), 2);
        EXPECT_EQ(streamer.m_unloadedAssets[0], kFixtureRoot);
        EXPECT_EQ(streamer.m_unloadedAssets[1], kFixtureLeaf);
    }


    TEST_F(AssetManagerTest, SharedDependencyStaysLoadedWithoutItsDependent)
    {
        Asset<SyntheticAsset> root = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        const Asset<SyntheticAsset> leaf = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_EQ(WaitUntilLoaded(root), AssetState::kReady);

        root.Reset();
        AssetManager::Tick();
        EXPECT_FALSE(AssetManager::Find<SyntheticAsset>(kFixtureRoot));
        EXPECT_TRUE(leaf);
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 1);
    }


    TEST_F(AssetManagerTest, BusyStreamerDelaysUnloading)
    {
        TestStreamer& streamer = AddStreamer();
        Asset<SyntheticAsset> root = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        ASSERT_EQ(WaitUntilLoaded(root), AssetState::kReady);

        streamer.m_isBusy = true;
        root.Reset();
        AssetManager::Tick();
        AssetManager::Tick();
        EXPECT_EQ(streamer.m_unloadCount, 0);
        EXPECT_FALSE(AssetManager::Find<SyntheticAsset>(kFixtureRoot));

        // The runtime state of the root can still use its dependency.
        EXPECT_TRUE(AssetManager::Find<SyntheticAsset>(kFixtureLeaf));

        streamer.m_isBusy = false;
        AssetManager::Tick();
        EXPECT_EQ(streamer.m_unloadCount, 2);
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
    }


    TEST_F(AssetManagerTest, StreamerIsAskedOncePerTick)
    {
        TestStreamer& streamer = AddStreamer();
        streamer.m_beginStatus = AssetLoadStatus::kPending;
        streamer.m_pollStatus = AssetLoadStatus::kPending;
        Asset<SyntheticAsset> pending = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_TRUE(TickUntil([&streamer] {
            return streamer.m_beginCount == 1;
        }));

        // Other assets that finish in the same tick must not cause more calls.
        const Asset<SyntheticAsset> failed = AssetManager::Load<SyntheticAsset>(kBadPayload);
        streamer.m_pollCount = 0;
        ASSERT_TRUE(TickUntil([&streamer, &failed] {
            EXPECT_LE(std::exchange(streamer.m_pollCount, 0), 1u);
            return failed.GetState() == AssetState::kFailed;
        }));

        streamer.m_pollStatus = AssetLoadStatus::kSucceeded;
        ASSERT_EQ(WaitUntilLoaded(pending), AssetState::kReady);

        const LoadBarrier barrier;
        Asset<SyntheticAsset> canceled = AssetManager::Load<SyntheticAsset>(kMissing);
        barrier.WaitForJobs();
        canceled.Reset();
        AssetManager::Tick();
        ASSERT_EQ(AssetManager::GetAssetCountForTests(), 3);

        streamer.m_isBusy = true;
        pending.Reset();
        barrier.Open();
        EXPECT_TRUE(TickUntil([&streamer] {
            EXPECT_EQ(std::exchange(streamer.m_busyUnloadCount, 0), 1u);
            return AssetManager::GetAssetCountForTests() == 2;
        }));

        streamer.m_isBusy = false;
        AssetManager::Tick();
        EXPECT_EQ(streamer.m_unloadCount, 1);
    }


    TEST_F(AssetManagerTest, AssetCanBeLoadedFromAnotherThreadWhileItUnloads)
    {
        TestStreamer& streamer = AddStreamer();
        Asset<SyntheticAsset> first = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_EQ(WaitUntilLoaded(first), AssetState::kReady);

        Asset<SyntheticAsset> renewed;
        streamer.m_onUnload = [&renewed] {
            std::thread([&renewed] {
                if (!renewed.IsValid())
                    renewed = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
            }).join();
        };

        first.Reset();
        AssetManager::Tick();
        ASSERT_TRUE(renewed.IsValid());
        ASSERT_EQ(WaitUntilLoaded(renewed), AssetState::kReady);
        EXPECT_EQ(renewed->m_value, 7);
        EXPECT_EQ(streamer.m_unloadCount, 1);
    }


    TEST_F(AssetManagerTest, TicksEachStreamerOnce)
    {
        TestStreamer& streamer = AddStreamer();
        AssetManager::RegisterStreamer(Rtti::GetTypeID<ArtifactRecord>(), &streamer);
        AssetManager::Tick();
        EXPECT_EQ(streamer.m_tickCount, 1);
        EXPECT_EQ(AssetManager::FindStreamer(Rtti::GetTypeID<ArtifactRecord>()), &streamer);
    }


    TEST_F(AssetManagerTest, ReloadUnloadsTheReplacedObject)
    {
        const TestStreamer& streamer = AddStreamer();
        const Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_EQ(WaitUntilLoaded(asset), AssetState::kReady);

        for (uint32_t reloadCount = 1; reloadCount <= 3; ++reloadCount)
        {
            AssetManager::ReloadAsset(kFixtureLeaf);
            ASSERT_TRUE(TickUntil([&asset, reloadCount] {
                return asset.GetVersion() == reloadCount + 1;
            }));
            EXPECT_EQ(asset->m_value, 7);
            EXPECT_EQ(streamer.m_unloadCount, reloadCount);
        }
    }


    TEST_F(AssetManagerTest, PinKeepsTheReplacedObject)
    {
        const TestStreamer& streamer = AddStreamer();
        Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        EXPECT_FALSE(AssetPin(asset));
        ASSERT_EQ(WaitUntilLoaded(asset), AssetState::kReady);
        const SyntheticAsset* object = asset.Get();

        // Another thread can use the object without synchronizing with the reload.
        std::atomic<bool> isStopped = false;
        std::atomic<bool> hasReadWrongValue = false;
        std::thread reader([pin = AssetPin(asset), &isStopped, &hasReadWrongValue] {
            while (!isStopped.load(std::memory_order_acquire))
            {
                if (pin->m_value != 7)
                    hasReadWrongValue.store(true);
            }
        });

        AssetPin<SyntheticAsset> pin{ asset };
        AssetManager::ReloadAsset(kFixtureLeaf);
        EXPECT_TRUE(TickUntil([&asset] {
            return asset.GetVersion() == 2;
        }));
        AssetManager::Tick();
        EXPECT_NE(asset.Get(), object);
        EXPECT_EQ(pin.Get(), object);
        EXPECT_EQ(streamer.m_unloadCount, 0);

        // The pin keeps the asset loaded as well.
        asset.Reset();
        AssetManager::Tick();
        EXPECT_TRUE(AssetManager::Find<SyntheticAsset>(kFixtureLeaf));

        AssetPin<SyntheticAsset> movedPin = std::move(pin);
        EXPECT_FALSE(pin);
        EXPECT_EQ(movedPin->m_value, 7);
        isStopped.store(true, std::memory_order_release);
        reader.join();
        EXPECT_FALSE(hasReadWrongValue.load());

        AssetManager::Tick();
        EXPECT_EQ(streamer.m_unloadCount, 0);
        movedPin.Reset();
        AssetManager::Tick();
        EXPECT_EQ(streamer.m_unloadCount, 2);
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
    }


    TEST_F(AssetManagerTest, FailedReloadKeepsTheCurrentObject)
    {
        TestStreamer& streamer = AddStreamer();
        const Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_EQ(WaitUntilLoaded(asset), AssetState::kReady);
        const SyntheticAsset* object = asset.Get();

        streamer.m_beginStatus = AssetLoadStatus::kFailed;
        AssetManager::ReloadAsset(kFixtureLeaf);
        ASSERT_TRUE(TickUntil([&streamer] {
            return streamer.m_beginCount == 2;
        }));
        EXPECT_EQ(asset.GetState(), AssetState::kReady);
        EXPECT_EQ(asset.GetVersion(), 1);
        EXPECT_EQ(asset.Get(), object);
        EXPECT_EQ(streamer.m_unloadCount, 1);
    }


    TEST_F(AssetManagerTest, ReloadDuringALoadRunsAfterIt)
    {
        const LoadBarrier barrier;
        const Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        barrier.WaitForJobs();
        AssetManager::ReloadAsset(kFixtureLeaf);
        AssetManager::ReloadAsset(kFixtureLeaf);
        AssetManager::Tick();
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureLeaf), 1);

        barrier.Open();
        EXPECT_TRUE(TickUntil([&asset] {
            return asset.GetVersion() == 2;
        }));
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureLeaf), 2);

        // Assets that nobody uses are not loaded.
        AssetManager::ReloadAsset(kFixtureRoot);
        AssetManager::Tick();
        EXPECT_EQ(AssetManager::GetLoadCountForTests(kFixtureRoot), 0);
    }


    TEST_F(AssetManagerTest, ReleaseDuringAReloadUnloadsBothObjects)
    {
        TestStreamer& streamer = AddStreamer();
        Asset<SyntheticAsset> asset = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_EQ(WaitUntilLoaded(asset), AssetState::kReady);

        streamer.m_beginStatus = AssetLoadStatus::kPending;
        streamer.m_pollStatus = AssetLoadStatus::kPending;
        AssetManager::ReloadAsset(kFixtureLeaf);
        ASSERT_TRUE(TickUntil([&streamer] {
            return streamer.m_beginCount == 2;
        }));

        asset.Reset();
        AssetManager::Tick();
        EXPECT_EQ(streamer.m_unloadCount, 2);
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
    }


    TEST(AssetManagerLifetime, PointersOutliveTheManager)
    {
        InitAssetManager();
        Asset<SyntheticAsset> ready = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        ASSERT_EQ(WaitUntilLoaded(ready), AssetState::kReady);

        Asset<SyntheticAsset> loading = AssetManager::Load<SyntheticAsset>(kMissingPathRoot);
        AssetManager::Shutdown();
        for (const Asset<SyntheticAsset>* asset : { &ready, &loading })
        {
            EXPECT_EQ(asset->GetState(), AssetState::kFailed);
            EXPECT_EQ(asset->Get(), nullptr);
            EXPECT_FALSE(asset->GetError().empty());
        }

        EXPECT_FALSE(AssetManager::Find<SyntheticAsset>(kFixtureRoot));

        // The pointers do not refer to the assets of the next manager.
        InitAssetManager();
        Asset<SyntheticAsset> copy = ready;
        ready.Reset();
        copy.Reset();
        AssetManager::Tick();
        EXPECT_EQ(AssetManager::GetAssetCountForTests(), 0);
        AssetManager::Shutdown();
        loading.Reset();
    }


    TEST(AssetManagerLifetime, OtherThreadsCanUsePointersDuringShutdown)
    {
        constexpr uint32_t kThreadCount = 4;
        for (uint32_t iteration = 0; iteration < 50; ++iteration)
        {
            InitAssetManager();
            const Asset<SyntheticAsset> shared = AssetManager::Load<SyntheticAsset>(kFixtureRoot);

            std::atomic<uint32_t> startedCount = 0;
            std::atomic<bool> isStopped = false;
            festd::fixed_vector<std::thread, kThreadCount> threads;
            for (uint32_t threadIndex = 0; threadIndex < kThreadCount; ++threadIndex)
            {
                threads.push_back(std::thread([&shared, &startedCount, &isStopped] {
                    startedCount.fetch_add(1);
                    while (!isStopped.load(std::memory_order_acquire))
                    {
                        Asset<SyntheticAsset> copy = shared;
                        const Asset<SyntheticAsset> loaded = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
                        const Asset<SyntheticAsset> found = AssetManager::Find<SyntheticAsset>(kFixtureLeaf);
                        copy.Reset();
                    }
                }));
            }

            while (startedCount.load() != kThreadCount)
                AssetManager::Tick();

            AssetManager::Shutdown();
            EXPECT_EQ(shared.GetState(), AssetState::kFailed);
            const Asset<SyntheticAsset> late = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
            EXPECT_EQ(late.GetState(), AssetState::kFailed);
            EXPECT_FALSE(late.GetError().empty());

            isStopped.store(true, std::memory_order_release);
            for (std::thread& thread : threads)
                thread.join();
        }
    }


    TEST(AssetManagerLifetime, ShutdownUnloadsImmediately)
    {
        InitAssetManager();
        TestStreamer streamer;
        const Asset<SyntheticAsset> ready = AssetManager::Load<SyntheticAsset>(kFixtureLeaf);
        ASSERT_EQ(WaitUntilLoaded(ready), AssetState::kReady);

        streamer.m_beginStatus = AssetLoadStatus::kPending;
        streamer.m_pollStatus = AssetLoadStatus::kPending;
        streamer.m_isBusy = true;
        const Asset<SyntheticAsset> pending = AssetManager::Load<SyntheticAsset>(kFixtureRoot);
        ASSERT_TRUE(TickUntil([&streamer] {
            return streamer.m_beginCount == 2;
        }));

        AssetManager::Shutdown();
        EXPECT_EQ(streamer.m_unloadCount, 2);
        EXPECT_EQ(pending.GetState(), AssetState::kFailed);
    }
} // namespace FE::IO::Tests
