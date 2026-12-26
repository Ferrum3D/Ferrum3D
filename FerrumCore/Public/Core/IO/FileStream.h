#pragma once
#include <Core/IO/Path.h>
#include <Core/IO/StreamBase.h>
#include <festd/fixed_function.h>

namespace FE::IO
{
    //! @brief A buffered synchronous file stream.
    //!
    //! Use the asynchronous API (IO::Async::Read) to load data in jobs.
    struct FileStream final : public BufferedStream
    {
        FE_RTTI("25BF9144-CF17-4085-B0D4-F269D5F7CCB7");

        explicit FileStream(std::pmr::memory_resource* bufferAllocator = nullptr)
            : BufferedStream(bufferAllocator)
        {
        }

        FileStream(const FileStream&) = delete;
        FileStream& operator=(const FileStream&) = delete;

        FileStream(FileStream&& other) noexcept;
        FileStream& operator=(FileStream&& other) noexcept;

        ~FileStream() override
        {
            Close();
        }

        //! @brief Open a standard stream of the process.
        [[nodiscard]] static Rc<FileStream> Open(StandardDescriptor standardDescriptor,
                                                 std::pmr::memory_resource* bufferAllocator = nullptr);

        //! @brief Open a file.
        //!
        //! @param fileName        The path of the file.
        //! @param openMode        The mode to open the file with.
        //! @param bufferAllocator The allocator of the write buffer or nullptr to use the default one.
        //!
        //! @return The stream or the error code.
        [[nodiscard]] static festd::expected<Rc<FileStream>, ResultCode> Open(
            festd::string_view fileName, OpenMode openMode, std::pmr::memory_resource* bufferAllocator = nullptr);

        //! @brief Open a standard stream using an existing object.
        void OpenInPlace(StandardDescriptor standardDescriptor);

        [[nodiscard]] bool SeekAllowed() const override;
        [[nodiscard]] bool IsOpen() const override;
        ResultCode Seek(intptr_t offset, SeekMode seekMode) override;
        [[nodiscard]] uintptr_t Tell() const override;
        [[nodiscard]] size_t Length() const override;
        size_t ReadToBuffer(void* buffer, size_t byteSize) override;
        festd::string_view GetName() override;
        [[nodiscard]] OpenMode GetOpenMode() const override;
        [[nodiscard]] FileStats GetStats() const override;
        void Close() override;
        void FlushWrites() override;

        friend void swap(FileStream& lhs, FileStream& rhs) noexcept;

    private:
        Path m_name;
        Platform::FileHandle m_handle;
        FileStats m_stats{};
        OpenMode m_openMode = OpenMode::kNone;

        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        size_t WriteImpl(const void* buffer, size_t byteSize) override;
    };


    //! @brief Write a file through a temporary sibling that replaces it only after the writer succeeded, so a failed or
    //! interrupted write leaves the previous file intact.
    bool WriteFileAtomically(const Path& path, const festd::fixed_function<48, bool(FileStream&)>& writer);
} // namespace FE::IO
