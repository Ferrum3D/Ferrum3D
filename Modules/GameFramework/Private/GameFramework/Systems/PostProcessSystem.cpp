#include <Framework/Entities/Query.h>
#include <GameFramework/Components/PostProcessComponent.h>
#include <GameFramework/Components/TransformComponents.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <GameFramework/Systems/PostProcessSystem.h>

namespace FE::GameFramework
{
    void PostProcessSystem::Init(Framework::EntityWorld& world)
    {
        world.Components().Register<PostProcessVolumeComponent>();
        m_changes = {};
        m_transformChanges = {};
    }


    void PostProcessSystem::Update(Framework::EntityUpdateContext& context)
    {
        auto* service = context.m_world.FindService<WorldGraphicsSceneService>();
        if (!service)
            return;

        auto* volumes = service->GetScene().GetModules().TryFind<Graphics::PostProcessVolumesSceneModule>();
        if (!volumes)
            return;

        const auto extract = [volumes](const PostProcessVolumeComponent& component) {
            Graphics::PostProcessVolume volume;
            if (const auto* previous = volumes->FindVolume(component.m_volume))
                volume.m_world = previous->m_world;

            volume.m_halfExtent = component.m_halfExtent;
            volume.m_priority = component.m_priority;
            volume.m_blendDistance = component.m_blendDistance;
            volume.m_weight = component.m_weight;
            volume.m_profile = component.m_profile;
            volumes->UpdateVolume(component.m_volume, std::move(volume));
        };
        using Query = Framework::Query<const PostProcessVolumeComponent>;
        const auto parameters = Query::Create()
                                    .SetChangeCursor(m_changes)
                                    .SetExecutionPolicy(Framework::ExecutionPolicy::kMainThread)
                                    .Traverse(context, Phases::GraphicsExtraction, extract);
        const auto transform = [volumes](const PostProcessVolumeComponent& component, const WorldTransformComponent& world) {
            volumes->SetVolumeTransform(component.m_volume, world.m_world);
        };
        using TransformQuery = Framework::Query<const PostProcessVolumeComponent, const WorldTransformComponent>;
        TransformQuery::Create()
            .SetChangeCursor(m_transformChanges)
            .SetPrerequisites({ parameters })
            .SetExecutionPolicy(Framework::ExecutionPolicy::kMainThread)
            .Traverse(context, Phases::GraphicsExtraction, transform);
    }
} // namespace FE::GameFramework
