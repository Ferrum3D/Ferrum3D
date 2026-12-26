#pragma once
#include <Core/IO/Path.h>
#include <Core/RTTI/RTTI.h>
#include <Core/Time/DateTime.h>

namespace FE::Platform
{
    //! @brief An operating system file handle.
    struct FileHandle final : public TypedHandle<FileHandle, uint64_t>
    {
        //! @brief Create the handle from the value returned by the operating system.
        static FileHandle FromPointer(const void* ptr)
        {
            return FileHandle{ reinterpret_cast<uint64_t>(ptr) };
        }
    };
} // namespace FE::Platform


namespace FE::IO
{
    struct IStream;
    struct FileStream;

    namespace Async
    {
        struct IController;
        struct Batch;


        //! @brief The state of an asynchronous operation.
        enum class Status
        {
            kQueued,
            kRunning,
            kCanceled,
            kSucceeded,
            kFailed,
        };


        //! @brief Check if the operation has finished, successfully or not.
        constexpr bool IsFinalStatus(const Status status)
        {
            switch (status)
            {
            case Status::kCanceled:
            case Status::kSucceeded:
            case Status::kFailed:
                return true;
            default:
                return false;
            }
        }
    } // namespace Async

    //! @brief Represents an I/O result code.
    enum class ResultCode : int32_t
    {
        kSuccess = 0,
        kCanceled = 1,             //!< Operation was canceled.
        kPermissionDenied = -1,    //!< Permission denied.
        kNoFileOrDirectory = -2,   //!< No such file or directory.
        kFileExists = -3,          //!< File already exists.
        kFileTooLarge = -4,        //!< File is too large.
        kFilenameTooLong = -5,     //!< Filename is too long.
        kNotDirectory = -6,        //!< Not a directory.
        kIsDirectory = -7,         //!< Is a directory.
        kDirectoryNotEmpty = -8,   //!< Directory is not empty.
        kTooManyOpenFiles = -9,    //!< Too many files are open.
        kInvalidSeek = -10,        //!< Invalid seek operation.
        kIOError = -11,            //!< IO error.
        kDeadLock = -12,           //!< Resource deadlock would occur.
        kNotSupported = -13,       //!< Operation is not supported.
        kInvalidArgument = -14,    //!< Argument value has not been accepted.
        kInvalidFormat = -15,      //!< Invalid file format.
        kDecompressionError = -16, //!< Decompression failed.
        kBusy = -17,               //!< Resource is busy.
        kBrokenPipe = -18,         //!< The other end of a pipe has closed.
        kTimedOut = -19,           //!< Operation timed out.
        kUnknownError = kDefaultErrorCode<ResultCode>,
    };

    //! @brief Get the description of a result code.
    festd::string_view GetResultDesc(ResultCode code);


    //! Timeout that never elapses.
    inline constexpr uint32_t kInfiniteTimeout = Constants::kMaxValue<uint32_t>;


    //! @brief I/O operation priority.
    //!
    //! To make a more fine-grained request priority class
    //! use addition and subtraction, e.g. IO::Priority::kNormal + 123
    //! would be somewhere between normal and high priorities.
    //!
    //! The difference between two consecutive priority levels is Priority::kLevelDiff.
    enum class Priority : int32_t
    {
        kLevelBits = 20,
        kLevelDiff = 1 << kLevelBits,

        kLowest = 0,
        kLow = 1 << kLevelBits,
        kNormal = 2 << kLevelBits,
        kHigh = 3 << kLevelBits,
        kHighest = 4 << kLevelBits,
    };


    constexpr Priority operator-(const Priority lhs, const int32_t rhs)
    {
        return static_cast<Priority>(festd::to_underlying(lhs) - rhs);
    }


    constexpr Priority operator+(const Priority lhs, const int32_t rhs)
    {
        return static_cast<Priority>(festd::to_underlying(lhs) + rhs);
    }


    //! @brief Physical file and optional bounded byte range selected by a resolver.
    //!
    //! A zero m_byteSize means the caller may read to the physical end of the file. Nonzero ranges are relative to m_byteOffset
    //! and must be honored by asynchronous batch operations.
    struct ResolvedDataSource final
    {
        //! Absolute or otherwise fully resolved physical file path.
        Path m_filePath;

        //! First physical byte belonging to this logical source.
        size_t m_byteOffset = 0;

        //! Bounded logical source length, or zero when the length is not specified.
        size_t m_byteSize = 0;

        FE_RTTI_Reflect("B145A01F-A910-45BA-A193-34789214C185");
        FE_RTTI_Serialize();

