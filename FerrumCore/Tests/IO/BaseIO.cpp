#include <Core/IO/BaseIO.h>
#include <Core/IO/FileStream.h>
#include <Core/IO/MemoryStream.h>
#include <Core/Threading/Thread.h>
#include <gtest/gtest.h>
#include <thread>

namespace FE::IO::Tests
{
    namespace
    {
        void WriteText(const Path& path, const festd::string_view text)
        {
            auto fileResult = FileStream::Open(path, OpenMode::kCreate);
            ASSERT_TRUE(fileResult);
            ASSERT_EQ((*fileResult)->WriteFromBuffer(text.data(), text.size()), text.size());
            (*fileResult)->Close();
        }


        festd::string ReadText(const Path& path)
        {
            auto fileResult = FileStream::Open(path, OpenMode::kReadOnly);
            EXPECT_TRUE(fileResult);
            if (!fileResult)
                return {};

            festd::string result;
            result.resize(static_cast<uint32_t>((*fileResult)->Length()), 0);
            EXPECT_EQ((*fileResult)->ReadToBuffer(result.data(), result.size()), result.size());
            (*fileResult)->Close();
            return result;
        }
    } // namespace


    TEST(BaseIO, MovePreservesExistingFileAndReplaceSwapsAtomically)
    {
        const Path source = GetAbsolutePath("base-io-move-source.ferrum-test-file");
        const Path destination = GetAbsolutePath("base-io-move-destination.ferrum-test-file");
        File::Delete(source);
        File::Delete(destination);
        const auto deferCleanup = festd::defer([&] {
            File::Delete(source);
            File::Delete(destination);
        });

        WriteText(source, "new");
        WriteText(destination, "old");

        EXPECT_EQ(File::Move(source, destination), ResultCode::kFileExists);
        EXPECT_TRUE(File::Exists(source));
        EXPECT_EQ(ReadText(destination), "old");

        EXPECT_EQ(File::Replace(source, destination), ResultCode::kSuccess);
        EXPECT_FALSE(File::Exists(source));
        EXPECT_EQ(ReadText(destination), "new");
    }


    TEST(BaseIO, ReplaceWaitsForAnotherUserOfTheFile)
    {
        const Path source = GetAbsolutePath("base-io-replace-source.ferrum-test-file");
        const Path destination = GetAbsolutePath("base-io-replace-destination.ferrum-test-file");
        const auto deferCleanup = festd::defer([&] {
            File::Delete(source);
            File::Delete(destination);
        });

        WriteText(source, "new");
        WriteText(destination, "old");

        // Streams opened for writing do not let anybody else use the file.
        auto user = FileStream::Open(destination, OpenMode::kReadWrite);
        ASSERT_TRUE(user);
        EXPECT_NE(File::Replace(source, destination), ResultCode::kSuccess);
        EXPECT_TRUE(File::Exists(source));
        EXPECT_TRUE(File::Exists(destination));

        std::thread closingThread([&user] {
            Threading::Sleep(20);
            user.value()->Close();
        });
        EXPECT_EQ(File::Replace(source, destination), ResultCode::kSuccess);
        closingThread.join();
        EXPECT_FALSE(File::Exists(source));
        EXPECT_EQ(ReadText(destination), "new");
    }


    TEST(BaseIO, WriteOnlyMemoryStreamDumpsAllPages)
    {
        constexpr uint32_t kChunkSize = 40 * 1024;
        std::byte chunk[kChunkSize];
        memset(chunk, 0x5a, sizeof(chunk));

        WriteOnlyMemoryStream stream;
        EXPECT_EQ(stream.WriteFromBuffer(chunk, sizeof(chunk)), sizeof(chunk));
        EXPECT_EQ(stream.WriteFromBuffer(chunk, sizeof(chunk)), sizeof(chunk));
        EXPECT_EQ(stream.Length(), sizeof(chunk) * 2);
        EXPECT_EQ(stream.Tell(), sizeof(chunk) * 2);

        festd::pmr::vector<std::byte> result;
        stream.DumpAll(result);
        ASSERT_EQ(result.size(), sizeof(chunk) * 2);
        EXPECT_EQ(memcmp(result.data(), chunk, sizeof(chunk)), 0);
        EXPECT_EQ(memcmp(result.data() + sizeof(chunk), chunk, sizeof(chunk)), 0);
    }


    TEST(BaseIO, WriteOnlyMemoryStreamAcceptsLargeWrites)
    {
        std::byte bytes[80 * 1024];
        memset(bytes, 0x3c, sizeof(bytes));

        WriteOnlyMemoryStream stream;
        EXPECT_EQ(stream.WriteFromBuffer(bytes, sizeof(bytes)), sizeof(bytes));
        EXPECT_EQ(stream.Length(), sizeof(bytes));

        festd::pmr::vector<std::byte> result;
        stream.DumpAll(result);
        ASSERT_EQ(result.size(), sizeof(bytes));
        EXPECT_EQ(memcmp(result.data(), bytes, sizeof(bytes)), 0);
    }


    TEST(Directory, TraverseStaysInDirectory)
    {
        const Path root = GetAbsolutePath("traverse-test.ferrum-test-dir");
        const Path nested = root / "nested";
        const Path rootFile = root / "root.json";
        const Path nestedFile = nested / "nested.json";
        ASSERT_EQ(Directory::Create(nested), ResultCode::kSuccess);
        const auto deferCleanup = festd::defer([&] {
            File::Delete(rootFile);
            File::Delete(nestedFile);
            Directory::Delete(nested);
            Directory::Delete(root);
        });

        for (const Path& file : { rootFile, nestedFile })
        {
            auto stream = FileStream::Open(file, OpenMode::kCreate);
            ASSERT_TRUE(stream);
        }

        uint32_t fileCount = 0;
        uint32_t directoryCount = 0;
        ASSERT_EQ(Directory::Traverse(root,
                                      "*.json",
                                      [&](const DirectoryEntry& entry) {
                                          if (Bit::AnySet(entry.m_attributes, FileAttributeFlags::kDirectory))
                                              ++directoryCount;
                                          else
                                              ++fileCount;

                                          return true;
                                      }),
                  ResultCode::kSuccess);

        EXPECT_EQ(fileCount, 1u);
        EXPECT_EQ(directoryCount, 1u);
    }
} // namespace FE::IO::Tests
