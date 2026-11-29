#pragma once
#include <Core/IO/Path.h>

namespace FE::Commands
{
    //! @brief Builds the artifacts of asset files that commands change, e.g. a saved world.
    //!
    //! DevTools does not depend on the asset pipeline; applications that have it, such as the editor, provide this service.
    struct AssetBuildService
    {
        //! @brief Build the artifacts of an asset definition file; false when the build failed.
        virtual bool BuildAsset(const IO::Path& assetFile) = 0;

    protected:
        ~AssetBuildService() = default;
    };
} // namespace FE::Commands
