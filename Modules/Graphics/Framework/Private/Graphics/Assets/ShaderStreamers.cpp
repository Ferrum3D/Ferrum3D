#include <Graphics/Assets/ShaderStreamers.h>

#include <Core/IO/Artifact.h>
#include <Core/Logging/Logger.h>
#include <festd/unordered_map.h>

namespace FE::Graphics
{
    namespace
    {
        //! Serves the files of a loaded package. The asset owns the files and outlives the mount, see the Unload function.
        struct PackageSources final : public Core::ShaderSourcePackage
        {
            explicit PackageSources(const ShaderPackageAsset& asset)
                : m_asset(asset)
            {
                for (uint32_t index = 0; index < asset.m_files.size(); ++index)
                    m_fileIndices.insert({ DefaultHash(festd::string_view{ asset.m_files[index].m_path }), index });
            }

            bool ReadFile(const festd::string_view virtualPath, festd::pmr::vector<std::byte>& contents) const override
            {
                for (const ShaderPackageMount& mount : m_asset.m_mounts)
                {
                    const festd::string_view prefix{ mount.m_virtualPrefix };
                    if (!virtualPath.starts_with(prefix))
                        continue;

                    const festd::string packagePath =
                        Fmt::Format("{}{}", mount.m_directory, virtualPath.substr_ascii(prefix.size()));
                    const ShaderPackageFile* file = FindFile(festd::string_view{ packagePath });
                    if (file == nullptr)
                        continue;

                    const auto* bytes = reinterpret_cast<const std::byte*>(file->m_contents.data());
                    contents.assign(bytes, bytes + file->m_contents.size());
                    return true;
                }

                return false;
            }

        private:
            [[nodiscard]] const ShaderPackageFile* FindFile(const festd::string_view path) const
            {
                const auto iter = m_fileIndices.find(DefaultHash(path));
                if (iter == m_fileIndices.end())
                    return nullptr;

                const ShaderPackageFile& file = m_asset.m_files[iter->second];
                return festd::string_view{ file.m_path } == path ? &file : nullptr;
            }

            void DoRelease() override
            {
                Memory::DefaultDelete(this);
            }

            const ShaderPackageAsset& m_asset;
            festd::unordered_dense_map<uint64_t, uint32_t> m_fileIndices;
        };
    } // namespace


    IO::AssetLoadStatus ShaderPackageStreamer::BeginLoad(const IO::ArtifactRecord& artifact, void* asset)
    {
        auto* package = static_cast<ShaderPackageAsset*>(asset);
        package->m_runtime = Memory::DefaultNew<PackageSources>(*package);

        // A reload replaces the mount of the previous version, which reports every cached source as possibly changed.
        Core::MountShaderSourcePackage(artifact.m_assetId, package->m_runtime.Get());
        return IO::AssetLoadStatus::kSucceeded;
    }


    bool ShaderPackageStreamer::Unload(const IO::ArtifactRecord& artifact, void* asset, IO::AssetUnloadMode)
    {
        // Unmounting waits for reads in progress, so the files can be destroyed with the asset afterwards.
        auto* package = static_cast<ShaderPackageAsset*>(asset);
        Core::UnmountShaderSourcePackage(artifact.m_assetId, package->m_runtime.Get());
        package->m_runtime.Reset();
        return true;
    }


    IO::AssetLoadStatus ShaderCacheStreamer::BeginLoad(const IO::ArtifactRecord&, void* asset)
    {
        auto* shaderCache = static_cast<ShaderCacheAsset*>(asset);
        shaderCache->m_runtime = Memory::DefaultNew<Core::PrecompiledShaderSet>(std::move(shaderCache->m_shaders));
        shaderCache->m_shaders.clear();

        Core::SetPrecompiledShaders(shaderCache->m_runtime.Get());
        Logger::LogInfo("Loaded {} precompiled shaders", shaderCache->m_runtime->GetShaderCount());
        return IO::AssetLoadStatus::kSucceeded;
    }


    bool ShaderCacheStreamer::Unload(const IO::ArtifactRecord&, void* asset, IO::AssetUnloadMode)
    {
        auto* shaderCache = static_cast<ShaderCacheAsset*>(asset);
        if (Core::GetPrecompiledShaders() == shaderCache->m_runtime)
            Core::SetPrecompiledShaders(nullptr);

        shaderCache->m_runtime.Reset();
        return true;
    }


    void LoadShaderAssets(festd::vector<IO::AnyAsset>& assets)
    {
        FE_PROFILER_ZONE();

        // Catalogs without a shader cache are valid; their shaders compile at runtime.
        if (IO::ArtifactStore::IsCataloged(kShaderCacheAssetId))
            assets.push_back(IO::AssetManager::Load<ShaderCacheAsset>(kShaderCacheAssetId));

        if (Core::AreShaderSourceDirectoriesEnabled())
            return;

        festd::vector<IO::AssetID> packageIds;
        Core::GetShaderPackages(packageIds);
        for (const IO::AssetID packageId : packageIds)
        {
            if (IO::ArtifactStore::IsCataloged(packageId))
                assets.push_back(IO::AssetManager::Load<ShaderPackageAsset>(packageId));
            else
                Logger::LogError("Shader package {} is not in the catalog; its shaders cannot compile", packageId);
        }
    }


    bool ReportShaderAssetFailures(const festd::span<const IO::AnyAsset> assets)
    {
        bool isSuccessful = true;
        for (const IO::AnyAsset& asset : assets)
        {
            if (asset.GetState() == IO::AssetState::kReady)
                continue;

            Logger::LogError("Failed to load shader asset: {}", asset.GetError());
            isSuccessful = false;
        }

        return isSuccessful;
    }
} // namespace FE::Graphics
