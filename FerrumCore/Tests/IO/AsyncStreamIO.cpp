#include <Core/IO/Async.h>
#include <Core/IO/MemoryStream.h>
#include <Core/IO/Platform/PlatformFile.h>
#include <Core/IO/StreamBase.h>
#include <Core/Math/Random.h>
#include <Core/Threading/ConditionVariable.h>
#include <Core/Threading/Mutex.h>
#include <gtest/gtest.h>

using namespace FE;

namespace
{
    struct CompletionLatch final
    {
        explicit CompletionLatch(const uint32_t count = 1)
            : m_remaining(count)
        {
        }


        void Signal()
        {
            std::lock_guard lock{ m_mutex };
            FE_Assert(m_remaining > 0);
            --m_remaining;
            m_condition.NotifyAll();
        }

        bool Wait()
        {
            std::unique_lock lock{ m_mutex };
            m_condition.Wait(lock, [this] {
                return m_remaining == 0;
            });

            return true;
        }

        Threading::Mutex m_mutex;
        Threading::ConditionVariable m_condition;
        uint32_t m_remaining;
    };


    //! Returns fewer bytes than requested before the end, as pipes do.
    struct PartialReadStream final : public IO::StreamBase
    {
        explicit PartialReadStream(const festd::span<const std::byte> data)
            : m_data(data)
        {
        }

        [[nodiscard]] bool SeekAllowed() const override
        {
            return false;
        }

        [[nodiscard]] bool IsOpen() const override
        {
            return true;
        }

        IO::ResultCode Seek(intptr_t, IO::SeekMode) override
        {
            return IO::ResultCode::kNotSupported;
        }

        [[nodiscard]] uintptr_t Tell() const override
        {
            return m_position;
        }

        [[nodiscard]] size_t Length() const override
        {
            return m_data.size();
        }

        size_t ReadToBuffer(void* buffer, const size_t byteSize) override
        {
            const size_t readSize = Math::Min(byteSize, Math::Min(m_data.size() - m_position, size_t{ 100 }));
            memcpy(buffer, m_data.data() + m_position, readSize);
            m_position += readSize;
            return readSize;
        }

        size_t WriteFromBuffer(const void*, size_t) override
        {
            return 0;
        }

        [[nodiscard]] festd::string_view GetName() override
        {
            return "PartialReadStream";
        }

        [[nodiscard]] IO::OpenMode GetOpenMode() const override
        {
            return IO::OpenMode::kReadOnly;
        }

        void Close() override {}

