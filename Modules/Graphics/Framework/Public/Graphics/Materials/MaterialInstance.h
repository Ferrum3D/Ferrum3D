#pragma once
#include <Graphics/Assets/MaterialAssets.h>
#include <Graphics/Core/PipelineFactory.h>
#include <Graphics/Core/ShaderReflection.h>
#include <Graphics/Materials/ParameterAllocator.h>

namespace FE::Graphics
{
    struct MaterialInstanceRuntime final
    {
        //! A texture assigned to a parameter of the material instance.
        struct Texture final
        {
            Env::Name m_parameter;
            IO::Asset<TextureAsset> m_asset;
        };

        //! The material and the instance must outlive the runtime.
        MaterialInstanceRuntime(const MaterialAsset* material, const MaterialInstanceAsset* instance,
                                MaterialParameterAllocator* allocator, Core::PipelineFactory* pipelineFactory);

        //! The runtime owns the pin. Hot reload of the material also reloads the instance, but this runtime uses the replaced
        //! material until that is done.
        MaterialInstanceRuntime(IO::AssetPin<MaterialAsset> material, const MaterialInstanceAsset* instance,
                                MaterialParameterAllocator* allocator, Core::PipelineFactory* pipelineFactory);
        ~MaterialInstanceRuntime();

        MaterialInstanceRuntime(const MaterialInstanceRuntime&) = delete;
        MaterialInstanceRuntime& operator=(const MaterialInstanceRuntime&) = delete;

        [[nodiscard]] Core::GraphicsPipeline* GetPipeline(Env::Name role);
        [[nodiscard]] Core::ComputePipeline* GetComputePipeline(Env::Name role, uint32_t waveLaneCount = 32);
        [[nodiscard]] bool HasTechnique(Env::Name role) const;

        //! Whether the pixel shader of the technique reads the material parameters, e.g. to test an alpha mask.
        [[nodiscard]] bool ReadsMaterialInPixelShader(Env::Name role) const;
        [[nodiscard]] BufferPointer GetMaterialParameters() const;

        //! The textures of the material instance in the order of its parameters. They stay loaded with the runtime, and their
        //! pointers follow hot reload.
        [[nodiscard]] festd::span<const Texture> GetTextures() const
        {
            return m_textures;
        }

        //! The packed coordinate mapping of a texture parameter for its material texture row, see TextureMapping.h.
        //! Returns kTextureMappingUnsupported when the parameter is not a texture or feedback cannot reconstruct it.
        [[nodiscard]] uint32_t GetTextureMapping(Env::Name parameter) const;
        [[nodiscard]] uint32_t PackTextureMapping(const MaterialTextureMapping& mapping) const;

        [[nodiscard]] MaterialParameterAllocator::Allocation AllocateInstanceParameters();
        void FreeInstanceParameters(MaterialParameterAllocator::Allocation allocation);
        void RefreshDescriptors();

    private:
        struct PipelineEntry final
        {
            Env::Name m_role;
            Core::GraphicsPipeline* m_pipeline = nullptr;
            Core::ComputePipeline* m_computePipeline = nullptr;
            uint32_t m_waveLaneCount = 32;
        };

        [[nodiscard]] bool MergeTechniqueLayouts(Core::ShaderStructLayout& materialLayout,
                                                 Core::ShaderStructLayout& instanceLayout) const;
        [[nodiscard]] bool MergeShaderLayouts(Env::Name shader, Env::Name defines, Core::ShaderStructLayout& materialLayout,
                                              Core::ShaderStructLayout& instanceLayout) const;

        //! Re-merge parameter layouts after shader hot reload, keeping the current ones if the new ones cannot be applied.
        void RefreshLayouts();
        [[nodiscard]] bool HasAllParameters(const Core::ShaderStructLayout& layout, MaterialParameterScope scope) const;
        const MaterialTechniqueDesc* FindTechnique(Env::Name role) const;
        const MaterialParameterDesc* FindParameter(Env::Name name) const;
        const MaterialParameterValue* FindValue(Env::Name name) const;
        const TextureAsset* FindTexture(Env::Name parameter) const;
        festd::vector<std::byte> PackParameters(MaterialParameterScope scope) const;
        const Core::ShaderStructLayout& GetLayout(MaterialParameterScope scope) const;

        IO::AssetPin<MaterialAsset> m_materialPin;
        const MaterialAsset* m_material = nullptr;
        const MaterialInstanceAsset* m_instance = nullptr;
        MaterialParameterAllocator* m_allocator = nullptr;
        Core::PipelineFactory* m_pipelineFactory = nullptr;
        Core::ShaderStructLayout m_materialLayout;
        Core::ShaderStructLayout m_instanceLayout;
        uint32_t m_shaderReloadGeneration = 0;
        MaterialParameterAllocator::Allocation m_materialAllocation;
        festd::vector<MaterialParameterAllocator::Allocation> m_instanceAllocations;
        festd::vector<std::byte> m_materialBytes;
        festd::vector<std::byte> m_instanceBytes;
        festd::vector<PipelineEntry> m_pipelines;
        festd::vector<Texture> m_textures;
    };
} // namespace FE::Graphics
