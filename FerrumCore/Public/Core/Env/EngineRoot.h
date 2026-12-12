#pragma once
#include <Core/Base/CompilerTraits.h>
#include <Core/IO/Path.h>

namespace FE::Env
{
    //! @brief Marker file at the root of the engine source tree.
    inline constexpr festd::string_view kEngineRootMarker = ".ferrum-engine-root";

#if FE_DEVELOPMENT
    //! @brief Root of the engine source tree, from which development builds read the shader sources of engine modules.
    //!
    //! `--engine-root <path>` names it; otherwise it is the nearest directory above the executable with the engine root marker,
    //! such as the repository of a build tree inside it. Empty when neither finds one, e.g. in a build distributed without the
    //! engine sources; such a build reads shader sources from the packages in the catalog.
    [[nodiscard]] const IO::Path& GetEngineRoot();
#endif
} // namespace FE::Env