    private:
        festd::span<const std::byte> m_data;
        size_t m_position = 0;

        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }
    };


    festd::vector<std::byte> MakeAsyncTestData(const uint32_t size)
    {
        DefaultRandom random;

        festd::vector<std::byte> result(size);
        for (uint32_t index = 0; index < size; ++index)
        {
            result[index] = static_cast<std::byte>(random.RandUInt64() & 0xff);
        }

        return result;
    }


    IO::Path MakeTestPath(const festd::string_view suffix)
    {
        return IO::Path{ Fmt::FixedFormat("async-stream-io-{}.ferrum-test-file.bin", suffix) };
    }


    void WriteTestFile(const IO::Path& path, const festd::span<const std::byte> data)
    {
        Platform::FileHandle file;
        ASSERT_EQ(Platform::OpenFile(path, IO::OpenMode::kCreate, file), IO::ResultCode::kSuccess);

        size_t bytesWritten = 0;
        EXPECT_EQ(Platform::WriteFile(file, data.data(), data.size(), bytesWritten), IO::ResultCode::kSuccess);
        EXPECT_EQ(bytesWritten, data.size());
        Platform::CloseFile(file);
    }


    Rc<IO::Async::IController> SubmitAndWait(const IO::Async::Batch& batch, CompletionLatch& latch,
                                             const IO::Priority priority = IO::Priority::kNormal)
    {
        Rc<IO::Async::IController> controller = IO::Async::Read(batch, priority);
        latch.Wait();
        return controller;
    }


    void RunCompressedRead(const Compression::Method method)
    {
        const festd::vector<std::byte> source = MakeAsyncTestData(Compression::kBlockSize + 4096);

        auto compressor = Compression::Compressor::Create(method);
        festd::vector<std::byte> compressed(static_cast<uint32_t>(compressor.GetBounds(source.size())));
        const Compression::CompressionResult compressionResult =
            compressor.Compress(source.data(), source.size(), compressed.data(), compressed.size());
        ASSERT_EQ(compressionResult.m_result, Compression::ResultCode::kSuccess);
        compressed.resize(static_cast<uint32_t>(compressionResult.m_compressedSize));

        const IO::Path path = MakeTestPath(method == Compression::Method::kDeflate ? "deflate" : "zstd");
        WriteTestFile(path, compressed);

        festd::vector<std::byte> destination(source.size());
        CompletionLatch latch;

        IO::Async::Batch batch;
        batch.SetSource({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = compressed.size() });
        batch.Read(destination, compressed.size(), method);
        batch.InvokeOnCompletion([&] {
            latch.Signal();
        });

        auto controller = SubmitAndWait(batch, latch);
        EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
        EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kSuccess);
        EXPECT_EQ(destination, source);
    }


    void RunFailedCompressedRead(const uint32_t compressedSize, const Compression::Method method,
                                 const IO::ResultCode expectedResult)
    {
        const festd::vector<std::byte> source = MakeAsyncTestData(32);
        const IO::Path path = MakeTestPath(compressedSize == 32 ? "truncated" : "bad-compression");
        WriteTestFile(path, source);

        festd::vector<std::byte> destination(128);
        CompletionLatch latch;

        IO::Async::Batch batch;
        batch.SetSource({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = compressedSize });
        batch.Read(destination, compressedSize, method);
        batch.InvokeOnCompletion([&] {
            latch.Signal();
        });

        auto controller = SubmitAndWait(batch, latch);
        EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kFailed);
        EXPECT_EQ(controller->GetLastOperationResult(), expectedResult);
    }
} // namespace


TEST(AsyncStreamIO, RawPathRead)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(4096);
    const IO::Path path = MakeTestPath("raw");
    WriteTestFile(path, source);

    festd::vector<std::byte> destination(source.size());
    CompletionLatch latch;

    IO::Async::Batch batch;
    batch.SetSource({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = source.size() });
    batch.Read(destination.data(), destination.size());
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kSuccess);
    EXPECT_EQ(destination, source);
}


TEST(AsyncStreamIO, RawPathReadAppend)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(4096);
    const IO::Path path = MakeTestPath("raw-append");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination;
    CompletionLatch latch;

    IO::Async::Batch batch;
    batch.SetSource({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = source.size() });
    batch.ReadAppend(destination, source.size());
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kSuccess);
    EXPECT_EQ(festd::span(destination), festd::span(source));
}


TEST(AsyncStreamIO, ReadAppendUsesExactRangeAndPreservesPrefix)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(256);
    const IO::Path path = MakeTestPath("exact-append");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination(7, std::byte{ 0x5a });
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 16, .m_byteSize = 128 });
    batch.ReadAppend(destination, 24, 11);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    ASSERT_EQ(destination.size(), 31);
    EXPECT_TRUE(std::all_of(destination.begin(), destination.begin() + 7, [](const std::byte value) {
        return value == std::byte{ 0x5a };
    }));
    EXPECT_TRUE(std::equal(destination.begin() + 7, destination.end(), source.begin() + 27));
}


TEST(AsyncStreamIO, MultipleCommandsAppendToOneVector)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(256);
    const IO::Path path = MakeTestPath("multiple-append");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination(3, std::byte{ 0x2a });
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = source.size() });
    batch.ReadAppend(destination, 32, 8);
    batch.ReadAppend(destination, 48, 96);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    ASSERT_EQ(destination.size(), 83);
    EXPECT_TRUE(std::equal(destination.begin() + 3, destination.begin() + 35, source.begin() + 8));
    EXPECT_TRUE(std::equal(destination.begin() + 35, destination.end(), source.begin() + 96));
}


