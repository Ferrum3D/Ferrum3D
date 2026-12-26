#include <Core/IO/Artifact.h>
#include <Core/IO/FileStream.h>
#include <Core/Math/Uuid.h>
#include <Core/Threading/Thread.h>
#include <Graphics/Assets/MeshStreamer.h>
#include <Graphics/Core/AsyncCopyQueue.h>
#include <Graphics/Core/DeviceFactory.h>
#include <Graphics/Core/GraphicsQueue.h>
#include <Graphics/Core/ResourcePool.h>
#include <gtest/gtest.h>

using namespace FE;
using namespace FE::Graphics;

namespace
{
    constexpr uint32_t kLodPayloadSize = 256;


    //! One version of a mesh whose LODs all read the same bytes.
    struct MeshVersion final
    {
        //! The data file is compressed if a compressed size is given.
        MeshVersion(const IO::AssetID assetId, const uint32_t lodCount, const IO::Path& dataFile,
                    const uint32_t compressedSize = 0)
        {
            m_artifact.m_artifactId = Uuid::Random();
            m_artifact.m_assetId = assetId;
            m_artifact.m_assetTypeId = Rtti::GetTypeID<MeshAsset>();

            IO::ArtifactChunkRecord chunk;
            chunk.m_compressedSize = compressedSize ? compressedSize : kLodPayloadSize;
            chunk.m_uncompressedSize = kLodPayloadSize;
            chunk.m_compressionMethod = compressedSize ? Compression::Method::kZstd : Compression::Method::kNone;

            IO::ArtifactPayloadRecord payload;
            payload.m_resolvedDataSource.m_filePath = dataFile;
            payload.m_resolvedDataSource.m_byteSize = chunk.m_compressedSize;
            payload.m_chunks.push_back(chunk);

            // Payload zero is the serialized asset, which the streamer does not read.
            m_artifact.m_payloads.push_back({});
            for (uint32_t lodIndex = 0; lodIndex < lodCount; ++lodIndex)
            {
                m_artifact.m_payloads.push_back(payload);
                m_mesh.m_lodErrors.push_back(0.0f);
            }
        }

        IO::ArtifactRecord m_artifact;
        MeshAsset m_mesh;
    };


    struct MeshStreaming : testing::Test
    {
        void SetUp() override
        {
            Core::DeviceFactory::Init(Core::GraphicsApi::kVulkan);
            Core::DeviceFactory& factory = Core::DeviceFactory::Get();
            const auto adapters = factory.EnumerateAdapters();
            ASSERT_FALSE(adapters.empty());
            m_device = factory.CreateDevice(adapters.front().m_name);
            m_queue = m_device->CreateGraphicsQueue();
            m_copyQueue = m_device->CreateAsyncCopyQueue();
            m_pool = m_device->CreateResourcePool(m_queue.Get(), m_copyQueue.Get());
            m_streamer = festd::make_unique<MeshStreamer>(m_device.Get(), m_pool.Get(), m_copyQueue.Get(), m_queue.Get());

            m_dataFile = IO::Directory::GetExecutableDirectory() / Fmt::FixedFormat("MeshStreaming-{}.bin", Uuid::Random());
            const std::byte bytes[kLodPayloadSize] = {};
            WriteDataFile(bytes);
        }

        void WriteDataFile(const festd::span<const std::byte> bytes) const
        {
            auto stream = IO::FileStream::Open(m_dataFile, IO::OpenMode::kCreate);
            ASSERT_TRUE(stream);
            ASSERT_EQ(stream.value()->WriteFromBuffer(bytes.data(), bytes.size()), bytes.size());
            stream.value()->Close();
        }

        void TearDown() override
        {
            m_streamer.reset();
            m_copyQueue->Drain();
            m_device->WaitIdle();

            // The queue keeps streamed buffers until a frame publishes them, so it releases them while the pool is alive.
            m_queue.Reset();
            m_copyQueue.Reset();
            m_pool.Reset();
            m_device.Reset();
            Core::DeviceFactory::Shutdown();
            IO::File::Delete(m_dataFile);
        }

        //! Tick like the asset manager does until the version is loaded.
        [[nodiscard]] bool Load(MeshVersion& version)
        {
            EXPECT_EQ(m_streamer->BeginLoad(version.m_artifact, &version.m_mesh), IO::AssetLoadStatus::kPending);
            for (uint32_t iteration = 0; iteration < 5000; ++iteration)
            {
                m_streamer->Tick();
                const IO::AssetLoadStatus status = m_streamer->PollLoad(&version.m_mesh);
                if (status != IO::AssetLoadStatus::kPending)
                    return status == IO::AssetLoadStatus::kSucceeded;

                Threading::Sleep(1);
            }

            return false;
        }

        [[nodiscard]] bool WaitForResidentLod(const MeshVersion& version, const uint32_t residentLod)
        {
            for (uint32_t iteration = 0; iteration < 5000; ++iteration)
            {
                m_streamer->Tick();
                if (version.m_mesh.m_residentLod == residentLod && !version.m_mesh.m_currentOperation)
                    return true;

                Threading::Sleep(1);
            }

            return false;
        }

