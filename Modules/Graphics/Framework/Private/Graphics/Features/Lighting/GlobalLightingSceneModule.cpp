#include <Graphics/Core/FrameGraph/FrameGraph.h>
#include <Graphics/Features/Lighting/GlobalLightingSceneModule.h>
#include <Graphics/Features/Lighting/HosekSky.h>
#include <Shaders/Scene/ViewData.h>

namespace FE::Graphics
{
    namespace
    {
        bool IsNonnegative(const PackedVector3F value)
        {
            return value.x >= 0 && value.y >= 0 && value.z >= 0;
        }
    } // namespace


    bool SkyAtmosphereParameters::Validate() const
    {
        if (m_turbidity < 1 || m_turbidity > 10)
            return false;

        if (m_sunAngularRadius <= 0 || m_sunAngularRadius >= 0.1f)
            return false;

        if (!IsNonnegative(m_groundAlbedo) || m_groundAlbedo.x > 1 || m_groundAlbedo.y > 1 || m_groundAlbedo.z > 1)
            return false;

        return true;
    }


    bool GlobalLightingParameters::Validate() const
    {
        if (Math::LengthSquared(m_directionalLightOrientation) < 0.000001f)
            return false;

        if (m_directionalLightIlluminanceLux < 0)
            return false;

        return IsNonnegative(m_directionalLightColor) && m_atmosphere.Validate();
    }


    GlobalLightingData GlobalLightingParameters::BuildRenderData() const
    {
        FE_Assert(Validate());

        const auto& atmosphere = m_atmosphere;
        const Vector3 direction = Math::Rotate(Vector3(0, 0, 1), Math::Normalize(m_directionalLightOrientation));
        GlobalLightingData data{};
        data.m_directionIlluminance = PackedVector4F(Vector4(direction, m_directionalLightIlluminanceLux));
        data.m_colorSunRadius = PackedVector4F(Vector4(Vector3(m_directionalLightColor), atmosphere.m_sunAngularRadius));
        if (m_directionalLightIlluminanceLux > 0)
            PrecomputeHosekSky(atmosphere, direction, data);

        return data;
    }


    GlobalLightingSceneModule::GlobalLightingSceneModule(Scene* scene)
        : SceneModuleBase(scene)
    {
    }


    bool GlobalLightingSceneModule::SetParameters(const GlobalLightingParameters& parameters)
    {
        if (!parameters.Validate())
            return false;

        m_parameters = parameters;
        m_dirty = true;
        return true;
    }


    const GlobalLightingParameters& GlobalLightingSceneModule::GetParameters() const
    {
        return m_parameters;
    }


    void GlobalLightingSceneModule::Update()
    {
        if (!m_dirty)
            return;

        m_renderData = m_parameters.BuildRenderData();
        m_dirty = false;
    }


    void GlobalLightingSceneModule::PrepareRenderView(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard,
                                                      Core::RingUploader&)
    {
        GlobalLightingData lighting = m_renderData;
        lighting.m_directionIlluminance.w *= blackboard.Get<ViewData>().m_exposure.y;
        blackboard.Add<ConstantsPtr<GlobalLightingData>>(graph.CreateConstants(lighting));
    }


    void GlobalLightingSceneModule::DoRelease()
    {
        Memory::DefaultDelete(this);
    }
} // namespace FE::Graphics
