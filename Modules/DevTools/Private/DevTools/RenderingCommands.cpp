#include <Core/RTTI/ReflectionContext.h>
#include <DevTools/CommandHost.h>
#include <DevTools/RenderingCommands.h>
#include <GameFramework/Components/CameraComponent.h>
#include <GameFramework/Components/TransformComponents.h>
#include <Graphics/Assets/TextureStreamer.h>
#include <Graphics/Features/PostProcess/Exposure.h>
#include <Graphics/Features/PostProcess/PostProcess.h>
#include <Graphics/Renderer.h>

namespace FE::Commands
{
    namespace
    {
        [[nodiscard]] CullingStatistics ConvertCullingStats(const Graphics::Culling::Stats& stats)
        {
            CullingStatistics result;
            result.m_isValid = stats.m_isValid;
            result.m_instancesTested = stats.m_instanceCandidates;
            result.m_instancesFrustumCulled = stats.m_instanceFrustumCulled;
            result.m_instancesOcclusionCulled = stats.m_instanceOcclusionCulled;
            result.m_instancesRendered = stats.m_instancesRendered;
            result.m_instancesRenderedLate = stats.m_instancesRenderedLate;
            result.m_meshletsTested = stats.m_meshletCandidates;
            result.m_meshletsFrustumCulled = stats.m_meshletFrustumCulled;
            result.m_meshletsOcclusionCulled = stats.m_meshletOcclusionCulled;
            result.m_meshletsRendered = stats.m_meshletsRendered;
            result.m_trianglesRendered = stats.m_trianglesRendered;

            uint32_t lodCount = Graphics::Culling::Stats::kMaxLodCount;
            while (lodCount > 0 && stats.m_lodInstances[lodCount - 1] == 0)
                --lodCount;

            result.m_lodInstances.assign(stats.m_lodInstances, stats.m_lodInstances + lodCount);
            return result;
        }


        void CollectViewStatistics(const Graphics::View& view, RenderingStatistics& result)
        {
            result.m_debugMode = view.GetDebugMode();
            if (const auto* culling = view.GetModules().TryFind<Graphics::Culling::ViewModule>())
                result.m_culling = ConvertCullingStats(culling->GetStats());

            if (const auto* shadows = view.GetModules().TryFind<Graphics::Shadows::ViewModule>())
            {
                result.m_staticShadows = ConvertCullingStats(shadows->GetCullingStats(Graphics::Shadows::Layer::kStatic));
                result.m_dynamicShadows = ConvertCullingStats(shadows->GetCullingStats(Graphics::Shadows::Layer::kDynamic));

                const Graphics::Shadows::PageStats pages = shadows->GetPageStats();
                result.m_shadowAtlas.m_isValid = pages.m_isValid;
                result.m_shadowAtlas.m_levelBias = pages.m_levelBias;
                result.m_shadowAtlas.m_upscaleLevelBias = pages.m_upscaleLevelBias;
                result.m_shadowAtlas.m_usedPages = pages.m_usedPages;
                result.m_shadowAtlas.m_pageCount = Graphics::kShadowPhysicalPageCount;
                result.m_shadowAtlas.m_drawnPages = pages.m_drawnPages;
                result.m_shadowAtlas.m_overflowPages = pages.m_overflowPages;
            }

            const auto* stack = view.GetModules().TryFind<Graphics::PostProcessViewModule>();
            const auto* exposure = stack ? stack->TryFind<Graphics::Exposure::PostProcessModule>() : nullptr;
            if (exposure == nullptr)
                return;

            result.m_ev100 = exposure->GetEV100();
            result.m_isExposureMetered = exposure->HasReadback();
            if (result.m_isExposureMetered)
                result.m_meteredEV100 = exposure->GetReadback().m_meteredEV100;
        }


        [[nodiscard]] GameFramework::WorldGraphicsSceneService* FindGraphics(const Context& context)
        {
            const Framework::EntityWorld* world = context.m_world.GetWorld();
            return world ? world->FindService<GameFramework::WorldGraphicsSceneService>() : nullptr;
        }
    } // namespace


