#include <AssetBuilder/ArtifactWriter.h>
#include <AssetBuilder/AssetDepot.h>
#include <AssetBuilder/BuildState.h>
#include <AssetBuilder/PipelineInternal.h>
#include <AssetBuilder/ShaderProcessor.h>
#include <Core/Jobs/Jobs.h>
#include <Core/Math/Uuid.h>
#include <Graphics/Core/ShaderSourceDirectory.h>

namespace FE::AssetBuilder
{
    using namespace Internal;

    namespace
    {
        bool PublishShaderCache(const IO::Path& outputDirectory, Graphics::ShaderCacheAsset& asset)
        {
            // The artifact is staged like any build, then published with the data first and an atomic metadata replace.
            const IO::Path stagingDirectory = GetBuildDirectory(outputDirectory) / Fmt::FixedFormat("{}", Uuid::Random());
            const auto removeStaging = festd::defer([&stagingDirectory] {
                RemoveDirectoryTree(stagingDirectory);
            });

            ArtifactWriter writer{ stagingDirectory,
                                   Graphics::kShaderCacheAssetId,
                                   Rtti::GetTypeID<Graphics::ShaderCacheAsset>() };
            if (!writer.WriteHeader(asset) || !writer.Finish())
                return false;

            const IO::ArtifactID artifactId = writer.GetArtifactID();
            const IO::Path stagedData = ArtifactWriter::GetDataPath(stagingDirectory, artifactId);
            const IO::Path stagedMetadata = ArtifactWriter::GetMetadataPath(stagingDirectory, Graphics::kShaderCacheAssetId);
            const IO::Path finalData = ArtifactWriter::GetDataPath(outputDirectory, artifactId);
            const IO::Path finalMetadata = ArtifactWriter::GetMetadataPath(outputDirectory, Graphics::kShaderCacheAssetId);

            bool isPublished = IO::Directory::Create(IO::PathView{ finalData }.parent_directory()) == IO::ResultCode::kSuccess
                && IO::Directory::Create(IO::PathView{ finalMetadata }.parent_directory()) == IO::ResultCode::kSuccess;

            if (isPublished && !IO::File::Exists(finalData))
                isPublished = IO::File::Move(stagedData, finalData) == IO::ResultCode::kSuccess;

            if (isPublished)
                isPublished = IO::File::Replace(stagedMetadata, finalMetadata) == IO::ResultCode::kSuccess;

            IO::File::Delete(stagedData);
            IO::File::Delete(stagedMetadata);
            return isPublished;
        }
    } // namespace


    namespace Internal
    {
        void CollectShaderPackageInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, festd::vector<IO::Path>&,
                                        festd::vector<IO::Path>& directories)
        {
            const auto* settings = artifact.m_buildSettings.TryGet<ShaderPackageBuildSettings>();
            IO::Path root;
            if (settings != nullptr && !sourceRoot.empty() && ResolveSourceReference(sourceRoot, settings->m_rootDirectory, root))
                directories.push_back(std::move(root));
        }


        bool ReadShaderPackageInputs(const AssetFileArtifact& artifact, const IO::Path& sourceRoot, BuildInputs& result)
        {
            const auto* settings = artifact.m_buildSettings.TryGet<ShaderPackageBuildSettings>();
            if (settings == nullptr || sourceRoot.empty())
            {
                Logger::LogError("Shader package product '{}' requires a source depot root", artifact.m_name);
                return false;
            }

            IO::Path root;
            result.m_externalSourceData.clear();
            if (!ResolveSourceReference(sourceRoot, settings->m_rootDirectory, root)
                || !ReadDirectoryInputs(root,
                                        festd::span{ settings->m_extensions.data(), settings->m_extensions.size() },
                                        result.m_externalSourceData))
            {
                return false;
            }

            result.m_sourceData = result.m_externalSourceData;
            result.m_logicalInputData = result.m_externalSourceData;
            return true;
        }


