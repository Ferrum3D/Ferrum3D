#pragma once
#include <Core/RTTI/EditorAttributes.h>
#include <Core/Utils/Icons.h>
#include <Framework/Entities/EntityComponentRegistry.h>
#include <Graphics/Features/PostProcess/PostProcessVolumesSceneModule.h>

namespace FE::GameFramework
{
    //! Camera-owned defaults and execution order. Scene volumes only override modules in this list.
    struct FE_META(Framework::Component() + Editor::Icon(FE_ICON_MD_TUNE)) PostProcessComponent final
    {
        FE_RTTI_Reflect("9D9E33AD-6E92-4A6A-96CA-A563A067B4C4");
        FE_RTTI_Serialize();

        Graphics::PostProcessProfile m_profile;
        PostProcessComponent();
    };


    struct FE_META(Framework::Component() + Editor::Icon(FE_ICON_MD_CUBE_SCAN)) PostProcessVolumeComponent final
    {
        FE_RTTI_Reflect("D0AEC669-B299-4299-8FF4-2B85EC465F4A");
        FE_RTTI_Serialize();

        PackedVector3F m_halfExtent{ 1, 1, 1 };
        float m_priority = 0;
        float m_blendDistance = 1;
        float m_weight = 1;
        Graphics::PostProcessProfile m_profile;
        FE_SKIP_SERIALIZING Graphics::PostProcessVolumeHandle m_volume;

        PostProcessVolumeComponent() = default;
        PostProcessVolumeComponent(const PostProcessVolumeComponent& other);
        PostProcessVolumeComponent(PostProcessVolumeComponent&&) noexcept = default;
        Framework::LifecycleResult Activate(Framework::ComponentContext& context);
        void Deactivate(Framework::ComponentContext& context);
    };
} // namespace FE::GameFramework
