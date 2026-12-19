#pragma once
#include <Core/IO/BaseIO.h>
#include <Core/IO/Path.h>

namespace FE::Platform
{
    IO::Path GetCurrentDirectory();
    void SetCurrentDirectory(festd::string_view path);

    IO::Path GetExecutablePath();

    IO::ResultCode CreateDirectoryPath(festd::string_view path);


    struct DirectoryIterationParams final
    {
        festd::string_view m_path;
        festd::string_view m_pattern;
        bool m_isRecursive = true;
        uintptr_t m_callbackData = 0;
        bool (*m_callback)(uintptr_t callbackData, const IO::DirectoryEntry& directoryEntry) = nullptr;
    };

    IO::ResultCode IterateDirectory(const DirectoryIterationParams& params);
} // namespace FE::Platform