TEST(AsyncStreamIO, ReadAppendToEndUsesPhysicalFileForUnknownRange)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(256);
    const IO::Path path = MakeTestPath("append-to-end");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination;
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 32, .m_byteSize = 0 });
    batch.ReadAppendToEnd(destination, 12);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    ASSERT_EQ(destination.size(), source.size() - 44);
    EXPECT_TRUE(std::equal(destination.begin(), destination.end(), source.begin() + 44));
}


TEST(AsyncStreamIO, ReadAppendToEndUsesBoundedSourceRange)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(256);
    const IO::Path path = MakeTestPath("bounded-append-to-end");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination;
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 40, .m_byteSize = 80 });
    batch.ReadAppendToEnd(destination, 24);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    ASSERT_EQ(destination.size(), 56);
    EXPECT_TRUE(std::equal(destination.begin(), destination.end(), source.begin() + 64));
}


TEST(AsyncStreamIO, ZeroLengthAppendIsEmpty)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(32);
    const IO::Path path = MakeTestPath("zero-append");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination(5, std::byte{ 0x7f });
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = source.size() });
    batch.ReadAppend(destination, 0);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    EXPECT_EQ(destination, festd::pmr::vector<std::byte>(5, std::byte{ 0x7f }));
}


TEST(AsyncStreamIO, TruncatedExactReadFails)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(32);
    const IO::Path path = MakeTestPath("truncated-raw");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination;
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = 0 });
    batch.ReadAppend(destination, source.size() + 1);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kFailed);
    EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kIOError);
}


TEST(AsyncStreamIO, OversizedAppendFailsBeforeAllocation)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(1);
    const IO::Path path = MakeTestPath("oversized-append");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> firstDestination(2, std::byte{ 0x19 });
    festd::pmr::vector<std::byte> destination;
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = 0 });
    batch.ReadAppend(firstDestination, 1);
    batch.ReadAppend(destination, static_cast<size_t>(Constants::kMaxU32) + 1);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kFailed);
    EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kInvalidArgument);
    EXPECT_EQ(firstDestination, festd::pmr::vector<std::byte>(2, std::byte{ 0x19 }));
    EXPECT_TRUE(destination.empty());
}


TEST(AsyncStreamIO, InvalidBoundedAppendLeavesDestinationUnchanged)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(16);
    const IO::Path path = MakeTestPath("invalid-bounded-append");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination(4, std::byte{ 0x22 });
    CompletionLatch latch;
    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = 10 });
    batch.ReadAppend(destination, 5, 8);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kFailed);
    EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kInvalidArgument);
    EXPECT_EQ(destination, festd::pmr::vector<std::byte>(4, std::byte{ 0x22 }));
}


TEST(AsyncStreamIO, PhysicalOffsetOverflowLeavesDestinationUnchanged)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(16);
    const IO::Path path = MakeTestPath("offset-overflow");
    WriteTestFile(path, source);

    festd::pmr::vector<std::byte> destination(4, std::byte{ 0x33 });
    CompletionLatch latch;
    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = Constants::kMaxValue<size_t>, .m_byteSize = 0 });
    batch.ReadAppend(destination, 1, 1);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kFailed);
    EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kInvalidArgument);
    EXPECT_EQ(destination, festd::pmr::vector<std::byte>(4, std::byte{ 0x33 }));
}


TEST(AsyncStreamIO, MultipleReadsAndSourceOffset)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(512);
    const IO::Path path = MakeTestPath("multiple");
    WriteTestFile(path, source);

    festd::vector<std::byte> first(64);
    festd::vector<std::byte> second(96);
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 32, .m_byteSize = source.size() - 32 });
    batch.Read(first, 0);
    batch.Read(second.data(), second.size(), 128);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    EXPECT_TRUE(std::equal(first.begin(), first.end(), source.begin() + 32));
    EXPECT_TRUE(std::equal(second.begin(), second.end(), source.begin() + 160));
}


