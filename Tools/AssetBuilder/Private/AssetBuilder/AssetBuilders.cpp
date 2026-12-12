#include <AssetBuilder/ArtifactReader.h>
#include <AssetBuilder/ArtifactWriter.h>
#include <AssetBuilder/MaterialProcessor.h>
#include <AssetBuilder/ModelProcessor.h>
#include <AssetBuilder/PipelineInternal.h>
#include <AssetBuilder/ShaderProcessor.h>
#include <AssetBuilder/TextureProcessor.h>
#include <Framework/UI/FontAsset.h>
#include <Graphics/Assets/Assets.h>
#include <Graphics/Assets/MaterialAssets.h>

using namespace FE::Graphics;

namespace FE::AssetBuilder::Internal
{
    namespace
    {
        bool BuildModelArtifact(const BuildRequest& request)
        {
            if (request.m_artifact.m_buildSettings.TryGet<ModelBuildSettings>() == nullptr)
            {
                Logger::LogError("Model product '{}' has incompatible build settings", request.m_artifact.m_name);
                return false;
            }

            ModelProcessSettings settings;
            settings.m_outputDirectory = request.m_outputDirectory;
            settings.m_assetId = request.m_artifact.m_assetId;
            settings.m_resultArtifactId = request.m_resultArtifactId;
            settings.m_dependencies = request.m_artifact.m_dependencies;
            return ProcessModel(settings);
        }


        bool BuildMeshArtifact(const BuildRequest& request)
        {
            const auto* buildSettings = request.m_artifact.m_buildSettings.TryGet<MeshBuildSettings>();
            if (buildSettings == nullptr)
            {
                Logger::LogError("Mesh product '{}' has incompatible build settings", request.m_artifact.m_name);
                return false;
            }

            MeshProcessSettings settings;
            settings.m_inputFile = request.m_sourcePath;
            settings.m_outputDirectory = request.m_outputDirectory;
            settings.m_assetId = request.m_artifact.m_assetId;
            settings.m_resultArtifactId = request.m_resultArtifactId;
            settings.m_sourceObjectIndex = buildSettings->m_sourceObjectIndex;
            settings.m_generateLods = buildSettings->m_generateLods;
            settings.m_sourceData = request.m_sourceData;
            return ProcessMesh(settings);
        }


        bool BuildTextureArtifact(const BuildRequest& request)
        {
            if (request.m_artifact.m_buildSettings.TryGet<TextureBuildSettings>() == nullptr)
            {
                Logger::LogError("Texture product '{}' has incompatible build settings", request.m_artifact.m_name);
                return false;
            }

            TextureProcessSettings settings;
            settings.m_inputFile = request.m_sourcePath;
            settings.m_outputDirectory = request.m_outputDirectory;
            settings.m_assetId = request.m_artifact.m_assetId;
            settings.m_resultArtifactId = request.m_resultArtifactId;
            settings.m_sourceData = request.m_sourceData;
            return ProcessTexture(settings);
        }


        void CollectTextureInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, festd::vector<IO::Path>& files,
                                  festd::vector<IO::Path>&)
        {
            const auto* settings = artifact.m_buildSettings.TryGet<TextureBuildSettings>();
            if (settings == nullptr || settings->m_sourcePath.empty())
                return;

            if (sourceRoot.empty())
            {
                Logger::LogWarning("Texture product '{}' references source '{}' but its depot has no source root",
                                   artifact.m_name,
                                   settings->m_sourcePath);
                return;
            }

            IO::Path path;
            if (ResolveSourceReference(sourceRoot, settings->m_sourcePath, path))
                files.push_back(std::move(path));
        }