        //! @brief True when resolution produced a physical file path.
        [[nodiscard]] bool IsValid() const
        {
            return !m_filePath.empty();
        }
    };


    //! Stable identity of a logical asset, independent of source paths and compiled generations.
    using AssetID = Uuid;

    //! Identity of one immutable compiled representation of a logical asset.
    using ArtifactID = Uuid;

    //! Identity of one compilation request, including logical inputs, settings, tools, platform, and dependencies.
    using BuildKey = Uuid;


    //! @brief Standard stream of the process.
    enum class StandardDescriptor : uint32_t
    {
        kStdin,
        kStdout,
        kStderr,

        kCount,
    };


    namespace Internal
    {
        struct FormatBufferFileAdapter final
        {
            void append(const char* str, uint32_t length);

            void append(const festd::string_view str)
            {
                append(str.data(), str.size());
            }

            void append(const char c)
            {
                append(&c, 1);
            }

            uint32_t m_streamIndex = 0;
            size_t m_bytesWritten = 0;

            static FormatBufferFileAdapter Create(StandardDescriptor descriptor);
        };
    } // namespace Internal


    //! @brief Format a string and write it to a standard stream.
    //!
    //! @param descriptor The stream to write to.
    //! @param fmt        The format string, see Fmt::Format.
    //! @param args       The arguments to format.
    //!
    //! @return The number of bytes written.
    template<class... TArgs>
    size_t PrintTo(const StandardDescriptor descriptor, festd::string_view fmt, TArgs&&... args)
    {
        auto adapter = Internal::FormatBufferFileAdapter::Create(descriptor);
        Fmt::FormatTo(adapter, fmt, args...);
        return adapter.m_bytesWritten;
    }


    //! @brief Same as PrintTo, followed by a line break.
    template<class... TArgs>
    size_t PrintLnTo(const StandardDescriptor descriptor, festd::string_view fmt, TArgs&&... args)
    {
        auto adapter = Internal::FormatBufferFileAdapter::Create(descriptor);
        Fmt::FormatTo(adapter, fmt, args...);
        adapter.append('\n');
        return adapter.m_bytesWritten;
    }


    //! @brief Format a string and write it to the standard output.
    //!
    //! @return The number of bytes written.
    template<class... TArgs>
    size_t Print(festd::string_view fmt, TArgs&&... args)
    {
        return PrintTo<TArgs...>(StandardDescriptor::kStdout, fmt, std::forward<TArgs>(args)...);
    }

    //! @brief Format a string and write it to the standard error stream.
    //!
    //! @return The number of bytes written.
    template<class... TArgs>
    size_t EPrint(festd::string_view fmt, TArgs&&... args)
    {
        return PrintTo<TArgs...>(StandardDescriptor::kStderr, fmt, std::forward<TArgs>(args)...);
    }

    //! @brief Same as Print, followed by a line break.
    template<class... TArgs>
    size_t PrintLn(festd::string_view fmt, TArgs&&... args)
    {
        return PrintLnTo<TArgs...>(StandardDescriptor::kStdout, fmt, std::forward<TArgs>(args)...);
    }

    //! @brief Same as EPrint, followed by a line break.
    template<class... TArgs>
    size_t EPrintLn(festd::string_view fmt, TArgs&&... args)
    {
        return PrintLnTo<TArgs...>(StandardDescriptor::kStderr, fmt, std::forward<TArgs>(args)...);
    }

    inline size_t PrintLn()
    {
        return PrintTo(StandardDescriptor::kStdout, "\n");
    }

    inline size_t EPrintLn()
    {
        return PrintTo(StandardDescriptor::kStderr, "\n");
    }


    //! @brief Write the buffered output of a standard stream.
    void Flush(StandardDescriptor descriptor);


    //! @brief The size and the time stamps of a file.
    struct FileStats final
    {
        DateTime<TZ::UTC> m_creationTime;
        DateTime<TZ::UTC> m_modificationTime;
        DateTime<TZ::UTC> m_accessTime;
        uint64_t m_byteSize;
    };


    //! @brief The attributes of a file.
    enum class FileAttributeFlags : uint32_t
    {
        kNone = 0,
        kHidden = 1u << 0,
        kDirectory = 1u << 1,
        kReadOnly = 1u << 2,
        kInvalid = 1u << 31,
    };

    FE_ENUM_OPERATORS(FileAttributeFlags);