TEST(AsyncStreamIO, DeflateRead)
{
    RunCompressedRead(Compression::Method::kDeflate);
}


TEST(AsyncStreamIO, ZstdRead)
{
    RunCompressedRead(Compression::Method::kZstd);
}


TEST(AsyncStreamIO, CompressedReadAppend)
{
    const festd::vector<std::byte> source(4096, std::byte{ 0x6a });
    auto compressor = Compression::Compressor::Create(Compression::Method::kZstd);
    festd::vector<std::byte> compressed(static_cast<uint32_t>(compressor.GetBounds(source.size())));
    const Compression::CompressionResult compressionResult =
        compressor.Compress(source.data(), source.size(), compressed.data(), compressed.size());
    ASSERT_EQ(compressionResult.m_result, Compression::ResultCode::kSuccess);
    compressed.resize(static_cast<uint32_t>(compressionResult.m_compressedSize));
    ASSERT_LT(compressed.size(), source.size());

    festd::vector<std::byte> compressedFile;
    compressedFile.reserve(compressed.size() * 2);
    compressedFile.insert(compressedFile.end(), compressed.begin(), compressed.end());
    compressedFile.insert(compressedFile.end(), compressed.begin(), compressed.end());

    const IO::Path path = MakeTestPath("compressed-append");
    WriteTestFile(path, compressedFile);

    festd::pmr::vector<std::byte> destination(9, std::byte{ 0x31 });
    CompletionLatch latch;
    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = compressedFile.size() });
    batch.ReadAppend(destination, Compression::Method::kZstd, compressed.size(), source.size());
    batch.ReadAppend(destination, Compression::Method::kZstd, compressed.size(), source.size(), compressed.size());
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    ASSERT_EQ(destination.size(), source.size() * 2 + 9);
    EXPECT_TRUE(std::equal(destination.begin() + 9, destination.begin() + 9 + source.size(), source.begin()));
    EXPECT_TRUE(std::equal(destination.begin() + 9 + source.size(), destination.end(), source.begin()));
}


TEST(AsyncStreamIO, ConcurrentCompressedReads)
{
    constexpr uint32_t operationCount = 64;
    constexpr uint32_t commandsPerOperation = 4;
    constexpr uint32_t blockCount = 8;
    const festd::vector<std::byte> source = MakeAsyncTestData(64 * 1024);
    auto compressor = Compression::Compressor::Create(Compression::Method::kZstd);

    size_t offsets[blockCount] = {};
    size_t compressedSizes[blockCount] = {};
    festd::vector<std::byte> compressedFile;
    for (uint32_t blockIndex = 0; blockIndex < blockCount; ++blockIndex)
    {
        const uint32_t blockSize = (blockIndex + 1) * 8192;
        festd::vector<std::byte> compressed(static_cast<uint32_t>(compressor.GetBounds(blockSize)));
        const Compression::CompressionResult result =
            compressor.Compress(source.data(), blockSize, compressed.data(), compressed.size());
        ASSERT_EQ(result.m_result, Compression::ResultCode::kSuccess);

        offsets[blockIndex] = compressedFile.size();
        compressedSizes[blockIndex] = result.m_compressedSize;
        compressedFile.insert(compressedFile.end(), compressed.begin(), compressed.begin() + result.m_compressedSize);
    }

    const IO::Path path = MakeTestPath("concurrent-compressed");
    WriteTestFile(path, compressedFile);

    for (uint32_t round = 0; round < 8; ++round)
    {
        festd::vector<festd::vector<std::byte>> destinations(operationCount);
        Rc<IO::Async::IController> controllers[operationCount];
        CompletionLatch latch(operationCount);

        for (uint32_t operationIndex = 0; operationIndex < operationCount; ++operationIndex)
        {
            const uint32_t blockIndex = operationIndex % blockCount;
            const uint32_t blockSize = (blockIndex + 1) * 8192;
            destinations[operationIndex].resize(blockSize * commandsPerOperation);

            IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = compressedFile.size() });
            for (uint32_t commandIndex = 0; commandIndex < commandsPerOperation; ++commandIndex)
            {
                batch.Read(destinations[operationIndex].data() + commandIndex * blockSize,
                           blockSize,
                           compressedSizes[blockIndex],
                           Compression::Method::kZstd,
                           offsets[blockIndex]);
            }

            batch.InvokeOnCompletion([&latch] {
                latch.Signal();
            });
            controllers[operationIndex] = IO::Async::Read(std::move(batch));
        }

        ASSERT_TRUE(latch.Wait());
        for (uint32_t operationIndex = 0; operationIndex < operationCount; ++operationIndex)
        {
            EXPECT_EQ(controllers[operationIndex]->GetStatus(), IO::Async::Status::kSucceeded);
            EXPECT_EQ(controllers[operationIndex]->GetLastOperationResult(), IO::ResultCode::kSuccess);

            const uint32_t blockSize = (operationIndex % blockCount + 1) * 8192;
            for (uint32_t commandIndex = 0; commandIndex < commandsPerOperation; ++commandIndex)
            {
                const std::byte* destination = destinations[operationIndex].data() + commandIndex * blockSize;
                EXPECT_TRUE(std::equal(destination, destination + blockSize, source.begin()));
            }
        }
    }
}


