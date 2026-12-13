#pragma once
#include <AssetBuilder/MaterialProcessor.h>
#include <AssetBuilder/ModelProcessor.h>
#include <AssetBuilder/PipelineInternal.h>
#include <AssetBuilder/ShaderProcessor.h>
#include <AssetBuilder/TextureProcessor.h>
#include <Framework/UI/FontAsset.h>
#include <Graphics/Assets/Assets.h>
#include <Graphics/Assets/MaterialAssets.h>
#include <Graphics/Assets/ShaderAssets.h>

namespace FE::AssetBuilder::Internal
{
    //! @brief Publish an artifact whose only payload is the serialized object, with the dependencies of its product.
    bool WriteSerializedArtifact(const BuildRequest& request, const Rtti::Type& type, const void* object);


    //! @brief Base of the compiler of one asset type's products, which FindCompiler registers.
    //!
    //! TSettings is the type of the products' build settings, or void if the compiler accepts any. A compiler declares:
    //! - `static constexpr uint32_t kVersion`, bumped when the compiler's output changes while the serialization of
    //!   AssetType does not, e.g. with a new mesh simplifier or a payload that serialization does not describe. The build key
    //!   already holds AssetType's serialization version and schema, so changing those rebuilds products without a bump.
    //! - `static bool Build(const BuildRequest&, const TSettings&)`, or `Build(const BuildRequest&)` without settings.
    //!
    //! A compiler that reads inputs besides its asset's source file also declares:
    //! - `static void CollectInputs(const AssetFileArtifact&, const TSettings&, const IO::Path& sourceRoot,
    //!   festd::vector<IO::Path>& files, festd::vector<IO::Path>& directories)`, which names them so that depots rebuild the
    //!   product when they change;
    //! - `static bool ReadInputs(const AssetFileArtifact&, const TSettings&, const IO::Path& sourceRoot, BuildInputs&)`.
    template<class TAsset, class TSettings = void>
    struct AssetCompilerBase
    {
        using AssetType = TAsset;
        using SettingsType = TSettings;

    protected:
        static bool WriteArtifact(const BuildRequest& request, const TAsset& asset)
        {
            return WriteSerializedArtifact(request, Rtti::GetType<TAsset>(), &asset);
        }
    };


    struct ModelCompiler final : public AssetCompilerBase<Graphics::ModelAsset, ModelBuildSettings>
    {
        static constexpr uint32_t kVersion = 1;

        static bool Build(const BuildRequest& request, const ModelBuildSettings& settings);
    };


    struct MeshCompiler final : public AssetCompilerBase<Graphics::MeshAsset, MeshBuildSettings>
    {
        static constexpr uint32_t kVersion = 1;

        static bool Build(const BuildRequest& request, const MeshBuildSettings& settings);
    };


    struct TextureCompiler final : public AssetCompilerBase<Graphics::TextureAsset, TextureBuildSettings>
    {
        static constexpr uint32_t kVersion = 1;

        static bool Build(const BuildRequest& request, const TextureBuildSettings& settings);

        static void CollectInputs(const AssetFileArtifact& artifact, const TextureBuildSettings& settings,
                                  const IO::Path& sourceRoot, festd::vector<IO::Path>& files,
                                  festd::vector<IO::Path>& directories);

        static bool ReadInputs(const AssetFileArtifact& artifact, const TextureBuildSettings& settings,
                               const IO::Path& sourceRoot, BuildInputs& result);
    };


    struct MaterialLibraryCompiler final : public AssetCompilerBase<Graphics::MaterialLibraryAsset, MaterialLibraryBuildSettings>
    {
        static constexpr uint32_t kVersion = 1;

        static bool Build(const BuildRequest& request, const MaterialLibraryBuildSettings& settings);

        static void CollectInputs(const AssetFileArtifact& artifact, const MaterialLibraryBuildSettings& settings,
                                  const IO::Path& sourceRoot, festd::vector<IO::Path>& files,
                                  festd::vector<IO::Path>& directories);

        static bool ReadInputs(const AssetFileArtifact& artifact, const MaterialLibraryBuildSettings& settings,
                               const IO::Path& sourceRoot, BuildInputs& result);
    };


    struct MaterialCompiler final : public AssetCompilerBase<Graphics::MaterialAsset, MaterialBuildSettings>
    {
        static constexpr uint32_t kVersion = 1;

        static bool Build(const BuildRequest& request, const MaterialBuildSettings& settings);
    };


    //! Material instances are compiled from a source file or serialized from instance values authored in the asset file.
    struct MaterialInstanceCompiler final : public AssetCompilerBase<Graphics::MaterialInstanceAsset>
    {
        static constexpr uint32_t kVersion = 1;

        static bool Build(const BuildRequest& request);
    };


    struct ShaderPackageCompiler final : public AssetCompilerBase<Graphics::ShaderPackageAsset, ShaderPackageBuildSettings>
    {
        static constexpr uint32_t kVersion = 2;

        static bool Build(const BuildRequest& request, const ShaderPackageBuildSettings& settings);

        static void CollectInputs(const AssetFileArtifact& artifact, const ShaderPackageBuildSettings& settings,
                                  const IO::Path& sourceRoot, festd::vector<IO::Path>& files,
                                  festd::vector<IO::Path>& directories);

        static bool ReadInputs(const AssetFileArtifact& artifact, const ShaderPackageBuildSettings& settings,
                               const IO::Path& sourceRoot, BuildInputs& result);
    };


    struct FontCompiler final : public AssetCompilerBase<UI::FontAsset>
    {
        static constexpr uint32_t kVersion = 1;

        static bool Build(const BuildRequest& request);
    };


    //! @brief Publishes the build settings of a product as its asset, for every serializable type without its own compiler.
    //!
    //! The asset type is only known at runtime, so FindCompiler takes its serialization version and schema from the
    //! reflected type.
    struct SerializedCompiler final
    {
        static constexpr uint32_t kVersion = 1;

        static bool Build(const BuildRequest& request);

        //! @brief Whether a product's build settings are the serialized asset itself.
        [[nodiscard]] static bool IsSerializedFromSettings(const AssetFileArtifact& artifact);
    };
} // namespace FE::AssetBuilder::Internal
