#include <Framework/Entities/EntityWorld.h>
#include <GameFramework/Components/PostProcessComponent.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <Graphics/Features/PostProcess/ColorGrading.h>
#include <Graphics/Features/PostProcess/Exposure.h>

namespace FE::GameFramework
{
    PostProcessComponent::PostProcessComponent()
    {
        m_profile.Add<Graphics::Exposure::Settings>();
        m_profile.Add<Graphics::ColorGrading::Settings>();
    }


    PostProcessVolumeComponent::PostProcessVolumeComponent(const PostProcessVolumeComponent& other)
        : m_halfExtent(other.m_halfExtent)
        , m_priority(other.m_priority)
        , m_blendDistance(other.m_blendDistance)
        , m_weight(other.m_weight)
        , m_profile(other.m_profile)
    {
    }


    Framework::LifecycleResult PostProcessVolumeComponent::Activate(Framework::ComponentContext& context)
    {
        auto* service = context.m_world.FindService<WorldGraphicsSceneService>();
        if (!service)
            return Framework::LifecycleResult::kFailed;

        auto& modules = service->GetScene().GetModules();
        if (!modules.Contains<Graphics::PostProcessVolumesSceneModule>())
            modules.Add<Graphics::PostProcessVolumesSceneModule>();

        m_volume = modules.Find<Graphics::PostProcessVolumesSceneModule>().CreateVolume();
        return Framework::LifecycleResult::kSucceeded;
    }


    void PostProcessVolumeComponent::Deactivate(Framework::ComponentContext& context)
    {
        auto* service = context.m_world.FindService<WorldGraphicsSceneService>();
        FE_Assert(service);
        service->GetScene().GetModules().Find<Graphics::PostProcessVolumesSceneModule>().DestroyVolume(m_volume);
        m_volume = {};
    }
} // namespace FE::GameFramework
