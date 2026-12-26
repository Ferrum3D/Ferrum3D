#include <AssetBuilder/AssetFile.h>


namespace FE::AssetBuilder
{
    bool LoadAssetFile(const IO::Path& path, AssetFile& result)
    {
        return IO::LoadAssetDefinition(path, result);
    }


    bool SaveAssetFile(const IO::Path& path, const AssetFile& assetFile)
    {
        return IO::SaveAssetDefinition(path, assetFile);
    }
} // namespace FE::AssetBuilder