TEST(AsyncStreamIO, CompressedReadsWaitForStagingMemory)
{
    // The reads need more staging memory in total than the scheduler has. A skippable frame makes the compressed data large.
    constexpr uint32_t kReadCount = 40;
    constexpr uint32_t kSkippedSize = 16 * 1024 * 1024;
    constexpr uint32_t kSkippableFrameHeader[] = { 0x184d2a50, kSkippedSize };

    const festd::vector<std::byte> source = MakeAsyncTestData(4096);
    auto compressor = Compression::Compressor::Create(Compression::Method::kZstd);
    festd::vector<std::byte> file(sizeof(kSkippableFrameHeader) + kSkippedSize);
    memcpy(file.data(), kSkippableFrameHeader, sizeof(kSkippableFrameHeader));

    const uint32_t frameOffset = file.size();
    file.resize(frameOffset + static_cast<uint32_t>(compressor.GetBounds(source.size())));
    const Compression::CompressionResult compressionResult =
        compressor.Compress(source.data(), source.size(), file.data() + frameOffset, file.size() - frameOffset);
    ASSERT_EQ(compressionResult.m_result, Compression::ResultCode::kSuccess);
    file.resize(frameOffset + static_cast<uint32_t>(compressionResult.m_compressedSize));

    const IO::Path path = MakeTestPath("staging-memory");
    WriteTestFile(path, file);

    festd::vector<std::byte> destination(source.size() * kReadCount);
    CompletionLatch latch;
    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = file.size() });
    for (uint32_t readIndex = 0; readIndex < kReadCount; ++readIndex)
    {
        batch.Read(destination.data() + readIndex * source.size(), source.size(), file.size(), Compression::Method::kZstd);
    }

    batch.InvokeOnCompletion([&latch] {
        latch.Signal();
    });

    const Rc<IO::Async::IController> controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kSucceeded);
    for (uint32_t readIndex = 0; readIndex < kReadCount; ++readIndex)
        EXPECT_EQ(memcmp(destination.data() + readIndex * source.size(), source.data(), source.size()), 0);
}


