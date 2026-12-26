#include <Graphics/Core/PipelineFactory.h>
#include <Graphics/Core/ShaderReflection.h>
#include <Graphics/Materials/MaterialInstance.h>
#include <Shaders/Materials/TextureMapping.h>

namespace FE::Graphics
{
    namespace
    {
        bool LayoutsMatch(const Core::ShaderStructLayout& lhs, const Core::ShaderStructLayout& rhs)
        {
            if (lhs.m_byteSize != rhs.m_byteSize || lhs.m_members.size() != rhs.m_members.size())
                return false;

            for (uint32_t index = 0; index < lhs.m_members.size(); ++index)
            {
                const Core::ShaderStructMember& a = lhs.m_members[index];
                const Core::ShaderStructMember& b = rhs.m_members[index];
                if (a != b)
                    return false;
            }

            return true;
        }


        const Core::ShaderStructMember* FindMember(const Core::ShaderStructLayout& layout, const Env::Name name)
        {
            for (const Core::ShaderStructMember& member : layout.m_members)
            {
                if (member.m_name == name)
                    return &member;
            }

            return nullptr;
        }
    } // namespace


    MaterialInstanceRuntime::MaterialInstanceRuntime(IO::AssetPin<MaterialAsset> material, const MaterialInstanceAsset* instance,
                                                     MaterialParameterAllocator* allocator,
                                                     Core::PipelineFactory* pipelineFactory)
        : MaterialInstanceRuntime(material.Get(), instance, allocator, pipelineFactory)
    {
        m_materialPin = std::move(material);
    }


    MaterialInstanceRuntime::MaterialInstanceRuntime(const MaterialAsset* material, const MaterialInstanceAsset* instance,
                                                     MaterialParameterAllocator* allocator,
                                                     Core::PipelineFactory* pipelineFactory)
        : m_material(material)
        , m_instance(instance)
        , m_allocator(allocator)
        , m_pipelineFactory(pipelineFactory)
    {
        FE_Assert(material && instance && allocator && pipelineFactory);

        // Read the generation first, so that a reload finishing meanwhile is applied on the next refresh.
        m_shaderReloadGeneration = m_pipelineFactory->GetShaderReloadGeneration();
        FE_Verify(MergeTechniqueLayouts(m_materialLayout, m_instanceLayout), "Failed to build material parameter layouts");

        for (const MaterialParameterValue& parameter : m_instance->m_parameters)
        {
            if (parameter.m_texture.GetAssetID().IsValid())
                m_textures.push_back({ parameter.m_name, IO::AssetManager::Find(parameter.m_texture) });
        }

        m_materialBytes = PackParameters(MaterialParameterScope::kMaterial);
        m_instanceBytes = PackParameters(MaterialParameterScope::kInstance);
        m_materialAllocation = m_allocator->Allocate(m_materialBytes.size());
        m_allocator->Write(m_materialAllocation, m_materialBytes.data(), m_materialBytes.size());
        m_allocator->Register(this);
    }


    bool MaterialInstanceRuntime::MergeTechniqueLayouts(Core::ShaderStructLayout& materialLayout,
                                                        Core::ShaderStructLayout& instanceLayout) const
    {
        for (const MaterialTechniqueDesc& technique : m_material->m_techniques)
        {
            if (technique.m_permutationKey != m_instance->m_permutationKey)
                continue;

            const Env::Name defines =
                technique.m_shaderDefines.empty() ? Env::Name::kEmpty : Env::Name(technique.m_shaderDefines);
            const Env::Name shaders[] = { technique.m_vertexShader,
                                          technique.m_amplificationShader,
                                          technique.m_meshShader,
                                          technique.m_pixelShader,
                                          technique.m_computeShader };
            for (const Env::Name shader : shaders)
            {
                if (shader.IsValid() && !MergeShaderLayouts(shader, defines, materialLayout, instanceLayout))
                    return false;
            }
        }

        return true;
    }


