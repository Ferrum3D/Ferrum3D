#include <Core/Math/Colorimetry.h>
#include <Core/Math/Packing.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Features/Lighting/LocalLightingSceneModule.h>
#include <Graphics/Passes/DeferredShadingPass.h>
#include <Graphics/Passes/ForwardTransparencyPass.h>
#include <Graphics/RendererImpl.h>
#include <Graphics/Scene/RenderViewData.h>
#include <Graphics/Scene/View.h>
#include <cmath>
#include <cstring>
#include <limits>

namespace FE::Graphics
{
    namespace
    {
        FE_COMPUTE_PIPELINE_SET(CullLocalLightsPipeline, "Shaders/Lighting/CullLocalLights.cs.hlsl");
    } // namespace


    bool LocalLightParameters::Validate() const
    {
        if (m_intensity < 0 || m_range <= 0)
            return false;

        if (!(m_size >= 0 && m_size < m_range))
            return false;

        if (m_unit != LightUnit::kCandela && m_unit != LightUnit::kLumen)
            return false;

        if (m_colorMode == LightColorMode::kTemperature)
            return m_temperature >= 1000 && m_temperature <= 40000;

        if (m_colorMode != LightColorMode::kRGB)
            return false;

        return m_color.x >= 0 && m_color.y >= 0 && m_color.z >= 0;
    }


    PackedVector3F LocalLightParameters::GetLinearColor() const
    {
        if (m_colorMode == LightColorMode::kRGB)
            return m_color;

        return PackedVector3F(Math::BlackbodyLinearColor(m_temperature));
    }


    float LocalLightParameters::GetCandela(const float innerAngle, const float outerAngle) const
    {
        if (m_unit == LightUnit::kCandela)
            return m_intensity;

        // Angular attenuation is smoothstep(cosOuter, cosInner, cosTheta); its integral is half the ramp width.
        const float solidAngle = 2 * Constants::kPI * (1 - 0.5f * (std::cos(innerAngle) + std::cos(outerAngle)));
        return m_intensity / Math::Max(solidAngle, 0.000001f);
    }


    LocalLightData PackLocalLightData(const Vector3 position, const float range, const Vector3 color, const float candela,
                                      const Vector3 direction, const float innerAngle, const float outerAngle)
    {
        LocalLightData data{};
        data.m_positionRange = PackedVector4F(Vector4(position, range));
        const float peak = Math::Max(color.x, Math::Max(color.y, color.z));
        if (peak > 0 && candela > 0)
        {
            // Use the shared unsigned-float exponent range to retain dim channels in high-contrast colors.
            constexpr float kColorScale = 32768.0f;
            data.m_color = Math::Pack::RGB32FloatToR11G11B10Float((color / peak) * kColorScale);
            const double multiplier = static_cast<double>(peak) * candela / kColorScale;
            data.m_colorMultiplier =
                static_cast<float>(Math::Min(multiplier, static_cast<double>(std::numeric_limits<float>::max())));
        }

        if (outerAngle >= Constants::kPI * 0.5f)
        {
            data.m_coneAngles = kLocalPointLightCone;
        }
        else
        {
            data.m_direction = Math::Pack::NormalToOctahedral16Snorm(direction);
            const uint32_t inner =
                static_cast<uint32_t>(Math::Clamp(innerAngle * kLocalLightConeAngleScale + 0.5f, 0.0f, 65534.0f));
            const uint32_t outer =
                static_cast<uint32_t>(Math::Clamp(outerAngle * kLocalLightConeAngleScale + 0.5f, 0.0f, 65534.0f));
            data.m_coneAngles = inner | (outer << 16);
        }

        return data;
    }


    LocalLightingSceneModule::LocalLightingSceneModule(Scene* scene)
        : LocalLightingSceneModule(scene, Rtti::AssertCast<RendererImpl*>(scene->GetRenderer())->GetDatabase())
    {
    }


    LocalLightingSceneModule::LocalLightingSceneModule(Scene* scene, DB::Database* database)
        : SceneModuleBase(scene)
        , m_table(Memory::DefaultNew<LocalLightTable>(database))
    {
    }


    LightHandle LocalLightingSceneModule::CreateLight(const LocalLightData& light)
    {
        const auto row = m_table->AllocateRow();
        const uint32_t index = row.m_rowIndex;
        if (index >= m_slots.size())
            m_slots.resize(index + 1);

        Slot& slot = m_slots[index];
        FE_Assert(!slot.m_active);
        slot.m_active = true;
        m_slotCount = Math::Max(m_slotCount, index + 1);
        WriteLightRow(index, light);
        return { index, slot.m_generation };
    }