        bool BuildShaderPackageArtifact(const BuildRequest& request)
        {
            const auto* settings = request.m_artifact.m_buildSettings.TryGet<ShaderPackageBuildSettings>();
            if (settings == nullptr)
            {
                Logger::LogError("Shader package product '{}' has incompatible build settings", request.m_artifact.m_name);
                return false;
            }

            Graphics::ShaderPackageAsset asset;
            asset.m_mounts.assign(settings->m_mounts.begin(), settings->m_mounts.end());

            // The source data holds the (path, contents) pairs read by ReadShaderPackageInputs.
            uint32_t offset = 0;
            while (offset < request.m_sourceData.size())
            {
                festd::string_view path;
                festd::string_view contents;
                if (!ReadLogicalInput(request.m_sourceData, offset, path)
                    || !ReadLogicalInput(request.m_sourceData, offset, contents))
                {
                    Logger::LogError("Shader package product '{}' has malformed inputs", request.m_artifact.m_name);
                    return false;
                }

                Graphics::ShaderPackageFile& file = asset.m_files.emplace_back();
                file.m_path = path;
                file.m_contents = contents;
            }

            ArtifactWriter writer(request.m_outputDirectory, request.m_artifact.m_assetId, request.m_artifact.m_assetTypeId);
            if (!writer.WriteHeader(asset) || !writer.Finish())
                return false;

            *request.m_resultArtifactId = writer.GetArtifactID();
            return true;
        }
    } // namespace Internal


    void AddDepotShaderSourceDirectories(const AssetDepot& depot)
    {
        for (const DepotAsset& asset : depot.GetAssets())
        {
            for (const AssetFileArtifact& artifact : asset.m_definition.m_artifacts)
            {
                const auto* settings = artifact.m_buildSettings.TryGet<ShaderPackageBuildSettings>();
                if (artifact.m_isRemoved || settings == nullptr || asset.m_sourceRoot.empty())
                    continue;

                IO::Path root;
                if (!ResolveSourceReference(asset.m_sourceRoot, settings->m_rootDirectory, root))
                    continue;

                for (const Graphics::ShaderPackageMount& mount : settings->m_mounts)
                {
                    const IO::Path directory = IO::NormalizePath(root / festd::string_view{ mount.m_directory });
                    Graphics::Core::AddShaderSourceDirectory(directory, festd::string_view{ mount.m_virtualPrefix });
                }
            }
        }
    }


    bool CompileShaderPermutations(const AssetDepot& depot,
                                   const festd::span<const Graphics::Core::ShaderPermutation> permutations,
                                   const Graphics::Core::ShaderCompilerConfig config,
                                   festd::vector<Graphics::Core::PrecompiledShader>* results)
    {
        FE_PROFILER_ZONE();

        AddDepotShaderSourceDirectories(depot);

        // A new compiler reads every source again, so edits made since an earlier compilation are seen.
        const Rc compiler = Graphics::Core::CreateShaderCompiler();

        festd::vector<Graphics::Core::PrecompiledShader> compiled;
        compiled.resize(permutations.size());
        festd::vector<uint8_t> succeeded;
        succeeded.resize(permutations.size(), 0);

        festd::vector<Rc<WaitGroup>> completions;
        for (uint32_t index = 0; index < permutations.size(); ++index)
        {
            completions.push_back(WaitGroup::Create());
            Jobs::DispatchForeground(
                [&permutations, &compiled, &succeeded, &compiler, config, index] {
                    festd::inline_vector<Graphics::Core::ShaderDefine, 4> defines;
                    Graphics::Core::ShaderCompilerArgs args;
                    permutations[index].GetCompilerArgs(args, defines);
                    args.m_config = config;

                    const Graphics::Core::ShaderCompilerResult result = compiler->CompileShader(args);
                    if (!result.m_codeValid)
                        return;

                    Graphics::Core::PrecompiledShader& shader = compiled[index];
                    shader.m_requestKey = Graphics::Core::ComputeShaderRequestKey(args);
                    shader.m_byteCodeSize = result.m_byteCodeSize;

                    const uint32_t wordCount = AlignUp<sizeof(uint32_t)>(result.m_byteCodeSize) / sizeof(uint32_t);
                    shader.m_byteCode.resize(wordCount);
                    memcpy(shader.m_byteCode.data(), result.m_byteCode.data(), wordCount * sizeof(uint32_t));

                    for (uint32_t dependency = 0; dependency < result.m_dependencies.size(); ++dependency)
                    {
                        Graphics::Core::PrecompiledShaderDependency& record = shader.m_dependencies.emplace_back();
                        record.m_path = result.m_dependencies[dependency];
                        record.m_contentHash = result.m_dependencyHashes[dependency];
                    }

                    succeeded[index] = 1;
                },
                completions.back().Get());
        }

        WaitGroup::WaitAll(festd::span<const Rc<WaitGroup>>{ completions.data(), completions.size() });

        uint32_t failedCount = 0;
        for (uint32_t index = 0; index < permutations.size(); ++index)
        {
            if (succeeded[index] == 0)
            {
                ++failedCount;
                continue;
            }

            if (results != nullptr)
                results->push_back(std::move(compiled[index]));
        }

        Logger::LogInfo("Compiled {} shader permutations, {} failed", permutations.size() - failedCount, failedCount);
        return failedCount == 0;
    }


    bool BuildShaderCache(const AssetDepot& depot, const Graphics::Core::ShaderCompilerConfig config)
    {
        FE_PROFILER_ZONE();

        const IO::Path& outputDirectory = depot.GetSettings().m_outputDirectory;
        const IO::Path manifestPath = Graphics::Core::GetShaderPermutationManifestPath(outputDirectory);

        festd::vector<Graphics::Core::ShaderPermutation> permutations;
        if (!Graphics::Core::LoadShaderPermutationManifest(manifestPath, permutations))
        {
            Logger::LogError("No shader permutation manifest at '{}'; run the executables that use the catalog first",
                             manifestPath);
            return false;
        }

        Graphics::ShaderCacheAsset asset;
        const bool isComplete =
            CompileShaderPermutations(depot, festd::span{ permutations.data(), permutations.size() }, config, &asset.m_shaders);

        // Order by request key, so that the same shaders always produce the same artifact.
        eastl::sort(asset.m_shaders.begin(),
                    asset.m_shaders.end(),
                    [](const Graphics::Core::PrecompiledShader& lhs, const Graphics::Core::PrecompiledShader& rhs) {
                        return lhs.m_requestKey < rhs.m_requestKey;
                    });

        if (!PublishShaderCache(outputDirectory, asset))
        {
            Logger::LogError("Failed to publish the shader cache to '{}'", outputDirectory);
            return false;
        }

        Logger::LogInfo("Published {} precompiled shaders as asset {}", asset.m_shaders.size(), Graphics::kShaderCacheAssetId);
        return isComplete;
    }
} // namespace FE::AssetBuilder
