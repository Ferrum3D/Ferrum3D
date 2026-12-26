#pragma once
#include <Core/IO/AssetManager.h>
#include <Graphics/Assets/ShaderAssets.h>

namespace FE::Graphics
{
    //! @brief Mounts published shader packages as shader source packages, replacing the previous version on reload.
    struct ShaderPackageStreamer final : public IO::Streamer
    {
        IO::AssetLoadStatus BeginLoad(const IO::ArtifactRecord& artifact, void* asset) override;
        bool Unload(const IO::ArtifactRecord& artifact, void* asset, IO::AssetUnloadMode mode) override;
    };


    //! @brief Makes the shaders of a published shader cache visible to shader compilers.
    struct ShaderCacheStreamer final : public IO::Streamer
    {
        IO::AssetLoadStatus BeginLoad(const IO::ArtifactRecord& artifact, void* asset) override;
        bool Unload(const IO::ArtifactRecord& artifact, void* asset, IO::AssetUnloadMode mode) override;
    };


    //! @brief Start loading the shader assets that pipelines compile from: the shader cache, if the catalog has one, and the
    //! packages registered with Core::AddShaderPackage when shader source directories are disabled, as in shipping builds.
    //!
    //! A ShaderPackageStreamer and a ShaderCacheStreamer must be registered. Applications wait for the appended assets as
    //! they choose, then compile pipelines. The caller keeps the assets loaded for as long as pipelines may compile.
    void LoadShaderAssets(festd::vector<IO::AnyAsset>& assets);

    //! @brief Log the shader assets that failed to load; true if none did.
    bool ReportShaderAssetFailures(festd::span<const IO::AnyAsset> assets);
} // namespace FE::Graphics
