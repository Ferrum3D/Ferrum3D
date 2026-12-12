#pragma once
#include <AssetBuilder/AssetFile.h>
#include <Core/IO/Path.h>
#include <festd/span.h>
#include <festd/vector.h>

namespace FE::Graphics
{
    struct MaterialLibraryAsset;
} // namespace FE::Graphics

namespace FE::AssetBuilder::Internal
{
    inline constexpr festd::string_view kSourceDepotRootMarker = ".ferrum-source-depot-root";

    bool ReadFile(const IO::Path& path, festd::vector<std::byte>& bytes);
    bool AppendLogicalInput(festd::vector<std::byte>& result, festd::span<const std::byte> bytes);

    //! Read the next length-prefixed block written by AppendLogicalInput.
    bool ReadLogicalInput(festd::span<const std::byte> data, uint32_t& offset, festd::string_view& result);

    //! Read the files under a directory with one of the extensions, or every file when there are none, as sorted
    //! (relative path, contents) pairs in the AppendLogicalInput format.
    bool ReadDirectoryInputs(const IO::Path& directory, festd::span<const festd::string> extensions,
                             festd::vector<std::byte>& result);
    bool PathsHaveEqualPrefix(festd::string_view lhs, festd::string_view rhs);
    bool MakeSourceReference(const IO::Path& sourceRoot, const IO::Path& sourcePath, IO::Path& result);
    bool FindSourceRoot(const IO::Path& sourcePath, IO::Path& result);
    bool ResolveSourceReference(const IO::Path& sourceRoot, const IO::Path& reference, IO::Path& result);
    IO::AssetID GenerateAssetId();
    bool InitializeArtifact(AssetFileArtifact& artifact, const AssetFile* previous, festd::string_view productKey,
                            festd::string_view name, Rtti::TypeID typeId);
    bool HasArtifact(const AssetFile& assetFile, festd::string_view productKey, Rtti::TypeID typeId);
    void AppendRemovedArtifacts(AssetFile& assetFile, const AssetFile* previous);
    void AddDependency(AssetFileArtifact& artifact, const AssetFileArtifact& dependency);
    bool LoadPreviousAssetFile(const IO::Path& path, AssetFile& previous, const AssetFile*& previousPtr);

    bool ImportTexture(const IO::Path& sourcePath, const IO::Path& sourceReference, const IO::Path& assetFilePath);
    bool ImportFont(const IO::Path& sourcePath, const IO::Path& sourceReference, const IO::Path& assetFilePath);
    bool ImportMaterial(const IO::Path& sourcePath, const IO::Path& sourceReference, const IO::Path& assetFilePath);
    bool ImportMaterialInstance(const IO::Path& sourcePath, const IO::Path& sourceReference, const IO::Path& assetFilePath);
    bool ImportModel(const IO::Path& sourcePath, const IO::Path& sourceReference, const IO::Path& sourceRoot,
                     const IO::Path& assetFilePath);
    bool ImportSerializedAsset(Rtti::TypeID assetTypeId, const IO::Path& assetFilePath);
    bool RefreshSerializedAssetDependencies(AssetFileArtifact& artifact);

    struct BuildRequest final
    {
        const AssetFileArtifact& m_artifact;
        IO::Path m_sourcePath;
        festd::span<const std::byte> m_sourceData;
        IO::Path m_outputDirectory;
        IO::ArtifactID* m_resultArtifactId;

        //! The catalog that the products of other assets, such as build dependencies, are read from.
        IO::Path m_catalogDirectory;
    };


    struct BuildInputs final
    {
        IO::Path m_sourcePath;
        festd::span<const std::byte> m_sourceData;
        festd::span<const std::byte> m_logicalInputData;
        festd::vector<std::byte> m_externalSourceData;
    };


    using BuildFunction = bool (*)(const BuildRequest& request);

    //! Adds the files and directories that a product reads besides its asset's source, so that depots rebuild it when they
    //! change.
    using CollectInputsFunction = void (*)(const AssetFileArtifact& artifact, const IO::Path& sourceRoot,
                                           festd::vector<IO::Path>& files, festd::vector<IO::Path>& directories);

    //! Reads those inputs as the source and logical input data of a build; the build key hashes the logical input.
    using ReadInputsFunction = bool (*)(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, BuildInputs& result);

    struct AssetCompiler final
    {
        BuildFunction m_build = nullptr;
        uint32_t m_version = 0;

        //! Serialization schema of the product, hashed into its build key so that schema changes rebuild it.
        uint64_t m_schemaHash = 0;

        CollectInputsFunction m_collectInputs = nullptr;
        ReadInputsFunction m_readInputs = nullptr;
    };


    AssetCompiler FindCompiler(Rtti::TypeID typeId);

    void CollectShaderPackageInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, festd::vector<IO::Path>& files,
                                    festd::vector<IO::Path>& directories);
    bool ReadShaderPackageInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, BuildInputs& result);
    bool BuildShaderPackageArtifact(const BuildRequest& request);

    //! Read the modules of a material library from the (path, contents) pairs of its directory.
    bool ParseMaterialLibraryInputs(festd::span<const std::byte> inputs, Graphics::MaterialLibraryAsset& result);
    bool BuildFontArtifact(const BuildRequest& request);

    bool PrepareBuildInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, const IO::Path& primarySourcePath,
                            festd::span<const std::byte> primarySourceData, festd::span<const std::byte> primaryLogicalInputData,
                            BuildInputs& result);
} // namespace FE::AssetBuilder::Internal
