#pragma once
#include <Core/IO/BaseIO.h>
#include <Core/IO/Path.h>
#include <festd/string.h>

namespace FE::Framework
{
    //! @brief Settings of a project, stored as a JSON document in its project file.
    //!
    //! Development builds load the file that --project names. Shipping executables embed it, so they run from the executable and
    //! the built artifacts alone; their paths are relative to the executable instead.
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

        //! World asset that the game and the editor open first; the --world option replaces it.
        IO::AssetID m_world = IO::AssetID::kNull;
    };


    //! @brief Load a project file; the error says why it could not be loaded.
    [[nodiscard]] festd::expected<Project, festd::fixed_string> LoadProject(const IO::Path& path);

    //! @brief Read the contents of a project file, e.g. the one that a shipping executable embeds.
    [[nodiscard]] festd::expected<Project, festd::fixed_string> ParseProject(festd::span<const std::byte> contents);

    //! @brief Save a project file; a failed save leaves the file it replaces intact.
    bool SaveProject(const IO::Path& path, const Project& project);

    //! @brief Absolute path of a path in a project file, which is relative to the directory of that file.
    [[nodiscard]] IO::Path ResolveProjectPath(const IO::Path& projectPath, const IO::Path& path);
} // namespace FE::Framework