    bool MaterialInstanceRuntime::MergeShaderLayouts(const Env::Name shader, const Env::Name defines,
                                                     Core::ShaderStructLayout& materialLayout,
                                                     Core::ShaderStructLayout& instanceLayout) const
    {
        const Rc reflection = m_pipelineFactory->GetShaderLibrary()->GetCompiledReflection(shader, defines);
        if (!reflection)
        {
            Logger::LogError("Material '{}': shader '{}' failed to compile", m_material->m_name, shader);
            return false;
        }

        const Env::Name materialParameters("MaterialParameters");
        const Env::Name instanceParameters("InstanceParameters");
        for (const Core::ShaderStructLayout& layout : reflection->GetStructLayouts())
        {
            Core::ShaderStructLayout* mergedLayout = nullptr;
            if (layout.m_name == materialParameters)
                mergedLayout = &materialLayout;
            else if (layout.m_name == instanceParameters)
                mergedLayout = &instanceLayout;
            else
                continue;

            if (mergedLayout->m_byteSize != 0 && !LayoutsMatch(*mergedLayout, layout))
            {
                Logger::LogError("Material '{}': layout '{}' differs between techniques", m_material->m_name, layout.m_name);
                return false;
            }

            *mergedLayout = layout;
        }

        return true;
    }


    void MaterialInstanceRuntime::RefreshLayouts()
    {
        const uint32_t generation = m_pipelineFactory->GetShaderReloadGeneration();
        if (generation == m_shaderReloadGeneration)
            return;

        m_shaderReloadGeneration = generation;

        Core::ShaderStructLayout materialLayout;
        Core::ShaderStructLayout instanceLayout;
        if (!MergeTechniqueLayouts(materialLayout, instanceLayout))
            return;

        if (!HasAllParameters(materialLayout, MaterialParameterScope::kMaterial))
            return;

        if (!HasAllParameters(instanceLayout, MaterialParameterScope::kInstance))
            return;

        // Instances reference their parameter blocks, so the blocks cannot be reallocated here.
        if (materialLayout.m_byteSize > m_materialBytes.size() || instanceLayout.m_byteSize > m_instanceBytes.size())
        {
            Logger::LogError("Material '{}': reloaded shaders need larger parameter blocks; reload the material to apply them",
                             m_material->m_name);
            return;
        }

        m_materialLayout = materialLayout;
        m_instanceLayout = instanceLayout;
    }


    bool MaterialInstanceRuntime::HasAllParameters(const Core::ShaderStructLayout& layout,
                                                   const MaterialParameterScope scope) const
    {
        for (const MaterialParameterDesc& parameter : m_material->m_parameters)
        {
            if (parameter.m_scope != scope)
                continue;

            if (FindMember(layout, parameter.m_name) == nullptr)
            {
                Logger::LogError("Material '{}': reloaded shaders lack parameter '{}'", m_material->m_name, parameter.m_name);
                return false;
            }
        }

        return true;
    }


    MaterialInstanceRuntime::~MaterialInstanceRuntime()
    {
        m_allocator->Unregister(this);
        for (const MaterialParameterAllocator::Allocation allocation : m_instanceAllocations)
            m_allocator->Free(allocation);
        if (m_materialAllocation.IsValid())
            m_allocator->Free(m_materialAllocation);
    }


    const MaterialParameterDesc* MaterialInstanceRuntime::FindParameter(const Env::Name name) const
    {
        for (const MaterialParameterDesc& parameter : m_material->m_parameters)
        {
            if (parameter.m_name == name)
                return &parameter;
        }

        return nullptr;
    }


    const MaterialParameterValue* MaterialInstanceRuntime::FindValue(const Env::Name name) const
    {
        for (const MaterialParameterValue& value : m_instance->m_parameters)
        {
            if (value.m_name == name)
                return &value;
        }
        return nullptr;
    }