    const LocalLightData* LocalLightingSceneModule::FindLight(const LightHandle handle) const
    {
        if (handle.m_value >= m_slots.size())
            return nullptr;

        const Slot& slot = m_slots[handle.m_value];
        if (!slot.m_active || slot.m_generation != handle.m_generation)
            return nullptr;

        return &slot.m_data;
    }


    void LocalLightingSceneModule::DestroyLight(const LightHandle handle)
    {
        if (FindLight(handle) == nullptr)
            return;

        WriteLightRow(handle.m_value, LocalLightData{});
        m_table->Free(DB::Ref<LocalLightTable>{ handle.m_value });
        Slot& slot = m_slots[handle.m_value];
        slot.m_active = false;
        slot.m_castsShadows = false;
        slot.m_size = 0.0f;
        ++slot.m_generation;
        while (m_slotCount != 0 && !m_slots[m_slotCount - 1].m_active)
            --m_slotCount;
    }


    void LocalLightingSceneModule::SetLightCastsShadows(const LightHandle handle, const bool castsShadows)
    {
        if (FindLight(handle) != nullptr)
            m_slots[handle.m_value].m_castsShadows = castsShadows;
    }


    void LocalLightingSceneModule::SetLightSize(const LightHandle handle, const float size)
    {
        if (FindLight(handle) != nullptr)
            m_slots[handle.m_value].m_size = Math::Max(size, 0.0f);
    }


    void LocalLightingSceneModule::UpdateLight(const LightHandle handle, const LocalLightData& light)
    {
        const LocalLightData* current = FindLight(handle);
        if (current == nullptr || std::memcmp(current, &light, sizeof(light)) == 0)
            return;

        WriteLightRow(handle.m_value, light);
    }


    void LocalLightingSceneModule::WriteLightRow(const uint32_t rowIndex, const LocalLightData& light)
    {
        m_slots[rowIndex].m_data = light;

        const LocalLightTable::RWRow row = m_table->WriteRow(rowIndex);
        row.m_positionRange.Get() = light.m_positionRange;
        row.m_shading.Get() = LocalLightShading{ light.m_color, light.m_colorMultiplier, light.m_direction, light.m_coneAngles };
    }


    void LocalLightingSceneModule::PrepareRenderView(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard,
                                                     Core::RingUploader&)
    {
        const bool isLit =
            blackboard.Contains<DeferredShading::ViewModule*>() || blackboard.Contains<ForwardTransparency::ViewModule*>();
        if (!isLit || m_slotCount == 0)
            return;

        FE_FG_SCOPE(graph, "ClusterLocalLights");
        const auto& view = blackboard.Get<RendererViewData>();
        LightClusterData data{};
        data.m_view = view.m_view->GetViewMatrix();
        data.m_projection = view.m_view->GetProjectionMatrix();
        data.m_viewData = view.m_constants;
        const float nearPlane = Math::Max(view.m_view->GetNearPlane(), 0.001f);
        const float farPlane = Math::Max(view.m_view->GetFarPlane(), nearPlane + 0.001f);
        data.m_depth = { nearPlane,
                         farPlane,
                         kLightClusterSlices / std::log2(farPlane / nearPlane),
                         view.m_view->IsOrthographic() ? 1.0f : 0.0f };
        const PackedVector4F viewport = blackboard.Get<ViewData>().m_viewport;
        data.m_tiles = Math::CeilDivide(Vector2UInt(static_cast<uint32_t>(viewport.z), static_cast<uint32_t>(viewport.w)),
                                        kLightClusterTileSize);
        data.m_lightCount = m_slotCount;
        data.m_wordCount = Math::CeilDivide(data.m_lightCount, 32u);

        Core::Device* device = graph.GetDevice();
        const uint32_t clusterCount = data.m_tiles.x * data.m_tiles.y * kLightClusterSlices;
        auto masks = Core::Buffer::CreateStructured<uint32_t>(device, "LightClusterMasks", clusterCount * data.m_wordCount);

        auto& binding = blackboard.Add<LocalLightingBinding>();
        binding.m_lights = m_table->GetInstance();
        binding.m_clusters = graph.CreateConstants(data);
        binding.m_masks = graph.GetSRV(masks.Get());
        CullLocalLightsConstants cull{};
        cull.m_lighting = binding;
        cull.m_lighting.m_masks = {};
        cull.m_masks = graph.GetUAV(masks.Get());
        graph.AddDispatch("CullLocalLights",
                          CullLocalLightsPipeline::GetPipeline(),
                          cull,
                          Math::CeilDivide(clusterCount, kLightClusterThreadCount));
    }


    void LocalLightingSceneModule::DoRelease()
    {
        Memory::DefaultDelete(this);
    }
} // namespace FE::Graphics