TEST(AsyncStreamIO, DecompressedSizeMismatchFails)
{
    const festd::vector<std::byte> source(256, std::byte{ 0x4b });
    auto compressor = Compression::Compressor::Create(Compression::Method::kZstd);
    festd::vector<std::byte> compressed(static_cast<uint32_t>(compressor.GetBounds(source.size())));
    const Compression::CompressionResult compressionResult =
        compressor.Compress(source.data(), source.size(), compressed.data(), compressed.size());
    ASSERT_EQ(compressionResult.m_result, Compression::ResultCode::kSuccess);
    compressed.resize(static_cast<uint32_t>(compressionResult.m_compressedSize));

    const IO::Path path = MakeTestPath("decompressed-size-mismatch");
    WriteTestFile(path, compressed);

    festd::pmr::vector<std::byte> destination;
    CompletionLatch latch;
    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = compressed.size() });
    batch.ReadAppend(destination, Compression::Method::kZstd, compressed.size(), source.size() + 1);
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = SubmitAndWait(batch, latch);
    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kFailed);
    EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kDecompressionError);
}


TEST(AsyncStreamIO, TruncatedCompressedRead)
{
    RunFailedCompressedRead(64, Compression::Method::kZstd, IO::ResultCode::kDecompressionError);
}


TEST(AsyncStreamIO, DecompressionFailure)
{
    RunFailedCompressedRead(32, Compression::Method::kZstd, IO::ResultCode::kDecompressionError);
}


TEST(AsyncStreamIO, QueuedCancellation)
{
    const festd::vector<std::byte> source = MakeAsyncTestData(128);
    const IO::Path path = MakeTestPath("cancel");
    WriteTestFile(path, source);

    festd::vector<std::byte> destination(source.size());
    CompletionLatch latch;

    IO::Async::Batch batch({ .m_filePath = path, .m_byteOffset = 0, .m_byteSize = source.size() });
    batch.Read(destination.data(), destination.size());
    batch.InvokeOnCompletion([&] {
        latch.Signal();
    });

    auto controller = IO::Async::Read(batch, IO::Priority::kNormal);
    controller->Cancel();
    ASSERT_TRUE(latch.Wait());

    EXPECT_EQ(controller->GetStatus(), IO::Async::Status::kCanceled);
    EXPECT_EQ(controller->GetLastOperationResult(), IO::ResultCode::kCanceled);
}


TEST(AsyncStreamIO, HigherPriorityRunsFirst)
{
    constexpr uint32_t kOperationCount = 6;
    constexpr IO::Priority kPriorities[kOperationCount] = {
        IO::Priority::kLow,  IO::Priority::kNormal, IO::Priority::kHighest,
        IO::Priority::kHigh, IO::Priority::kNormal, IO::Priority::kNormal + 1,
    };

    // Reads of a missing file complete as soon as the scheduler takes them from the queue, so callbacks run in queue order.
    const IO::Path path{ "async-stream-io-missing-file.bin" };
    std::byte destination[1];

    // The callback runs on the scheduler thread and blocks it until all operations are in the queue.
    CompletionLatch isBlocked;
    CompletionLatch canContinue;
    IO::Async::Batch blocker({ .m_filePath = path });
    blocker.Read(destination, sizeof(destination));
    blocker.InvokeOnCompletion([&] {
        isBlocked.Signal();
        canContinue.Wait();
    });
    const auto blockerController = IO::Async::Read(blocker, IO::Priority::kNormal);
    isBlocked.Wait();

    CompletionLatch latch{ kOperationCount };
    festd::fixed_vector<uint32_t, kOperationCount> order;
    for (uint32_t operationIndex = 0; operationIndex < kOperationCount; ++operationIndex)
    {
        IO::Async::Batch batch({ .m_filePath = path });
        batch.Read(destination, sizeof(destination));
        batch.InvokeOnCompletion([&, operationIndex] {
            order.push_back(operationIndex);
            latch.Signal();
        });
        IO::Async::Read(batch, kPriorities[operationIndex]);
    }

    canContinue.Signal();
    latch.Wait();

    constexpr uint32_t kExpectedOrder[kOperationCount] = { 2, 3, 5, 1, 4, 0 };
    for (uint32_t index = 0; index < kOperationCount; ++index)
        EXPECT_EQ(order[index], kExpectedOrder[index]);
}