    const TextureAsset* MaterialInstanceRuntime::FindTexture(const Env::Name parameter) const
    {
        for (const Texture& texture : m_textures)
        {
            if (texture.m_parameter == parameter)
                return texture.m_asset.Get();
        }

        return nullptr;
    }


    const Core::ShaderStructLayout& MaterialInstanceRuntime::GetLayout(const MaterialParameterScope scope) const
    {
        return scope == MaterialParameterScope::kMaterial ? m_materialLayout : m_instanceLayout;
    }


    festd::vector<std::byte> MaterialInstanceRuntime::PackParameters(const MaterialParameterScope scope) const
    {
        const Core::ShaderStructLayout& layout = GetLayout(scope);
        festd::vector<std::byte> bytes(Math::Max(layout.m_byteSize, 16u));
        memset(bytes.data(), 0, bytes.size());

        for (const MaterialParameterDesc& parameter : m_material->m_parameters)
        {
            if (parameter.m_scope != scope)
                continue;

            const Core::ShaderStructMember* member = FindMember(layout, parameter.m_name);
            FE_Assert(member != nullptr, "Material parameter missing in shader reflection");

            const uint32_t offset = member->m_offset;
            FE_Assert(offset + member->m_byteSize <= bytes.size());

            const MaterialParameterValue* value = FindValue(parameter.m_name);
            if (parameter.m_type == MaterialParameterType::kTexture2D)
            {
                FE_Assert(member->m_type == Core::ShaderStructMemberType::kTexture2DDescriptor);

                uint32_t textureIndex = kInvalidIndex;
                if (value != nullptr && value->m_texture.GetAssetID().IsValid())
                {
                    const TextureAsset* texture = FindTexture(parameter.m_name);
                    FE_Assert(texture && texture->m_texture);
                    textureIndex = texture->m_descriptorIndex;
                    FE_Assert(textureIndex != kInvalidIndex);
                }

                memcpy(bytes.data() + offset, &textureIndex, sizeof(textureIndex));
            }
            else
            {
                const Vector4 parameterValue = value != nullptr ? value->m_value : parameter.m_defaultValue;
                memcpy(bytes.data() + offset, &parameterValue, Math::Min<uint32_t>(member->m_byteSize, sizeof(parameterValue)));
            }
        }

        return bytes;
    }


    BufferPointer MaterialInstanceRuntime::GetMaterialParameters() const
    {
        return m_materialAllocation.m_devicePointer;
    }


    uint32_t MaterialInstanceRuntime::GetTextureMapping(const Env::Name parameter) const
    {
        const MaterialParameterDesc* desc = FindParameter(parameter);
        if (desc == nullptr || desc->m_type != MaterialParameterType::kTexture2D)
            return kTextureMappingUnsupported;

        return PackTextureMapping(desc->m_mapping);
    }


    uint32_t MaterialInstanceRuntime::PackTextureMapping(const MaterialTextureMapping& mapping) const
    {
        if (mapping.m_uvSet >= kMeshUvSetCount)
            return kTextureMappingUnsupported;

        const bool isTriplanar = mapping.m_projection == MaterialTextureProjection::kTriplanar;
        uint32_t packed = isTriplanar ? kTextureMappingTriplanar : kTextureMappingTexcoord;
        packed |= mapping.m_uvSet << kTextureMappingUvSetShift;
        if (!mapping.m_uvTransform.IsValid())
            return packed;

        const MaterialParameterDesc* transform = FindParameter(mapping.m_uvTransform);
        if (transform == nullptr || transform->m_type != MaterialParameterType::kVector)
            return kTextureMappingUnsupported;

        const Core::ShaderStructMember* member = FindMember(GetLayout(transform->m_scope), mapping.m_uvTransform);
        if (member == nullptr || member->m_byteSize < sizeof(float) * 2)
            return kTextureMappingUnsupported;

        if (member->m_offset > kTextureMappingMaxTransformByteOffset)
            return kTextureMappingUnsupported;

        packed |= kTextureMappingTransformFlag | member->m_offset << kTextureMappingTransformByteOffsetShift;
        if (transform->m_scope == MaterialParameterScope::kInstance)
            packed |= kTextureMappingInstanceTransformFlag;

        if (member->m_byteSize >= sizeof(float) * 4)
            packed |= kTextureMappingTransformOffsetFlag;

        return packed;
    }