    const Graphics::View* FindRenderedView(const Graphics::Scene& scene)
    {
        for (uint32_t viewIndex = 0; viewIndex < scene.GetViewCount(); ++viewIndex)
        {
            const Graphics::View* view = scene.GetView(viewIndex);
            if (view->IsEnabled())
                return view;
        }

        return scene.GetViewCount() > 0 ? scene.GetView(0) : nullptr;
    }


    bool CollectRenderingStatistics(const Framework::EntityWorld& world, RenderingStatistics& result)
    {
        const auto* graphics = world.FindService<GameFramework::WorldGraphicsSceneService>();
        if (graphics == nullptr)
            return false;

        const Graphics::Scene& scene = graphics->GetScene();
        result.m_cameraViews = scene.GetViewCount();
        if (const Graphics::View* view = FindRenderedView(scene))
            CollectViewStatistics(*view, result);

        const Graphics::TextureStreamer* textures = Graphics::Renderer::Get().GetTextureStreamer();
        if (textures == nullptr)
            return true;

        const Graphics::TextureStreamer::Statistics statistics = textures->GetStatistics();
        result.m_textures.m_budgetedBytes = textures->GetBudgetedBytes();
        result.m_textures.m_mappedHeapBytes = textures->GetMappedHeapBytes();
        result.m_textures.m_reservedTextures = statistics.m_reservedTextureCount;
        result.m_textures.m_mappedTiles = statistics.m_mappedTileCount;
        result.m_textures.m_unmappedTiles = statistics.m_unmappedTileCount;
        return true;
    }


    Framework::Entity* FindCamera(const WorldDocument& world, const Uuid entity)
    {
        if (entity != Uuid::kNull)
        {
            Framework::Entity* camera = world.Find(entity);
            return camera && camera->FindComponent<const GameFramework::CameraComponent>() ? camera : nullptr;
        }

        const Framework::EntityWorld* entities = world.GetWorld();
        if (entities == nullptr)
            return nullptr;

        Framework::Entity* result = nullptr;
        entities->TraverseRoots([&result](Framework::Entity& root) {
            if (!root.IsActive() || !root.FindComponent<const GameFramework::CameraComponent>())
                return true;

            result = &root;
            return false;
        });

        return result;
    }


    Result SetRenderingSettingsCommand::Execute(Context& context)
    {
        GameFramework::WorldGraphicsSceneService* graphics = FindGraphics(context);
        if (graphics == nullptr)
            return Result::Failure(ResultCode::kNotFound, "The world has no graphics scene");

        if (!graphics->SetCameraViewSettings(m_settings))
        {
            return Result::Failure(ResultCode::kInvalidArguments,
                                   "The shadow settings are invalid, or no camera view offers the debug mode");
        }

        return Result::Success();
    }


    Result GetRenderingStatisticsCommand::Execute(Context& context)
    {
        const Framework::EntityWorld* world = context.m_world.GetWorld();
        RenderingStatistics statistics;
        if (world == nullptr || !CollectRenderingStatistics(*world, statistics))
            return Result::Failure(ResultCode::kNotFound, "The world has no graphics scene");

        Result result;
        result.m_output.Copy(Rtti::ResolveType<RenderingStatistics>(), &statistics);
        return result;
    }


    Result PlaceCameraCommand::Execute(Context& context)
    {
        const Framework::Entity* camera = FindCamera(context.m_world, m_entity);
        if (camera == nullptr)
            return Result::Failure(ResultCode::kNotFound, "No camera to place");

        return context.m_world.SetComponentValue(context,
                                                 camera->GetUuid(),
                                                 Rtti::ResolveType<GameFramework::TransformComponent>(),
                                                 "local",
                                                 Rtti::ResolveType<Transform>(),
                                                 &m_transform);
    }
} // namespace FE::Commands
