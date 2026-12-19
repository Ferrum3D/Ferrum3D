#include <Core/IO/BaseIO.h>
#include <Core/IO/BaseIOPrivate.h>
#include <Core/IO/FileStream.h>
#include <Core/IO/Platform/PlatformFile.h>
#include <Core/IO/Platform/PlatformPath.h>

namespace FE::IO
{
    bool File::Exists(const festd::string_view path)
    {
        return Platform::FileExists(path);
    }


    ResultCode File::Delete(const festd::string_view path)
    {
        return Platform::DeleteFilePath(path);
    }


    ResultCode File::Move(const festd::string_view source, const festd::string_view destination)
    {
        return Platform::MoveFilePath(source, destination, false);
    }


    ResultCode File::Replace(const festd::string_view source, const festd::string_view destination)
    {
        return Platform::MoveFilePath(source, destination, true);
    }


    namespace
    {
        struct StandardFiles final
        {
            Threading::SpinLock m_locks[festd::to_underlying(StandardDescriptor::kCount)];
            FileStream m_files[festd::to_underlying(StandardDescriptor::kCount)];

            StandardFiles()
            {
                for (uint32_t i = 0; i < festd::size(m_files); ++i)
                {
                    m_files[i].SetBufferAllocator(Env::GetStaticAllocator(Memory::StaticAllocatorType::kLinear));
                    m_files[i].OpenInPlace(static_cast<StandardDescriptor>(i));
                }
            }
        };

        StandardFiles* GStandardFiles;
    } // namespace


    void Internal::Init(std::pmr::memory_resource* allocator)
    {
        FE_Assert(GStandardFiles == nullptr, "Standard files already initialized");
        GStandardFiles = Memory::New<StandardFiles>(allocator);
    }


    void Internal::Shutdown()
    {
        FE_Assert(GStandardFiles != nullptr, "Standard files not initialized");
        GStandardFiles->~StandardFiles();
        GStandardFiles = nullptr;
    }


    festd::string_view GetResultDesc(const ResultCode code)
    {
        switch (code)
        {
        case ResultCode::kSuccess:
            return "Success";
        case ResultCode::kCanceled:
            return "Operation was canceled";
        case ResultCode::kPermissionDenied:
            return "Permission denied";
        case ResultCode::kNoFileOrDirectory:
            return "No such file or directory";
        case ResultCode::kFileExists:
            return "File already exists";
        case ResultCode::kFileTooLarge:
            return "File is too large";
        case ResultCode::kFilenameTooLong:
            return "Filename is too long";
        case ResultCode::kNotDirectory:
            return "Not a directory";
        case ResultCode::kIsDirectory:
            return "Is a directory";
        case ResultCode::kDirectoryNotEmpty:
            return "Directory is not empty";
        case ResultCode::kTooManyOpenFiles:
            return "Too many files are open";
        case ResultCode::kInvalidSeek:
            return "Invalid seek operation";
        case ResultCode::kIOError:
            return "IO error";
        case ResultCode::kDeadLock:
            return "Resource deadlock would occur";
        case ResultCode::kNotSupported:
            return "Operation is not supported";
        case ResultCode::kInvalidArgument:
            return "Argument value has not been accepted";
        case ResultCode::kInvalidFormat:
            return "Invalid file format";
        case ResultCode::kDecompressionError:
            return "Block file decompression failed";
        case ResultCode::kBusy:
            return "Resource is busy";
        case ResultCode::kBrokenPipe:
            return "The other end of the pipe has closed";
        case ResultCode::kTimedOut:
            return "Operation timed out";
        case ResultCode::kUnknownError:
        default:
            return "Unknown error";
        }
    }


    void Flush(const StandardDescriptor descriptor)
    {
        const uint32_t streamIndex = festd::to_underlying(descriptor);
        std::lock_guard lock{ GStandardFiles->m_locks[streamIndex] };
        FileStream& stream = GStandardFiles->m_files[streamIndex];
        stream.FlushWrites();
    }


    void Internal::FormatBufferFileAdapter::append(const char* str, const uint32_t length)
    {
        std::lock_guard lock{ GStandardFiles->m_locks[m_streamIndex] };
        FileStream& stream = GStandardFiles->m_files[m_streamIndex];
        m_bytesWritten += stream.WriteFromBuffer(str, length);
    }


    Internal::FormatBufferFileAdapter Internal::FormatBufferFileAdapter::Create(const StandardDescriptor descriptor)
    {
        return FormatBufferFileAdapter{ .m_streamIndex = festd::to_underlying(descriptor) };
    }


    namespace
    {
        using DirectoryCallback = festd::fixed_function<48, bool(const DirectoryEntry&)>;


        ResultCode IterateDirectory(const festd::string_view path, const festd::string_view pattern, const bool isRecursive,
                                    const DirectoryCallback& f)
        {
            // The parameters only reference the path, so it must outlive the iteration.
            const Path absolutePath = GetAbsolutePath(path);
            if (absolutePath.empty())
                return ResultCode::kInvalidArgument;

            Platform::DirectoryIterationParams params;
            params.m_path = absolutePath;
            params.m_pattern = pattern;
            params.m_isRecursive = isRecursive;
            params.m_callbackData = reinterpret_cast<uintptr_t>(&f);
            params.m_callback = [](const uintptr_t callbackData, const DirectoryEntry& entry) {
                return (*reinterpret_cast<const DirectoryCallback*>(callbackData))(entry);
            };

            return Platform::IterateDirectory(params);
        }
    } // namespace


    ResultCode Directory::Traverse(const festd::string_view path, const festd::string_view pattern,
                                   const festd::fixed_function<48, bool(const DirectoryEntry&)>& f)
    {
        FE_PROFILER_ZONE_TEXT("%.*s", path.size(), path.data());
        return IterateDirectory(path, pattern, false, f);
    }


    ResultCode Directory::TraverseRecursively(const festd::string_view path, const festd::string_view pattern,
                                              const festd::fixed_function<48, bool(const DirectoryEntry&)>& f)
    {
        FE_PROFILER_ZONE_TEXT("%.*s", path.size(), path.data());
        return IterateDirectory(path, pattern, true, f);
    }


    bool Directory::Exists(const festd::string_view path)
    {
        return Bit::AnySet(Platform::GetFileAttributeFlags(path), FileAttributeFlags::kDirectory);
    }


    ResultCode Directory::Create(const festd::string_view path)
    {
        FE_PROFILER_ZONE_TEXT("%.*s", path.size(), path.data());

        const Path absolutePath = GetAbsolutePath(path);
        if (absolutePath.empty())
            return ResultCode::kInvalidArgument;

        const uint32_t rootSize = PathParser::GetAnchorSize(absolutePath.data(), absolutePath.size());

        ResultCode result = ResultCode::kSuccess;
        TraversePath(absolutePath, [rootSize, &result](const festd::string_view directory) {
            // The root exists and cannot be created.
            if (directory.size() <= rootSize)
                return true;

            result = Platform::CreateDirectoryPath(directory);
            return result == ResultCode::kSuccess;
        });

        return result;
    }


    ResultCode Directory::CreateParent(const PathView file)
    {
        const PathView parent = file.parent_path();
        return parent.empty() ? ResultCode::kSuccess : Create(parent);
    }


    ResultCode Directory::Delete(const festd::string_view path)
    {
        return Platform::DeleteDirectoryPath(path);
    }
} // namespace FE::IO
