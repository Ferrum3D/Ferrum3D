#pragma once
#include <Core/Math/Quaternion.h>
#include <Graphics/Scene/Scene.h>
#include <Shaders/Lighting/GlobalLighting.h>

namespace FE::Graphics
{
    struct DirectionalLightParameters final
    {
        FE_RTTI_Reflect("B75A26B1-C949-49C5-A011-C033AAB64555");
        FE_RTTI_Serialize();

        //! Local +Z points towards the light source; world +Y is the atmosphere's up axis at the origin.
        FE_META(Rtti::DisplayName("Orientation"))
        Quaternion m_orientation = Quaternion::kIdentity;
        FE_META(Rtti::DisplayName("Color (linear RGB)"))
        PackedVector3F m_color{ 1.0f, 1.0f, 1.0f };
        //! Reference daylight illuminance before atmospheric attenuation; 120000 lux uses the model's physical scale.
        FE_META(Rtti::DisplayName("Illuminance (lux)"))
        float m_illuminanceLux = 0.0f;
        //! Angular radius of the disc shown in the sky; it also sizes the shadow penumbrae.
        FE_META(Rtti::DisplayName("Angular radius (radians)"))
        float m_angularRadius = 0.004675f;

        [[nodiscard]] bool Validate() const;
    };


    struct SkyAtmosphereParameters final
    {
        FE_RTTI_Reflect("60B4BD91-0A5F-4F4A-84FE-9001ABD17E4A");
        FE_RTTI_Serialize();

        FE_META(Rtti::DisplayName("Turbidity (1-10)"))
        float m_turbidity = 2.0f;
        FE_META(Rtti::DisplayName("Ground albedo"))
        PackedVector3F m_groundAlbedo{ 0.1f, 0.1f, 0.1f };

        [[nodiscard]] bool Validate() const;
    };


    struct GlobalLightingParameters final
    {
        FE_RTTI_Reflect("4916EC59-742A-498C-99DD-DC0764001791");
        FE_RTTI_Serialize();

        FE_META(Rtti::DisplayName("Directional light"))
        DirectionalLightParameters m_directionalLight;
        FE_META(Rtti::DisplayName("Sky atmosphere"))
        SkyAtmosphereParameters m_atmosphere;

        [[nodiscard]] bool Validate() const;
        [[nodiscard]] GlobalLightingData BuildRenderData() const;
    };


    struct GlobalLightingSceneModule final : public SceneModuleBase
    {
        FE_RTTI("636C5C42-D046-48E5-991E-90AB330AD0D0");

        explicit GlobalLightingSceneModule(Scene* scene);

        bool SetParameters(const GlobalLightingParameters& parameters);
        [[nodiscard]] const GlobalLightingParameters& GetParameters() const;

        void Update() override;
        void PrepareRenderView(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard,
                               Core::RingUploader& uploader) override;

    private:
        void DoRelease() override;

        GlobalLightingParameters m_parameters;
        GlobalLightingData m_renderData{};
        bool m_dirty = true;
    };
} // namespace FE::Graphics
