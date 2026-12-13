#pragma once
#include <AssetBuilder/AssetFile.h>
#include <Core/IO/Artifact.h>
#include <Core/IO/Path.h>
#include <Core/Threading/SpinLock.h>
#include <festd/span.h>
#include <festd/unordered_map.h>
#include <festd/vector.h>

namespace FE::AssetBuilder
{
    //! @brief Objects read from the artifacts of build dependencies, shared by the products of one build.
    //!
    //! Artifacts are immutable and named by their contents, so an object read once serves every product that depends on the same
    //! artifact, e.g. the material library of every material in a depot build.
    struct DependencyCache final
    {
        DependencyCache() = default;
        ~DependencyCache();

        DependencyCache(const DependencyCache&) = delete;
        DependencyCache& operator=(const DependencyCache&) = delete;

        //! @brief The primary object of a dependency artifact, read on first use; null with the error logged if it cannot be
        //! read.
        [[nodiscard]] const void* Read(const IO::ArtifactRecord& record, const Rtti::Type& type);

        template<class T>
        [[nodiscard]] const T* Read(const IO::ArtifactRecord& record)
        {
            return static_cast<const T*>(Read(record, Rtti::GetType<T>()));
        }

    private:
        struct Entry final
        {
            const Rtti::Type* m_type = nullptr;
            void* m_object = nullptr;
        };

        Threading::SpinLock m_lock;
        festd::unordered_dense_map<IO::ArtifactID, Entry> m_entries;
    };
} // namespace FE::AssetBuilder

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

        //! The artifacts of the product's hard dependencies, in the order of its dependency list; their IDs are in the build key.
        festd::span<const IO::ArtifactRecord> m_dependencies;

        //! Reads the objects of those artifacts.
        DependencyCache& m_dependencyCache;

        //! @brief The first hard dependency of a type, or null.
        [[nodiscard]] const IO::ArtifactRecord* FindDependency(const Rtti::TypeID typeId) const
        {
            for (const IO::ArtifactRecord& record : m_dependencies)
            {
                if (record.m_assetTypeId == typeId)
                    return &record;
            }

            return nullptr;
        }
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

    //! @brief The compiler of an asset type's products, see AssetCompilerBase.
    struct AssetCompiler final
    {
        BuildFunction m_build = nullptr;

        //! The compiler's own version, which it bumps when its output changes for other reasons than serialization.
        uint32_t m_version = 0;

        //! Serialization version and schema of the asset type; the build key hashes them with the compiler's version, so
        //! changing how the asset serializes rebuilds its products.
        uint32_t m_serializationVersion = 0;
        uint64_t m_schemaHash = 0;

        CollectInputsFunction m_collectInputs = nullptr;
        ReadInputsFunction m_readInputs = nullptr;
    };


    //! @brief The compiler of an asset type, or one without a build function if the type has none.
    [[nodiscard]] AssetCompiler FindCompiler(Rtti::TypeID typeId);

    bool PrepareBuildInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, const IO::Path& primarySourcePath,
                            festd::span<const std::byte> primarySourceData, festd::span<const std::byte> primaryLogicalInputData,
                            BuildInputs& result);
} // namespace FE::AssetBuilder::Internal
