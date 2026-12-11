#include <AssetBuilder/ArtifactWriter.h>
#include <AssetBuilder/PipelineInternal.h>
#include <Framework/UI/FontAsset.h>
#include <cstring>

namespace FE::AssetBuilder::Internal
{
    namespace
    {
        //! sfnt versions of TrueType ("\0\1\0\0", "true") and OpenType ("OTTO") fonts.
        [[nodiscard]] bool IsFontFile(const festd::span<const std::byte> data)
        {
            if (data.size() < 4)
                return false;

            const char* tags[] = { "\x00\x01\x00\x00", "true", "OTTO" };
            for (const char* tag : tags)
            {
                if (memcmp(data.data(), tag, 4) == 0)
                    return true;
            }

            return false;
        }
    } // namespace


    bool ImportFont(const IO::Path& sourcePath, const IO::Path& sourceReference, const IO::Path& assetFilePath)
    {
        festd::vector<std::byte> sourceBytes;
        if (!ReadFile(sourcePath, sourceBytes))
            return false;

        if (!IsFontFile(sourceBytes))
        {
            Logger::LogError("Source '{}' is not a TrueType or OpenType font", sourcePath);
            return false;
        }

        AssetFile previous;
        const AssetFile* previousPtr;
        if (!LoadPreviousAssetFile(assetFilePath, previous, previousPtr))
            return false;

        AssetFile assetFile;
        assetFile.m_sourcePath = sourceReference;
        AssetFileArtifact& font = assetFile.m_artifacts.emplace_back();
        if (!InitializeArtifact(font, previousPtr, "Font/Primary", "Font", Rtti::GetTypeID<UI::FontAsset>()))
            return false;

        AppendRemovedArtifacts(assetFile, previousPtr);

        if (!SaveAssetFile(assetFilePath, assetFile))
        {
            Logger::LogError("Failed to write asset file '{}'", assetFilePath);
            return false;
        }

        Logger::LogInfo("Imported font '{}' as '{}'", sourcePath, assetFilePath);
        return true;
    }


    bool BuildFontArtifact(const BuildRequest& request)
    {
        if (!IsFontFile(request.m_sourceData))
        {
            Logger::LogError("Font product '{}' source '{}' is not a TrueType or OpenType font",
                             request.m_artifact.m_name,
                             request.m_sourcePath);
            return false;
        }

        UI::FontAsset asset;
        asset.m_data.assign(request.m_sourceData.begin(), request.m_sourceData.end());

        ArtifactWriter writer(request.m_outputDirectory, request.m_artifact.m_assetId, request.m_artifact.m_assetTypeId);
        if (!writer.WriteHeader(asset) || !writer.Finish())
            return false;

        *request.m_resultArtifactId = writer.GetArtifactID();
        return true;
    }
} // namespace FE::AssetBuilder::Internal
