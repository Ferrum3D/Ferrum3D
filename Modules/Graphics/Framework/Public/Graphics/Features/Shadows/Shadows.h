#pragma once
#include <Core/Math/Transform.h>
#include <Core/Memory/Memory.h>
#include <Graphics/Base/DrawTag.h>
#include <Graphics/Core/FrameGraph/FrameGraph.h>
#include <Graphics/Features/Shadows/LocalShadows.h>
#include <Graphics/Passes/Tools/DepthPyramid.h>
#include <Graphics/Scene/Culling.h>
#include <Graphics/Scene/RenderViewData.h>
#include <Graphics/Scene/View.h>
#include <Shaders/Shadows/Shadows.h>
#include <festd/vector.h>

namespace FE::Graphics
{
    struct GlobalLightingParameters;
} // namespace FE::Graphics


namespace FE::Graphics::Shadows
{
    struct Settings final
    {
        FE_RTTI_Reflect("34056A71-9C08-411A-9143-E4517CD7E640");

        //! Clip levels centred on the camera; level i covers m_level0Size * 2^i.
        uint32_t m_levelCount = 8;
        //! Width of the finest clip level in world units.
        float m_level0Size = 16.0f;
        //! Distance along the light that each level covers, centred on the camera.
        float m_depthRange = 65536.0f;
        //! Error in shadow texels that the LODs of casters may have. Each level and mip selects LODs for its own resolution,
        //! so the triangles drawn into coarse pages stay proportional to their texels.
        float m_lodErrorThreshold = 2.0f;
        //! Length in shadow texels of the ray that deferred shading traces through the camera depth towards the light before
        //! the shadow lookup, which starts where the ray ends. It spans the zone where the LODs of the casters differ from
        //! the triangles the camera sees; zero disables the trace.
        float m_screenTraceTexels = 4.0f;
        //! Shadows the directional light in deferred shading with ScreenSpaceShadow instead of the ray of m_screenTraceTexels,
        //! which then only limits how far from the surface the shadow lookup starts. Local lights keep their rays.
        bool m_usesScreenSpaceShadow = true;
        //! Thickness that the screen space shadow assumes for every pixel of the camera depth, as a fraction of its depth.
        float m_screenShadowThickness = 0.005f;
        //! Sharpens the transition of the screen space shadow; at least one.
        float m_screenShadowContrast = 4.0f;
        //! Largest world radius around a receiver that its shadow rays cross, which bounds penumbra width. Capped at
        //! kShadowMaxKernelTexels texels of the receiver's level or mip.
        float m_maxKernelRadius = 0.25f;
        //! Shadow rays that each receiver traces towards the directional light and the local lights, and samples along each ray.
        //! The visibility is the fraction of rays that reach the light, and its noise is averaged by temporal filtering.
        uint32_t m_rayCount = 2;
        uint32_t m_raySampleCount = 4;
        //! Levels added to the shadow texels of a view that renders below its output resolution and upscales temporally.
        //! Texels then follow the output pixels, shifted by this bias. FSR recommends one level finer for textures, -1,
        //! since the accumulated jittered frames resolve detail finer than an output pixel, but each level finer
        //! quadruples the shadow pages and the cost of drawing and copying them.
        float m_upscaleLevelBias = 0.0f;
        //! Debug override: request only coarse receiver coverage, ignoring fine depth requests and feedback.
        bool m_forceCoarsePages = false;

        [[nodiscard]] bool Validate() const;
    };


    //! World direction from any surface towards the directional light.
    [[nodiscard]] Vector3 GetDirectionToLight(const GlobalLightingParameters& parameters);


    //! Camera and projection of one clip level, snapped to whole pages in light space so that cached pages stay valid.
    struct LevelSetup final
    {
        Transform m_camera{ kForceInit };
        Matrix4x4 m_viewProjection = Matrix4x4::kIdentity;
        float m_size = 0.0f;
        float m_texelSize = 0.0f;
        //! Light-space page of the level centre; the level covers 16 pages on each side of it.
        Vector2Int m_pageOrigin = Vector2Int::kZero;
        //! Light-space depth of the near plane, shared by all levels and snapped to a quarter of the depth range.
        float m_depthOrigin = 0.0f;
    };


    //! Clip level views around the camera position for a light that shines towards -directionToLight.
    void CalculateLevels(const Settings& settings, Vector3 cameraPosition, Vector3 directionToLight,
                         festd::fixed_vector<LevelSetup, kDirectionalShadowMaxLevelCount>& levels,
                         const float* previousDepthOrigin = nullptr);


    //! The camera whose pixels request pages; pixelFootprint is the world size of a pixel at unit distance.
    struct CameraDesc final
    {
        Vector3 m_position = Vector3::kZero;
        float m_pixelFootprint = 0.0f;
        bool m_isOrthographic = false;
    };