    MaterialParameterAllocator::Allocation MaterialInstanceRuntime::AllocateInstanceParameters()
    {
        MaterialParameterAllocator::Allocation allocation = m_allocator->Allocate(m_instanceBytes.size());
        m_allocator->Write(allocation, m_instanceBytes.data(), m_instanceBytes.size());
        m_instanceAllocations.push_back(allocation);
        return allocation;
    }


    void MaterialInstanceRuntime::FreeInstanceParameters(const MaterialParameterAllocator::Allocation allocation)
    {
        const auto it = festd::find_if(m_instanceAllocations, [&](const MaterialParameterAllocator::Allocation& candidate) {
            return candidate.m_pageIndex == allocation.m_pageIndex && candidate.m_block.m_offset == allocation.m_block.m_offset
                && candidate.m_block.m_level == allocation.m_block.m_level;
        });
        FE_Assert(it != m_instanceAllocations.end());
        m_allocator->Free(allocation);
        m_instanceAllocations.erase_unsorted(it);
    }


    void MaterialInstanceRuntime::RefreshDescriptors()
    {
        RefreshLayouts();

        const festd::vector<std::byte> materialBytes = PackParameters(MaterialParameterScope::kMaterial);
        if (materialBytes.size() != m_materialBytes.size()
            || memcmp(materialBytes.data(), m_materialBytes.data(), materialBytes.size()) != 0)
        {
            m_materialBytes = materialBytes;
            m_allocator->Write(m_materialAllocation, m_materialBytes.data(), m_materialBytes.size());
        }

        const festd::vector<std::byte> instanceBytes = PackParameters(MaterialParameterScope::kInstance);
        if (instanceBytes.size() != m_instanceBytes.size()
            || memcmp(instanceBytes.data(), m_instanceBytes.data(), instanceBytes.size()) != 0)
        {
            m_instanceBytes = instanceBytes;
            for (const MaterialParameterAllocator::Allocation allocation : m_instanceAllocations)
                m_allocator->Write(allocation, m_instanceBytes.data(), m_instanceBytes.size());
        }
    }


    bool MaterialInstanceRuntime::HasTechnique(const Env::Name role) const
    {
        return FindTechnique(role) != nullptr;
    }


    bool MaterialInstanceRuntime::ReadsMaterialInPixelShader(const Env::Name role) const
    {
        const MaterialTechniqueDesc* technique = FindTechnique(role);
        if (technique == nullptr || !technique->m_pixelShader.IsValid())
            return false;

        const Env::Name defines = technique->m_shaderDefines.empty() ? Env::Name::kEmpty : Env::Name(technique->m_shaderDefines);
        const Rc reflection = m_pipelineFactory->GetShaderLibrary()->GetCompiledReflection(technique->m_pixelShader, defines);
        if (!reflection)
            return false;

        for (const Core::ShaderStructLayout& layout : reflection->GetStructLayouts())
        {
            if (layout.m_name == Env::Name("MaterialParameters"))
                return true;
        }

        return false;
    }


    const MaterialTechniqueDesc* MaterialInstanceRuntime::FindTechnique(const Env::Name role) const
    {
        for (const MaterialTechniqueDesc& technique : m_material->m_techniques)
        {
            if (technique.m_role == role && technique.m_permutationKey == m_instance->m_permutationKey)
                return &technique;
        }

        return nullptr;
    }