        void Unload(MeshVersion& version)
        {
            EXPECT_TRUE(m_streamer->Unload(version.m_artifact, &version.m_mesh, IO::AssetUnloadMode::kImmediate));
        }

        const IO::AssetID m_assetId = Uuid::Random();
        IO::Path m_dataFile;
        Rc<Core::Device> m_device;
        Rc<Core::GraphicsQueue> m_queue;
        Rc<Core::AsyncCopyQueue> m_copyQueue;
        Rc<Core::ResourcePool> m_pool;
        festd::unique_ptr<MeshStreamer> m_streamer;
    };
} // namespace


// Residency indices of assets start at the least detailed LOD, while requests start at the most detailed one.
TEST_F(MeshStreaming, ReloadKeepsTheRequestedLod)
{
    MeshVersion first(m_assetId, 3, m_dataFile);
    ASSERT_TRUE(Load(first));
    EXPECT_EQ(first.m_mesh.m_residentLod, 0u);

    m_streamer->SetResidentLod(first.m_mesh, 0);
    ASSERT_TRUE(WaitForResidentLod(first, 2));

    // The detail is there as soon as the new version replaces the current one, even if the LOD count changes.
    MeshVersion second(m_assetId, 4, m_dataFile);
    ASSERT_TRUE(Load(second));
    EXPECT_EQ(second.m_mesh.m_residentLod, 3u);
    Unload(first);

    m_streamer->SetResidentLod(second.m_mesh, 3);
    ASSERT_TRUE(WaitForResidentLod(second, 0));

    // A mesh with fewer LODs uses its least detailed one.
    MeshVersion third(m_assetId, 2, m_dataFile);
    ASSERT_TRUE(Load(third));
    EXPECT_EQ(third.m_mesh.m_residentLod, 0u);
    Unload(second);
    Unload(third);
}


TEST_F(MeshStreaming, LodRequestedDuringReloadAppliesToTheNewVersion)
{
    MeshVersion first(m_assetId, 3, m_dataFile);
    ASSERT_TRUE(Load(first));

    MeshVersion second(m_assetId, 3, m_dataFile);
    ASSERT_EQ(m_streamer->BeginLoad(second.m_artifact, &second.m_mesh), IO::AssetLoadStatus::kPending);
    m_streamer->SetResidentLod(first.m_mesh, 0);
    ASSERT_TRUE(WaitForResidentLod(second, 2));
    EXPECT_EQ(m_streamer->PollLoad(&second.m_mesh), IO::AssetLoadStatus::kSucceeded);
    Unload(first);
    Unload(second);
}


TEST_F(MeshStreaming, RequestsDoNotAffectOtherMeshes)
{
    MeshVersion requested(m_assetId, 3, m_dataFile);
    ASSERT_TRUE(Load(requested));
    m_streamer->SetResidentLod(requested.m_mesh, 0);
    ASSERT_TRUE(WaitForResidentLod(requested, 2));

    MeshVersion other(Uuid::Random(), 3, m_dataFile);
    ASSERT_TRUE(Load(other));
    EXPECT_EQ(other.m_mesh.m_residentLod, 0u);
    Unload(requested);
    Unload(other);
}


// Decompression runs in jobs, so operations that wait for it must not occupy every fiber.
TEST_F(MeshStreaming, LoadsMoreCompressedMeshesThanThereAreFibers)
{
    const std::byte bytes[kLodPayloadSize] = {};
    std::byte compressedBytes[kLodPayloadSize * 2];
    const Compression::CompressionResult compressed =
        Compression::Compressor::Create(Compression::Method::kZstd)
            .Compress(bytes, sizeof(bytes), compressedBytes, sizeof(compressedBytes));
    ASSERT_EQ(compressed.m_result, Compression::ResultCode::kSuccess);
    const auto compressedSize = static_cast<uint32_t>(compressed.m_compressedSize);
    WriteDataFile(festd::span<const std::byte>{ compressedBytes, compressedSize });

    constexpr uint32_t kMeshCount = 192;
    festd::vector<festd::unique_ptr<MeshVersion>> meshes;
    for (uint32_t index = 0; index < kMeshCount; ++index)
    {
        meshes.push_back(festd::make_unique<MeshVersion>(Uuid::Random(), 1, m_dataFile, compressedSize));
        MeshVersion& mesh = *meshes.back();
        ASSERT_EQ(m_streamer->BeginLoad(mesh.m_artifact, &mesh.m_mesh), IO::AssetLoadStatus::kPending);
    }

    for (const festd::unique_ptr<MeshVersion>& mesh : meshes)
    {
        ASSERT_TRUE(WaitForResidentLod(*mesh, 0));
        EXPECT_EQ(m_streamer->PollLoad(&mesh->m_mesh), IO::AssetLoadStatus::kSucceeded);
    }

    for (const festd::unique_ptr<MeshVersion>& mesh : meshes)
        Unload(*mesh);
}