    [[nodiscard]] festd::fixed_vector<DirectionalShadowLevel, kDirectionalShadowMaxLevelCount> BuildShadowLevels(
        festd::span<const LevelSetup> levels);

    //! The result does not reference its levels yet: set ShadowData::m_levels to constants made from BuildShadowLevels.
    //! directionalLightAngularRadius is the angular radius of the light disc in radians, which sizes the filter kernel and the
    //! penumbrae. Level bias of a view that renders below its output resolution, see Settings::m_upscaleLevelBias; zero
    //! otherwise.
    [[nodiscard]] float GetUpscaleLevelBias(const Settings& settings, const RendererViewData& view);


    [[nodiscard]] ShadowData BuildShadowData(const Settings& settings, const CameraDesc& camera,
                                             float directionalLightAngularRadius = 0.0f);


    struct PageCache;
    struct PageFrame;


    //! Atlas occupancy of a camera view, read back a few frames late.
    struct PageStats final
    {
        //! Levels and mips that every receiver currently skips: it rises while requests overflow the atlas and falls after
        //! frames without overflow.
        uint32_t m_levelBias = 0;
        //! Levels added to every receiver because the view upscales, see Settings::m_upscaleLevelBias.
        float m_upscaleLevelBias = 0.0f;
        //! Atlas pages that back pages requested in the frame, out of kShadowPhysicalPageCount.
        uint32_t m_usedPages = 0;
        //! Pages backed in the frame, whose casters were drawn.
        uint32_t m_drawnPages = 0;
        //! Requested pages that found no atlas page.
        uint32_t m_overflowPages = 0;
        bool m_isValid = false;
    };


    //! Static casters are drawn into cached pages when the pages are backed; dynamic casters are drawn every frame.
    enum class Layer : uint32_t
    {
        kStatic,
        kDynamic,
    };

    constexpr uint32_t kLayerCount = 2;


    //! Publishes the shadows of a camera view: the clip levels of the directional light and the maps of shadow casting local
    //! lights, which share one page table and atlas. The levels and the mips of the maps that have pages to draw render together,
    //! as the views of one multi-view mesh pass per layer.
    struct ViewModule final : public ViewModuleBase
    {
        FE_RTTI("8AE8910B-A0DF-415C-A6E3-2CC1901D5A3B");

        Settings m_settings;

        explicit ViewModule(View* view);
        ~ViewModule() override;

        void Update(Core::FrameGraphBlackboard& blackboard) override;

        [[nodiscard]] festd::span<const Env::Name> GetDebugModes() const override;
        void SetDebugMode(uint32_t modeIndex) override;

        [[nodiscard]] uint32_t GetDebugMode() const override
        {
            return m_debugMode;
        }

        //! Culling counters of a layer summed over its clip levels and local map mips, read back a few frames later.
        [[nodiscard]] Culling::Stats GetCullingStats(const Layer layer) const
        {
            return m_layerStats[festd::to_underlying(layer)];
        }

        //! Where the mesh pass of a layer publishes its counters.
        [[nodiscard]] Culling::Stats& GetLayerStats(const Layer layer)
        {
            return m_layerStats[festd::to_underlying(layer)];
        }

        [[nodiscard]] PageCache& GetPageCache() const
        {
            return *m_pageCache;
        }

        [[nodiscard]] PageStats GetPageStats() const;

        [[nodiscard]] LocalShadows::MapAllocation& GetLocalMaps()
        {
            return m_localMaps;
        }

    private:
        void DoRelease() override;

        Culling::Stats m_layerStats[kLayerCount];
        festd::unique_ptr<PageCache> m_pageCache;
        LocalShadows::MapAllocation m_localMaps;
        uint32_t m_debugMode = kInvalidIndex;
    };


    //! Resources behind the ShadowBinding of a camera view, for passes that read the binding through a buffer and declare
    //! their accesses themselves.
    struct Output final
    {
        Core::StructuredBuffer<uint32_t> m_pageTable;
        Rc<Core::Texture> m_atlas;
        Rc<Core::Texture> m_staticAtlas;
        Core::StructuredBuffer<uint32_t> m_feedback;
        //! Null when no local light casts shadows.
        Core::StructuredBuffer<LocalShadowMapData> m_localMaps;
        Core::StructuredBuffer<uint32_t> m_localLightMaps;
    };


    //! Mark, allocate and render the shadow pages of the directional light and of local lights that the camera view needs;
    //! requires its main depth.
    void AddPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);

    //! Replace the view color with the selected directional shadow visualization.
    void AddDebugPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);
} // namespace FE::Graphics::Shadows