    //! @brief File open mode.
    //!
    //! The modes which allow writing have the kWriteOnly flag set.
    //! The modes which allow reading have the kReadOnly flag set.
    enum class OpenMode
    {
        kNone = 0,
        kReadOnly = 1 << 6,
        kWriteOnly = 1 << 7,
        kAppend = kWriteOnly | 1,
        kCreate = kWriteOnly | 2,
        kCreateNew = kWriteOnly | 3,
        kTruncate = kWriteOnly | 4,
        kReadWrite = kReadOnly | kWriteOnly,
    };


    //! @brief A file or a directory found during enumeration of a directory.
    struct DirectoryEntry final
    {
        PathView m_path;
        FileAttributeFlags m_attributes = FileAttributeFlags::kNone;
        FileStats m_stats;
    };


    //! @brief Check if a file opened with this mode can be written.
    constexpr bool IsWriteAllowed(const OpenMode mode)
    {
        return (festd::to_underlying(mode) & festd::to_underlying(OpenMode::kWriteOnly)) != 0;
    }


    //! @brief Check if a file opened with this mode can be read.
    constexpr bool IsReadAllowed(const OpenMode mode)
    {
        return (festd::to_underlying(mode) & festd::to_underlying(OpenMode::kReadOnly)) != 0;
    }


    //! @brief The position a seek offset is relative to.
    enum class SeekMode
    {
        kBegin,
        kEnd,
        kCurrent
    };


    //! @brief Get the display name of a standard stream.
    inline const char* GetStandardDescriptorName(const StandardDescriptor descriptor)
    {
        switch (descriptor)
        {
        default:
            FE_DebugBreak();
            return "<Unknown>";

        case StandardDescriptor::kStdin:
            return "STDIN";
        case StandardDescriptor::kStdout:
            return "STDOUT";
        case StandardDescriptor::kStderr:
            return "STDERR";
        }
    }


    //! @brief Get the open mode of a standard stream: read-only for input and write-only for output.
    inline OpenMode GetStandardDescriptorOpenMode(const StandardDescriptor descriptor)
    {
        switch (descriptor)
        {
        default:
            FE_DebugBreak();
            return OpenMode::kNone;

        case StandardDescriptor::kStdin:
            return OpenMode::kReadOnly;
        case StandardDescriptor::kStdout:
        case StandardDescriptor::kStderr:
            return OpenMode::kAppend;
        }
    }


    namespace File
    {
        //! @brief Test whether a file exists.
        bool Exists(festd::string_view path);

        //! @brief Delete a file. Missing files are treated as successfully deleted.
        ResultCode Delete(festd::string_view path);

        //! @brief Move a file without replacing an existing destination.
        ResultCode Move(festd::string_view source, festd::string_view destination);

        //! @brief Atomically replace a destination with a source file from the same volume.
        ResultCode Replace(festd::string_view source, festd::string_view destination);
    } // namespace File


    namespace Directory
    {
        //! @brief Test whether a directory exists.
        bool Exists(festd::string_view path);

        //! @brief Create a directory and every missing parent directory.
        ResultCode Create(festd::string_view path);

        //! @brief Create the parent of a file, succeeding immediately for a bare filename.
        ResultCode CreateParent(PathView file);

        //! @brief Delete an empty directory. Missing directories are treated as successfully deleted.
        ResultCode Delete(festd::string_view path);

        //! @brief Iterate over the entries of a directory without descending into subdirectories.
        //!
        //! @param path    Path to the directory to iterate over.
        //! @param pattern Wildcard pattern that files must match; subdirectories are always visited.
        //! @param f       The function to be called for each directory entry; returning false stops the iteration.
        ResultCode Traverse(festd::string_view path, festd::string_view pattern,
                            const festd::fixed_function<48, bool(const DirectoryEntry&)>& f);


        //! @brief Iterate over a directory recursively.
        //!
        //! @param path    Path to the directory to iterate over.
        //! @param pattern Wildcard pattern.
        //! @param f       The function to be called for each directory entry.
        ResultCode TraverseRecursively(festd::string_view path, festd::string_view pattern,
                                       const festd::fixed_function<48, bool(const DirectoryEntry&)>& f);


        //! @brief Iterate over a directory recursively.
        //!
        //! @param path    Path to the directory to iterate over.
        //! @param f       The function to be called for each directory entry.
        inline ResultCode TraverseRecursively(const festd::string_view path,
                                              const festd::fixed_function<48, bool(const DirectoryEntry&)>& f)
        {
            return TraverseRecursively(path, "*", f);
        }
    } // namespace Directory
} // namespace FE::IO
