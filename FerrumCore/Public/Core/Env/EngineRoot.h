#pragma once
#include <Core/Base/CompilerTraits.h>
#include <Core/IO/Path.h>

namespace FE::Env
{
    //! @brief File next to each development executable that names the engine source tree the executable was built from.
    inline constexpr festd::string_view kEngineRootFileName = ".ferrum-engine-root";

#if FE_DEVELOPMENT
    //! @brief Root of the engine source tree, from which development builds read the shader sources of engine modules.
    //!
    //! Building anything with Ferrum takes the engine sources, so the build writes their root to the file named
    //! kEngineRootFileName next to every development executable; the root is the one the executable was built from, wherever
    //! the game's repository and build tree are. Empty, with an error logged, when the file is missing or names no directory.
    //! Shipping builds read shaders only from the packages in the catalog.
    [[nodiscard]] const IO::Path& GetEngineRoot();
#endif
} // namespace FE::Env
