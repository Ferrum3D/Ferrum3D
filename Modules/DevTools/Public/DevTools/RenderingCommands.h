#pragma once
#include <Core/Math/Transform.h>
#include <DevTools/Command.h>
#include <GameFramework/Services/WorldGraphicsSceneService.h>
#include <festd/vector.h>

namespace FE::Framework
{
    struct Entity;
} // namespace FE::Framework

namespace FE::Commands
{
    struct WorldDocument;


    //! @brief Culling counters of one rendered frame, read back from the GPU a few frames later.
    struct CullingStatistics final
    {
        FE_RTTI_Reflect("C40CC951-F69A-4550-BAB3-380C40450477");

        //! False until the first readback arrived.
        bool m_isValid = false;
        uint32_t m_instancesTested = 0;
        uint32_t m_instancesFrustumCulled = 0;
        //! Instances culled by the depth pyramid; shadow passes count those that touch no drawn page.
        uint32_t m_instancesOcclusionCulled = 0;
        uint32_t m_instancesRendered = 0;
        uint32_t m_instancesRenderedLate = 0;
        uint32_t m_meshletsTested = 0;
        uint32_t m_meshletsFrustumCulled = 0;
        uint32_t m_meshletsOcclusionCulled = 0;
        uint32_t m_meshletsRendered = 0;
        uint32_t m_trianglesRendered = 0;
        //! Rendered instances per LOD from the most detailed one, without the coarsest LODs that rendered none.
        festd::vector<uint32_t> m_lodInstances;
    };


    //! @brief Occupancy of the shadow atlas of a camera view, read back a few frames late.
    struct ShadowAtlasStatistics final
    {
        FE_RTTI_Reflect("34026B17-65D1-4518-B21A-853B261C0964");

        bool m_isValid = false;
        //! Clip levels and local map mips that every receiver skips; it rises while page requests overflow the atlas.
        uint32_t m_levelBias = 0;
        //! Levels added because the view upscales.
        float m_upscaleLevelBias = 0.0f;
        uint32_t m_usedPages = 0;
        uint32_t m_pageCount = 0;
        uint32_t m_drawnPages = 0;
        uint32_t m_overflowPages = 0;
    };


    struct TextureStreamingStatistics final
    {
        FE_RTTI_Reflect("BCAC1D24-EF3F-4181-BB93-738366FD9EF5");

        uint64_t m_budgetedBytes = 0;
        uint64_t m_mappedHeapBytes = 0;
        uint32_t m_reservedTextures = 0;
        uint64_t m_mappedTiles = 0;
        uint64_t m_unmappedTiles = 0;
    };


    //! @brief Statistics of the rendered camera view of the world and of texture streaming.
    struct RenderingStatistics final
    {
        FE_RTTI_Reflect("7AEC2F80-75E4-4794-A75E-3E88DDB33BFD");

        uint32_t m_cameraViews = 0;
        //! Debug mode of the camera views; none renders lit output.
        Env::Name m_debugMode;
        CullingStatistics m_culling;
        CullingStatistics m_staticShadows;
        CullingStatistics m_dynamicShadows;
        ShadowAtlasStatistics m_shadowAtlas;
        //! False until automatic exposure metered a frame; the applied EV100 is valid either way.
        bool m_isExposureMetered = false;
        float m_ev100 = 0.0f;
        float m_meteredEV100 = 0.0f;
        TextureStreamingStatistics m_textures;
    };


    //! @brief The camera view whose statistics are shown: the first enabled view of the scene, or its first view if none is.
    [[nodiscard]] const Graphics::View* FindRenderedView(const Graphics::Scene& scene);

    //! @brief Collect the statistics of the world's camera views; false if the world has no graphics scene.
    bool CollectRenderingStatistics(const Framework::EntityWorld& world, RenderingStatistics& result);

    //! @brief The camera entity a command addresses: the entity, or the first active root entity with a camera for null.
    [[nodiscard]] Framework::Entity* FindCamera(const WorldDocument& world, Uuid entity);


    struct FE_META(Commands::Name("rendering.set")
                   + Commands::Description("Change the rendering settings of every camera view, e.g. the debug mode or culling")
                   + Commands::Flags(Commands::CommandFlags::kNoHistory | Commands::CommandFlags::kRuntime))
        SetRenderingSettingsCommand final : public Command
    {
        FE_RTTI("5620119D-09EF-484D-9182-A1156AB9B859");
        FE_RTTI_Reflect();

        //! Scripts and agents start from the current settings, so a table changes only the fields it names.
        GameFramework::CameraViewSettings m_settings;

        Result Execute(Context& context) override;
    };


    struct FE_META(
        Commands::Name("rendering.stats")
        + Commands::Description("Statistics of the rendered camera view: culling, shadows, exposure and texture streaming")
        + Commands::Flags(Commands::CommandFlags::kNoHistory | Commands::CommandFlags::kRuntime))
        GetRenderingStatisticsCommand final : public Command
    {
        FE_RTTI("A858EDCB-17BD-48A2-B635-C7EF864128F8");
        FE_RTTI_Reflect();

        Result Execute(Context& context) override;
    };


    struct FE_META(Commands::Name("camera.place")
                   + Commands::Description("Move a camera; without an entity, the first active camera")
                   + Commands::Flags(Commands::CommandFlags::kRuntime)) PlaceCameraCommand final : public Command
    {
        FE_RTTI("D2E98213-0293-4F52-A495-64E18E03FCB5");
        FE_RTTI_Reflect();

        Uuid m_entity = Uuid::kNull;
        //! Local transform of the camera; scripts and agents start from the current one, so a table changes only the fields
        //! it names.
        Transform m_transform = Transform::Identity();

        Result Execute(Context& context) override;
    };
} // namespace FE::Commands