    Core::ComputePipeline* MaterialInstanceRuntime::GetComputePipeline(const Env::Name role, const uint32_t waveLaneCount)
    {
        for (const PipelineEntry& entry : m_pipelines)
        {
            if (entry.m_role == role && entry.m_waveLaneCount == waveLaneCount)
                return entry.m_computePipeline;
        }

        const MaterialTechniqueDesc* technique = FindTechnique(role);
        if (technique == nullptr)
            return nullptr;

        FE_Assert(technique->m_kind == MaterialTechniqueKind::kCompute);

        Core::ComputePipelineRequest request;
        request.m_desc.SetComputeShader(technique->m_computeShader);
        request.m_defines = technique->m_shaderDefines.empty() ? Env::Name::kEmpty : Env::Name(technique->m_shaderDefines);
        if (waveLaneCount != 32)
        {
            FE_Assert(waveLaneCount == 64);
            request.m_defines = Env::Name(Fmt::Format("{} EVALUATION_LANES=64", technique->m_shaderDefines));
        }

        const Core::ComputeCapabilities capabilities = m_pipelineFactory->GetDevice()->GetComputeCapabilities();
        const bool supportsLaneCount =
            waveLaneCount >= capabilities.m_minWaveLaneCount && waveLaneCount <= capabilities.m_maxWaveLaneCount;
        if (capabilities.m_waveLaneCountControl && supportsLaneCount)
            request.m_desc.m_waveLaneCount = waveLaneCount;

        Core::ComputePipeline* pipeline = m_pipelineFactory->CreateComputePipeline(request);
        pipeline->GetCompletionWaitGroup()->Wait();
        if (!pipeline->IsReady())
        {
            Logger::LogError("Failed to compile material '{}' compute technique '{}'", m_material->m_name, role);
            return nullptr;
        }

        PipelineEntry& entry = m_pipelines.emplace_back();
        entry.m_role = role;
        entry.m_computePipeline = pipeline;
        entry.m_waveLaneCount = waveLaneCount;
        return pipeline;
    }


    Core::GraphicsPipeline* MaterialInstanceRuntime::GetPipeline(const Env::Name role)
    {
        for (const PipelineEntry& entry : m_pipelines)
        {
            if (entry.m_role == role)
                return entry.m_pipeline;
        }

        const MaterialTechniqueDesc* technique = FindTechnique(role);
        if (technique == nullptr)
        {
            Logger::LogError("Material '{}' lacks technique '{}' for permutation '{}'",
                             m_material->m_name,
                             role,
                             m_instance->m_permutationKey);
        }

        FE_Assert(technique != nullptr, "Missing material technique");
        FE_Assert(technique->m_kind == MaterialTechniqueKind::kGraphics);

        Core::GraphicsPipelineRequest request;
        if (technique->m_vertexShader.IsValid())
            request.m_desc.SetVertexShader(technique->m_vertexShader);
        if (technique->m_amplificationShader.IsValid())
            request.m_desc.SetAmplificationShader(technique->m_amplificationShader);
        if (technique->m_meshShader.IsValid())
            request.m_desc.SetMeshShader(technique->m_meshShader);
        if (technique->m_pixelShader.IsValid())
            request.m_desc.SetPixelShader(technique->m_pixelShader);
        request.m_desc.SetRTVFormats(technique->m_renderTargetFormats)
            .SetDSVFormat(technique->m_depthTargetFormat)
            .SetDepthStencil(technique->m_depthStencil)
            .SetRasterization(technique->m_rasterization)
            .SetColorBlend(technique->m_blend);
        request.m_defines = technique->m_shaderDefines.empty() ? Env::Name::kEmpty : Env::Name(technique->m_shaderDefines);

        Core::GraphicsPipeline* pipeline = m_pipelineFactory->CreateGraphicsPipeline(request);
        pipeline->GetCompletionWaitGroup()->Wait();
        if (!pipeline->IsReady())
        {
            Logger::LogError("Failed to compile material '{}' technique '{}'", m_material->m_name, role);
            return nullptr;
        }
        PipelineEntry& entry = m_pipelines.emplace_back();
        entry.m_role = role;
        entry.m_pipeline = pipeline;
        return pipeline;
    }
} // namespace FE::Graphics
