#pragma once
#include <Core/IO/Path.h>
#include <festd/string.h>

namespace FE::Framework
{
    //! @brief Settings of a project, stored as a JSON document in its project file.
    struct Project final
    {
        FE_RTTI("5410B504-4343-4C2D-8F5C-F2BE7AD2375A");
        FE_RTTI_Reflect();
        FE_RTTI_Serialize();

        //! Application name of the game, also its window title.
        festd::string m_name;

        //! Cooked artifact catalog, relative to the project file.
        IO::Path m_assetDirectory;

        //! Optional shader sources of the project's own code, relative to the project file. Development builds compile them
        //! from there; other builds read the project's shader package in the catalog.
        IO::Path m_shaderDirectory;
    };


    //! @brief The project file at a path given on the command line, or project.json next to the executable if there is none.
    [[nodiscard]] IO::Path GetProjectPath(festd::string_view path);

    //! @brief Load a project file; the error says why it could not be loaded.
    [[nodiscard]] festd::expected<Project, festd::fixed_string> LoadProject(const IO::Path& path);

    //! @brief Save a project file; a failed save leaves the file it replaces intact.
    bool SaveProject(const IO::Path& path, const Project& project);

    //! @brief Absolute path of a path in a project file, which is relative to the directory of that file.
    [[nodiscard]] IO::Path ResolveProjectPath(const IO::Path& projectPath, const IO::Path& path);
} // namespace FE::Framework
