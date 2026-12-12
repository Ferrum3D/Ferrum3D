#pragma once
#include <Core/IO/Artifact.h>
#include <Core/IO/Path.h>

namespace FE::AssetBuilder
{
    //! @brief Read the primary object of a product built into an output directory, e.g. a build dependency of another product.
    bool ReadBuiltProduct(const IO::Path& outputRoot, IO::AssetID assetId, const Rtti::Type& type, void* result);


    template<class T>
    bool ReadBuiltProduct(const IO::Path& outputRoot, const IO::AssetID assetId, T& result)
    {
        return ReadBuiltProduct(outputRoot, assetId, Rtti::GetType<T>(), &result);
    }
} // namespace FE::AssetBuilder
