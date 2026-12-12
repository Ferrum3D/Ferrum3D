#pragma once
#include <Core/IO/Artifact.h>
#include <Core/IO/Path.h>
#include <festd/span.h>

namespace FE::Graphics
{
    struct MaterialAsset;
    struct MaterialInstanceAsset;
    struct MaterialLibraryAsset;
} // namespace FE::Graphics

namespace FE::AssetBuilder
{
    struct MaterialBuildSettings final
    {
        FE_RTTI("A5F968E2-282C-4364-957B-DC52CC51014D");
        FE_RTTI_Reflect();
        FE_RTTI_Serialize();
    };


    struct MaterialInstanceBuildSettings final
    {
        FE_RTTI("42707CCB-1248-4ABB-A6A8-067B1D2D6A0B");
        FE_RTTI_Reflect();
        FE_RTTI_Serialize();
    };


    //! @brief Builds a material library from the Luau modules in a directory.
    struct MaterialLibraryBuildSettings final
    {
        FE_RTTI_Reflect("11D5FC65-068A-4611-975C-533034593D68");
        FE_RTTI_Serialize();

        //! Directory of the modules, relative to the source depot root.
        IO::Path m_rootDirectory;
    };


    struct MaterialProcessSettings final
    {
        IO::Path m_inputFile;
        IO::Path m_outputDirectory;
        IO::AssetID m_assetId = IO::AssetID::kNull;
        IO::ArtifactID* m_resultArtifactId = nullptr;
        festd::span<const std::byte> m_sourceData;

        //! Library whose modules material scripts require; materials only.
        const Graphics::MaterialLibraryAsset* m_library = nullptr;
    };


    //! @brief Read a material library from the Luau modules in a directory, as its build does.
    bool LoadMaterialLibrary(const IO::Path& directory, Graphics::MaterialLibraryAsset& result);

    //! @brief Check that a material script parses; running it needs the material library, see CompileMaterial.
    bool ValidateMaterialSource(const IO::Path& path, festd::span<const std::byte> sourceData);

    //! @brief Run a material script with the modules of a material library and read the material it returns.
    bool CompileMaterial(const IO::Path& path, festd::span<const std::byte> sourceData,
                         const Graphics::MaterialLibraryAsset& library, Graphics::MaterialAsset& result);

    bool ProcessMaterial(const MaterialProcessSettings& settings);
    bool ParseMaterialInstanceSource(const IO::Path& path, festd::span<const std::byte> sourceData,
                                     Graphics::MaterialInstanceAsset& result);
    bool ProcessMaterialInstance(const MaterialProcessSettings& settings);
} // namespace FE::AssetBuilder