TEST(StreamBase, WriteFromStreamStopsAtTheEnd)
{
    const festd::vector<std::byte> data = MakeAsyncTestData(700);
    IO::ReadOnlyMemoryStream source(data);
    IO::WriteOnlyMemoryStream destination;

    EXPECT_EQ(destination.WriteFromStream(&source, 2000), data.size());
    EXPECT_EQ(destination.Length(), data.size());

    festd::pmr::vector<std::byte> written;
    destination.DumpAll(written);
    ASSERT_EQ(written.size(), data.size());
    EXPECT_EQ(memcmp(written.data(), data.data(), data.size()), 0);
}


TEST(StreamBase, WriteFromStreamHandlesPartialReads)
{
    const festd::vector<std::byte> data = MakeAsyncTestData(1500);
    PartialReadStream source(data);
    IO::WriteOnlyMemoryStream destination;

    EXPECT_EQ(destination.WriteFromStream(&source, 1200), 1200);

    festd::pmr::vector<std::byte> written;
    destination.DumpAll(written);
    ASSERT_EQ(written.size(), 1200);
    EXPECT_EQ(memcmp(written.data(), data.data(), written.size()), 0);
}


TEST(ReadOnlyMemoryStream, CursorSeekEofAndClose)
{
    const std::array data{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 4 } };
    IO::ReadOnlyMemoryStream stream(data);
    std::array<std::byte, 3> destination{};

    EXPECT_TRUE(stream.IsOpen());
    EXPECT_EQ(stream.ReadToBuffer(destination.data(), 2), 2);
    EXPECT_EQ(stream.Tell(), 2);
    EXPECT_EQ(destination[0], data[0]);
    EXPECT_EQ(destination[1], data[1]);

    EXPECT_EQ(stream.ReadToBuffer(destination.data(), destination.size()), 2);
    EXPECT_EQ(stream.Tell(), data.size());
    EXPECT_EQ(stream.ReadToBuffer(destination.data(), 1), 0);

    EXPECT_EQ(stream.Seek(-2, IO::SeekMode::kCurrent), IO::ResultCode::kSuccess);
    EXPECT_EQ(stream.Tell(), 2);
    EXPECT_EQ(stream.Seek(3, IO::SeekMode::kCurrent), IO::ResultCode::kInvalidSeek);
    EXPECT_EQ(stream.Tell(), 2);
    EXPECT_EQ(stream.Seek(-5, IO::SeekMode::kEnd), IO::ResultCode::kInvalidSeek);
    EXPECT_EQ(stream.Tell(), 2);
    EXPECT_EQ(stream.Seek(Constants::kMinValue<intptr_t>, IO::SeekMode::kCurrent), IO::ResultCode::kInvalidSeek);
    EXPECT_EQ(stream.Tell(), 2);
    EXPECT_EQ(stream.Seek(0, IO::SeekMode::kBegin), IO::ResultCode::kSuccess);

    stream.Close();
    EXPECT_FALSE(stream.IsOpen());
    EXPECT_EQ(stream.Length(), 0);
    EXPECT_EQ(stream.Tell(), 0);
    EXPECT_EQ(stream.ReadToBuffer(destination.data(), 1), 0);
    EXPECT_EQ(stream.Seek(0, IO::SeekMode::kBegin), IO::ResultCode::kInvalidSeek);
}


TEST(ReadOnlyMemoryStream, EmptyOpenStream)
{
    IO::ReadOnlyMemoryStream stream;
    EXPECT_FALSE(stream.IsOpen());

    stream.OpenInPlace(nullptr, 0);
    EXPECT_TRUE(stream.IsOpen());
    EXPECT_EQ(stream.ReadToBuffer(nullptr, 0), 0);
    EXPECT_EQ(stream.Seek(0, IO::SeekMode::kEnd), IO::ResultCode::kSuccess);
    EXPECT_EQ(stream.Seek(1, IO::SeekMode::kBegin), IO::ResultCode::kInvalidSeek);
    EXPECT_EQ(stream.Tell(), 0);
}