        bool ReadTextureInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, BuildInputs& result)
        {
            const auto* settings = artifact.m_buildSettings.TryGet<TextureBuildSettings>();
            if (settings == nullptr || settings->m_sourcePath.empty())
                return true;

            if (!ResolveSourceReference(sourceRoot, settings->m_sourcePath, result.m_sourcePath))
                return false;

            if (!ReadFile(result.m_sourcePath, result.m_externalSourceData))
            {
                Logger::LogError("Failed to read source '{}' for product '{}'", result.m_sourcePath, artifact.m_name);
                return false;
            }

            result.m_sourceData = result.m_externalSourceData;
            result.m_logicalInputData = result.m_externalSourceData;
            return true;
        }


        void CollectMaterialLibraryInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, festd::vector<IO::Path>&,
                                          festd::vector<IO::Path>& directories)
        {
            const auto* settings = artifact.m_buildSettings.TryGet<MaterialLibraryBuildSettings>();
            IO::Path root;
            if (settings != nullptr && !sourceRoot.empty() && ResolveSourceReference(sourceRoot, settings->m_rootDirectory, root))
                directories.push_back(std::move(root));
        }


        bool ReadMaterialLibraryInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, BuildInputs& result)
        {
            const auto* settings = artifact.m_buildSettings.TryGet<MaterialLibraryBuildSettings>();
            if (settings == nullptr || sourceRoot.empty())
            {
                Logger::LogError("Material library product '{}' requires a source depot root", artifact.m_name);
                return false;
            }

            IO::Path root;
            result.m_externalSourceData.clear();
            if (!ResolveSourceReference(sourceRoot, settings->m_rootDirectory, root)
                || !ReadDirectoryInputs(root, {}, result.m_externalSourceData))
            {
                return false;
            }

            result.m_sourceData = result.m_externalSourceData;
            result.m_logicalInputData = result.m_externalSourceData;
            return true;
        }


        bool BuildMaterialLibraryArtifact(const BuildRequest& request)
        {
            MaterialLibraryAsset library;
            if (!ParseMaterialLibraryInputs(request.m_sourceData, library))
            {
                Logger::LogError("Material library product '{}' has malformed inputs", request.m_artifact.m_name);
                return false;
            }

            ArtifactWriter writer(request.m_outputDirectory, request.m_artifact.m_assetId, request.m_artifact.m_assetTypeId);
            if (!writer.WriteHeader(library) || !writer.Finish())
                return false;

            *request.m_resultArtifactId = writer.GetArtifactID();
            return true;
        }


        //! Read the material library that a material depends on, built with it or already in the catalog.
        bool ReadMaterialLibrary(const BuildRequest& request, MaterialLibraryAsset& library)
        {
            for (const AssetFileDependency& dependency : request.m_artifact.m_dependencies)
            {
                if (dependency.m_expectedTypeId != Rtti::GetTypeID<MaterialLibraryAsset>())
                    continue;

                const bool isBuiltWithMaterial =
                    IO::File::Exists(ArtifactWriter::GetMetadataPath(request.m_outputDirectory, dependency.m_assetId));
                const IO::Path& directory = isBuiltWithMaterial ? request.m_outputDirectory : request.m_catalogDirectory;
                return ReadBuiltProduct(directory, dependency.m_assetId, library);
            }

            Logger::LogError("Material product '{}' depends on no material library; import its source again",
                             request.m_artifact.m_name);
            return false;
        }


        bool BuildMaterialArtifact(const BuildRequest& request)
        {
            if (request.m_artifact.m_buildSettings.TryGet<MaterialBuildSettings>() == nullptr)
                return false;

            MaterialLibraryAsset library;
            if (!ReadMaterialLibrary(request, library))
                return false;

            MaterialProcessSettings settings;
            settings.m_library = &library;
            settings.m_inputFile = request.m_sourcePath;
            settings.m_outputDirectory = request.m_outputDirectory;
            settings.m_assetId = request.m_artifact.m_assetId;
            settings.m_resultArtifactId = request.m_resultArtifactId;
            settings.m_sourceData = request.m_sourceData;
            return ProcessMaterial(settings);
        }


        bool BuildSerializedArtifact(const BuildRequest& request)
        {
            const Rtti::Type* type = request.m_artifact.m_buildSettings.GetType();
            if (type == nullptr || type->m_id != request.m_artifact.m_assetTypeId)
            {
                Logger::LogError("Product '{}' does not contain serialized build settings for type {}",
                                 request.m_artifact.m_name,
                                 request.m_artifact.m_assetTypeId);
                return false;
            }

            if (type->m_validate && !type->m_validate(request.m_artifact.m_buildSettings.GetValue()))
            {
                Logger::LogError("Asset {} product '{}' failed {} validation",
                                 request.m_artifact.m_assetId,
                                 request.m_artifact.m_name,
                                 type->m_qualifiedName);
                return false;
            }

            ArtifactWriter writer(request.m_outputDirectory, request.m_artifact.m_assetId, request.m_artifact.m_assetTypeId);
            for (const AssetFileDependency& dependency : request.m_artifact.m_dependencies)
                writer.AddDependency(dependency.m_assetId, dependency.m_expectedTypeId, dependency.m_kind);
            if (!writer.WriteHeader(*type, request.m_artifact.m_buildSettings.GetValue()) || !writer.Finish())
                return false;
            *request.m_resultArtifactId = writer.GetArtifactID();
            return true;
        }


        bool BuildMaterialInstanceArtifact(const BuildRequest& request)
        {
            if (request.m_artifact.m_buildSettings.GetType() != nullptr
                && request.m_artifact.m_buildSettings.GetType()->m_id == request.m_artifact.m_assetTypeId)
            {
                return BuildSerializedArtifact(request);
            }
            if (request.m_artifact.m_buildSettings.TryGet<MaterialInstanceBuildSettings>() == nullptr)
                return false;

            MaterialProcessSettings settings;
            settings.m_inputFile = request.m_sourcePath;
            settings.m_outputDirectory = request.m_outputDirectory;
            settings.m_assetId = request.m_artifact.m_assetId;
            settings.m_resultArtifactId = request.m_resultArtifactId;
            settings.m_sourceData = request.m_sourceData;
            return ProcessMaterialInstance(settings);
        }


        struct BuilderEntry final
        {
            Rtti::TypeID m_typeId;
            AssetCompiler m_compiler;
        };
    } // namespace


    AssetCompiler FindCompiler(const Rtti::TypeID typeId)
    {
        // Bump an asset type's compiler version when its generated data changes independently of its serialization schema.
        const BuilderEntry builders[] = {
            { Rtti::GetTypeID<ModelAsset>(), { .m_build = BuildModelArtifact, .m_version = 1 } },
            { Rtti::GetTypeID<MeshAsset>(),
              { .m_build = BuildMeshArtifact, .m_version = 1, .m_schemaHash = Serialization::GetSchemaHash<MeshAsset>() } },
            { Rtti::GetTypeID<TextureAsset>(),
              { .m_build = BuildTextureArtifact,
                .m_version = 1,
                .m_collectInputs = CollectTextureInputs,
                .m_readInputs = ReadTextureInputs } },
            { Rtti::GetTypeID<MaterialAsset>(),
              { .m_build = BuildMaterialArtifact,
                .m_version = 1,
                .m_schemaHash = Serialization::GetSchemaHash<MaterialAsset>() } },
            { Rtti::GetTypeID<MaterialInstanceAsset>(),
              { .m_build = BuildMaterialInstanceArtifact,
                .m_version = 1,
                .m_schemaHash = Serialization::GetSchemaHash<MaterialInstanceAsset>() } },
            { Rtti::GetTypeID<MaterialLibraryAsset>(),
              { .m_build = BuildMaterialLibraryArtifact,
                .m_version = 1,
                .m_schemaHash = Serialization::GetSchemaHash<MaterialLibraryAsset>(),
                .m_collectInputs = CollectMaterialLibraryInputs,
                .m_readInputs = ReadMaterialLibraryInputs } },
            { Rtti::GetTypeID<ShaderPackageAsset>(),
              { .m_build = BuildShaderPackageArtifact,
                .m_version = 2,
                .m_schemaHash = Serialization::GetSchemaHash<ShaderPackageAsset>(),
                .m_collectInputs = CollectShaderPackageInputs,
                .m_readInputs = ReadShaderPackageInputs } },
            { Rtti::GetTypeID<UI::FontAsset>(),
              { .m_build = BuildFontArtifact, .m_version = 1, .m_schemaHash = Serialization::GetSchemaHash<UI::FontAsset>() } },
        };
        for (const BuilderEntry& builder : builders)
        {
            if (builder.m_typeId == typeId)
                return builder.m_compiler;
        }
        const Rtti::Type* type = Rtti::TypeRegistry::FindType(typeId);
        if (type != nullptr && type->m_serialize != nullptr)
            return { .m_build = BuildSerializedArtifact, .m_version = 1 };
        return {};
    }


    bool PrepareBuildInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, const IO::Path& primarySourcePath,
                            const festd::span<const std::byte> primarySourceData,
                            const festd::span<const std::byte> primaryLogicalInputData, BuildInputs& result)
    {
        result.m_sourcePath = primarySourcePath;
        result.m_sourceData = primarySourceData;
        result.m_logicalInputData = primaryLogicalInputData;

        const AssetCompiler compiler = FindCompiler(artifact.m_assetTypeId);
        return compiler.m_readInputs == nullptr || compiler.m_readInputs(artifact, sourceRoot, result);
    }
} // namespace FE::AssetBuilder::Internal
