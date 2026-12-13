#include <AssetBuilder/ArtifactWriter.h>
#include <AssetBuilder/AssetCompilers.h>

namespace FE::AssetBuilder::Internal
{
    namespace
    {
        template<class TSettings>
        [[nodiscard]] const TSettings* FindSettings(const AssetFileArtifact& artifact)
        {
            const auto* settings = artifact.m_buildSettings.TryGet<TSettings>();
            if (settings == nullptr)
            {
                Logger::LogError("Product '{}' has incompatible build settings; {} expected",
                                 artifact.m_name,
                                 Rtti::GetType<TSettings>().m_qualifiedName);
            }

            return settings;
        }


        template<class TCompiler>
        bool Build(const BuildRequest& request)
        {
            using Settings = typename TCompiler::SettingsType;
            if constexpr (std::is_void_v<Settings>)
            {
                return TCompiler::Build(request);
            }
            else
            {
                const Settings* settings = FindSettings<Settings>(request.m_artifact);
                return settings != nullptr && TCompiler::Build(request, *settings);
            }
        }


        //! Products with other settings fail to build, which reports them, so they have no inputs to collect.
        template<class TCompiler>
        void CollectInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, festd::vector<IO::Path>& files,
                           festd::vector<IO::Path>& directories)
        {
            const auto* settings = artifact.m_buildSettings.TryGet<typename TCompiler::SettingsType>();
            if (settings != nullptr)
                TCompiler::CollectInputs(artifact, *settings, sourceRoot, files, directories);
        }


        template<class TCompiler>
        bool ReadInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, BuildInputs& result)
        {
            const auto* settings = FindSettings<typename TCompiler::SettingsType>(artifact);
            return settings != nullptr && TCompiler::ReadInputs(artifact, *settings, sourceRoot, result);
        }


        struct CompilerEntry final
        {
            Rtti::TypeID m_assetTypeId;
            AssetCompiler m_compiler;
        };


        template<class TCompiler>
        CompilerEntry MakeCompiler()
        {
            using Asset = typename TCompiler::AssetType;

            CompilerEntry entry;
            entry.m_assetTypeId = Rtti::GetTypeID<Asset>();
            entry.m_compiler.m_build = &Build<TCompiler>;
            entry.m_compiler.m_version = TCompiler::kVersion;
            entry.m_compiler.m_serializationVersion = Serialization::GetVersion<Asset>();
            entry.m_compiler.m_schemaHash = Serialization::GetSchemaHash<Asset>();

            if constexpr (requires { &TCompiler::CollectInputs; })
                entry.m_compiler.m_collectInputs = &CollectInputs<TCompiler>;

            if constexpr (requires { &TCompiler::ReadInputs; })
                entry.m_compiler.m_readInputs = &ReadInputs<TCompiler>;

            return entry;
        }


        //! Compilers live in static libraries, whose object files the linker drops when nothing references them, so they are
        //! listed here instead of registering themselves.
        festd::span<const CompilerEntry> GetCompilers()
        {
            static const CompilerEntry compilers[] = {
                MakeCompiler<ModelCompiler>(),         MakeCompiler<MeshCompiler>(),
                MakeCompiler<TextureCompiler>(),       MakeCompiler<MaterialLibraryCompiler>(),
                MakeCompiler<MaterialCompiler>(),      MakeCompiler<MaterialInstanceCompiler>(),
                MakeCompiler<ShaderPackageCompiler>(), MakeCompiler<FontCompiler>(),
            };

            return compilers;
        }
    } // namespace


    bool WriteSerializedArtifact(const BuildRequest& request, const Rtti::Type& type, const void* object)
    {
        ArtifactWriter writer(request.m_outputDirectory, request.m_artifact.m_assetId, request.m_artifact.m_assetTypeId);
        for (const AssetFileDependency& dependency : request.m_artifact.m_dependencies)
            writer.AddDependency(dependency.m_assetId, dependency.m_expectedTypeId, dependency.m_kind);

        if (!writer.WriteHeader(type, object) || !writer.Finish())
            return false;

        *request.m_resultArtifactId = writer.GetArtifactID();
        return true;
    }


    bool SerializedCompiler::IsSerializedFromSettings(const AssetFileArtifact& artifact)
    {
        const Rtti::Type* type = artifact.m_buildSettings.GetType();
        return type != nullptr && type->m_id == artifact.m_assetTypeId;
    }


    bool SerializedCompiler::Build(const BuildRequest& request)
    {
        if (!IsSerializedFromSettings(request.m_artifact))
        {
            Logger::LogError("Product '{}' does not contain serialized build settings for type {}",
                             request.m_artifact.m_name,
                             request.m_artifact.m_assetTypeId);
            return false;
        }

        const Rtti::Type& type = *request.m_artifact.m_buildSettings.GetType();
        const void* value = request.m_artifact.m_buildSettings.GetValue();
        if (type.m_validate && !type.m_validate(value))
        {
            Logger::LogError("Asset {} product '{}' failed {} validation",
                             request.m_artifact.m_assetId,
                             request.m_artifact.m_name,
                             type.m_qualifiedName);
            return false;
        }

        return WriteSerializedArtifact(request, type, value);
    }


    AssetCompiler FindCompiler(const Rtti::TypeID typeId)
    {
        for (const CompilerEntry& entry : GetCompilers())
        {
            if (entry.m_assetTypeId == typeId)
                return entry.m_compiler;
        }

        const Rtti::Type* type = Rtti::TypeRegistry::FindType(typeId);
        if (type == nullptr || type->m_serialize == nullptr)
            return {};

        return { .m_build = &SerializedCompiler::Build,
                 .m_version = SerializedCompiler::kVersion,
                 .m_serializationVersion = type->m_serializationVersion,
                 .m_schemaHash = type->m_serializationSchemaHash };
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
