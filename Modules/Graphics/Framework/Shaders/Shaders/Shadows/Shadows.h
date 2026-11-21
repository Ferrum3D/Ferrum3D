#pragma once
#include <Shaders/Base/Base.h>
#include <Shaders/Lighting/LocalLighting.h>
#include <Shaders/Scene/ViewData.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics)

    //! Directional light clip levels and local light mips share one page table and atlas. Each uses a block of the page table: a
    //! virtual map of up to 4096x4096 texels split into pages, of which requested ones are backed by atlas pages.
    FE_CONSTEXPR uint32_t kDirectionalShadowMaxLevelCount = 16;
    FE_CONSTEXPR uint32_t kShadowPageSize = 128;
    FE_CONSTEXPR uint32_t kShadowBlockPagesPerAxis = 32;
    FE_CONSTEXPR uint32_t kShadowBlockPageCount = kShadowBlockPagesPerAxis * kShadowBlockPagesPerAxis;
    FE_CONSTEXPR uint32_t kShadowVirtualSize = kShadowPageSize * kShadowBlockPagesPerAxis;
    FE_CONSTEXPR uint32_t kShadowAtlasPagesPerAxis = 32;
    FE_CONSTEXPR uint32_t kShadowPhysicalPageCount = kShadowAtlasPagesPerAxis * kShadowAtlasPagesPerAxis;
    FE_CONSTEXPR uint32_t kShadowAtlasSize = kShadowPageSize * kShadowAtlasPagesPerAxis;

    //! Page table entries persist across frames. Each block addresses its 32x32 entries toroidally by world page, so a
    //! directional light level that scrolls by whole pages keeps the entries still inside it. The low bits hold the backing atlas
    //! page.
    FE_CONSTEXPR uint32_t kShadowPageAllocated = 1u << 31;
    //! Requested by a visible pixel this frame.
    FE_CONSTEXPR uint32_t kShadowPageRequested = 1u << 30;
    //! Backed this frame, so its static casters are drawn into the static atlas.
    FE_CONSTEXPR uint32_t kShadowPageDirty = 1u << 29;
    //! Overlapped by dynamic caster bounds this frame; other pages sample the static atlas directly.
    FE_CONSTEXPR uint32_t kShadowPageDynamic = 1u << 28;
    //! Coarse receiver coverage is allocated before fine requests.
    FE_CONSTEXPR uint32_t kShadowPageCoarse = 1u << 27;
    FE_CONSTEXPR uint32_t kShadowPageAdmitted = 1u << 26;
    //! Requested, but its static casters are not drawn this frame because its block was skipped. Receivers fall back to
    //! coarser pages until the block is drawn.
    FE_CONSTEXPR uint32_t kShadowPageUndrawn = 1u << 25;
    FE_CONSTEXPR uint32_t kShadowPhysicalPageMask = 0xffffu;
    //! Owner of an atlas page that backs no page table entry.
    FE_CONSTEXPR uint32_t kShadowNoOwner = 0xffffffffu;

    //! Pages backed this frame, which are also the dirty pages.
    FE_CONSTEXPR uint32_t kShadowAllocatedCounter = 0;
    FE_CONSTEXPR uint32_t kShadowOverflowCounter = 1;
    //! Atlas pages without an owner, and atlas pages whose owner was not requested this frame.
    FE_CONSTEXPR uint32_t kShadowFreeCounter = 2;
    FE_CONSTEXPR uint32_t kShadowEvictableCounter = 3;
    FE_CONSTEXPR uint32_t kShadowFreeTakenCounter = 4;
    FE_CONSTEXPR uint32_t kShadowEvictableTakenCounter = 5;
    //! The page mask of a block covers each page with 2x2 texels, so the first mip of its pyramid has one texel per page.
    FE_CONSTEXPR uint32_t kShadowMaskTexelsPerPage = 2;
    FE_CONSTEXPR uint32_t kShadowMaskSize = kShadowBlockPagesPerAxis * kShadowMaskTexelsPerPage;

    FE_CONSTEXPR uint32_t kShadowThreadCount = 256;
    FE_CONSTEXPR uint32_t kShadowTileSize = 8;

    //! Fraction of the range of a level above which receivers blend towards the next coarser level.
    FE_CONSTEXPR float kShadowLevelBlendStart = 0.5f;
    //! Texels that requests cover around a projected position in addition to the ray kernel, for the receiver offsets.
    FE_CONSTEXPR uint32_t kShadowFilterFootprintTexels = 7;
    //! Secant steps that refine where a shadow ray meets a surface; see Shadows::Trace().
    FE_CONSTEXPR uint32_t kShadowCrossingSteps = 4;
    //! Largest kernel radius in texels, which bounds the pages that a receiver requests.
    FE_CONSTEXPR uint32_t kShadowMaxKernelTexels = 256;

    //! The blocks of local light shadow maps follow those of the clip levels:
    //! each map has kLocalShadowMipCount mips of kShadowVirtualSize >> mip texels, and each mip takes one block of
    //! kShadowBlockPageCount entries, of which it uses the first (kShadowBlockPagesPerAxis >> mip) pages per axis.
    FE_CONSTEXPR uint32_t kLocalShadowMaxMapCount = 16;
    FE_CONSTEXPR uint32_t kLocalShadowMipCount = 4;
    FE_CONSTEXPR uint32_t kLocalShadowPointFaceCount = 6;
    FE_CONSTEXPR uint32_t kShadowMaxBlockCount = kDirectionalShadowMaxLevelCount + kLocalShadowMaxMapCount * kLocalShadowMipCount;
    //! Per light slot: the first map of a shadowed light, with this flag for point lights, whose six faces follow it.
    FE_CONSTEXPR uint32_t kLocalShadowPointFlag = 1u << 31;
    FE_CONSTEXPR uint32_t kLocalShadowNoMap = 0xffffffffu;

    //! Dirty pages per block after allocation, read back to skip the static views of blocks that have nothing to draw.
    FE_CONSTEXPR uint32_t kShadowBlockDirtyCounter = 8;
    FE_CONSTEXPR uint32_t kShadowPendingCounter = kShadowBlockDirtyCounter + kShadowMaxBlockCount;
    FE_CONSTEXPR uint32_t kShadowCounterCount = kShadowPendingCounter + 2 * kShadowMaxBlockCount;

    FE_CONSTEXPR uint32_t kShadowDebugLevel = 0;
    FE_CONSTEXPR uint32_t kShadowDebugPage = 1;
    FE_CONSTEXPR uint32_t kShadowDebugFactor = 2;
    //! The lowest visibility of the shadowed local lights that reach each pixel; blue where none does.
    FE_CONSTEXPR uint32_t kShadowDebugLocalFactor = 3;


    struct DirectionalShadowLevel final
    {
        float4x4 m_viewProjection;
        //! World size of a texel.
        float m_texelSize;
        uint32_t m_padding;
        //! World page at the first page of the level; world page (u, v) shows at page (u - x, v + y) of the level.
        int2 m_pageOrigin;

        FE_RTTI_Reflect("3F6A9C21-7B4E-4D18-A2C6-9E1D07B5F384");
    };


    struct ShadowData final
    {
        //! m_levelCount elements, loaded one at a time.
        ConstantsPtr<DirectionalShadowLevel> m_levels;
        //! xyz: position of the camera that requested pages; w: world size of one of its pixels at unit distance.
        float4 m_cameraPosition;
        uint32_t m_levelCount;
        uint32_t m_isOrthographicCamera;
        float m_level0TexelSize;
        //! Clip-space depth per world unit along the light direction.
        float m_depthPerUnit;
        //! Added to the continuous level of camera pixels: positive while the atlas overflows, and negative when the view
        //! upscales, so that shadow texels follow the output pixels rather than the rendered ones.
        float m_levelBias;
        //! Length in shadow texels of the ray traced through the camera depth before the shadow lookup; zero disables it.
        float m_screenTraceTexels;
        //! Tangent of the angular radius of the directional light: the penumbra radius per unit of distance between occluder and
        //! receiver.
        float m_penumbraPerDistance;
        //! Largest world radius around a receiver that its shadow rays cross; see Settings::m_maxKernelRadius.
        float m_maxKernelRadius;
        //! Seeds the noise of the shadow rays, which temporal filtering averages.
        uint32_t m_frameIndex;
        //! Shadow rays per receiver and samples per ray, of the directional light and the local lights.
        uint32_t m_rayCount;
        uint32_t m_raySampleCount;
        uint32_t m_padding;

        FE_RTTI_Reflect("28DC5AE5-CDBC-4AC3-9EFC-C6C58106A648");
    };


    //! How each block of the page table moved since the previous frame, in whole pages, and whether its pages are discarded.
    struct ShadowScroll final
    {
        int2 m_previousOrigin;
        int2 m_currentOrigin;
        uint32_t m_isReset;
        //! The static casters of the block were not drawn in the previous frame, so its dirty pages stay dirty.
        uint32_t m_keepsDirty;
        //! The static casters of the block are not drawn this frame; pages that need them become undrawn.
        uint32_t m_skipsStatic;
        uint32_t m_padding;
    };


    //! The projection of one block of the page table, for invalidating the pages that changed casters cover.
    struct ShadowBlock final
    {
        float4x4 m_viewProjection;
        int2 m_pageOrigin;
        //! Zero for blocks that no level or map uses this frame.
        uint32_t m_pagesPerAxis;
        uint32_t m_isPerspective;
    };


    //! One perspective shadow map of a local light: a spot light or a cube face of a point light.
    struct LocalShadowMapData final
    {
        float4x4 m_viewProjection;
        //! xyz: light position; w: world size of a texel of mip 0 per unit of distance along m_forward.
        float4 m_positionTexelScale;
        float3 m_forward;
        uint32_t m_firstBlock;
        //! Distance along m_forward of the depth d is x / (d + y).
        float2 m_depthToDistance;
        //! Radius of the light sphere, which the shadow rays aim at.
        float m_lightRadius;
        uint32_t m_padding;
    };


    //! Shadow inputs of shading passes, for the directional light and the local lights; an invalid m_data leaves all lights
    //! unshadowed.
    struct ShadowBinding final
    {
        ConstantsPtr<ShadowData> m_data;
        StructuredBufferDescriptor<uint32_t> m_pageTable;
        Texture2DDescriptor<uint32_t> m_atlas;
        Texture2DDescriptor<uint32_t> m_staticAtlas;
        //! Set only by forward transparency, which declares its UAV separately.
        RWStructuredBufferDescriptor<uint32_t> m_feedback;
        StructuredBufferDescriptor<LocalShadowMapData> m_localMaps;
        //! Indexed by light slot, see kLocalShadowPointFlag.
        StructuredBufferDescriptor<uint32_t> m_localLightMaps;

        FE_RTTI_Reflect("9986FA74-4758-47DA-AB81-3A6953060564");
    };


    //! Clears the per-frame page bits and frees the pages that scrolled out of their level, or every page on a reset.
    struct ShadowUpdateConstants final
    {
        RWStructuredBufferDescriptor<uint32_t> m_pageTable;
        RWStructuredBufferDescriptor<uint32_t> m_owners;
        RWStructuredBufferDescriptor<uint32_t> m_counters;
        StructuredBufferDescriptor<ShadowScroll> m_scroll;
        uint32_t m_pageCount;
        uint32_t m_isReset;
        RWStructuredBufferDescriptor<uint32_t> m_feedback;
        uint32_t m_forceCoarsePages;

        FE_RTTI_Reflect("28CB9DB3-34D8-4ACF-8D95-622B4FB7E51D");
    };


    //! Frees the pages of every block that overlap world bounds where static casters changed, or marks the pages that
    //! the bounds of dynamic casters overlap. One group handles one region in one block.
    struct ShadowInvalidateConstants final
    {
        StructuredBufferDescriptor<ShadowBlock> m_blocks;
        //! Pairs of minimum and maximum corners.
        StructuredBufferDescriptor<float4> m_regions;
        RWStructuredBufferDescriptor<uint32_t> m_pageTable;
        RWStructuredBufferDescriptor<uint32_t> m_owners;
        uint32_t m_marksDynamic;

        FE_RTTI_Reflect("989CB824-D885-4004-A298-672C2B610EE6");
    };


    struct ShadowMarkConstants final
    {
        ConstantsPtr<ShadowData> m_data;
        ConstantsPtr<ViewData> m_view;
        Texture2DDescriptor<float> m_depth;
        RWStructuredBufferDescriptor<uint32_t> m_pageTable;
        LocalLightingBinding m_localLighting;
        StructuredBufferDescriptor<LocalShadowMapData> m_localMaps;
        StructuredBufferDescriptor<uint32_t> m_localLightMaps;
        uint2 m_resolution;
        uint32_t m_isCoarse;
        //! Coarse requests only: minimum and maximum normalized device coordinates of the tiles that request pages.
        float4 m_coarseRect;
        //! Coarse requests only: the nearest and farthest distance from the camera that requests pages.
        float2 m_coarseRange;

        FE_RTTI_Reflect("E507BE80-30F5-4F93-9007-4765C56FEFEC");
    };


    //! Lists the atlas pages that new requests may take: free ones first, then those whose page was not requested.
    struct ShadowCollectConstants final
    {
        StructuredBufferDescriptor<uint32_t> m_pageTable;
        StructuredBufferDescriptor<uint32_t> m_owners;
        RWStructuredBufferDescriptor<uint32_t> m_freePages;
        RWStructuredBufferDescriptor<uint32_t> m_evictablePages;
        RWStructuredBufferDescriptor<uint32_t> m_counters;

        FE_RTTI_Reflect("B1F80779-5448-495F-B829-360D17BA8DA6");
    };


    struct ShadowAllocateConstants final
    {
        RWStructuredBufferDescriptor<uint32_t> m_pageTable;
        RWStructuredBufferDescriptor<uint32_t> m_owners;
        StructuredBufferDescriptor<uint32_t> m_freePages;
        StructuredBufferDescriptor<uint32_t> m_evictablePages;
        RWStructuredBufferDescriptor<uint32_t> m_dirtyPages;
        RWStructuredBufferDescriptor<uint32_t> m_counters;
        uint32_t m_pageCount;
        uint32_t m_levelCount;
        uint32_t m_phase;
        RWStructuredBufferDescriptor<uint32_t> m_requestRanks;
        StructuredBufferDescriptor<ShadowScroll> m_scroll;

        FE_RTTI_Reflect("473BC936-CCD3-46BE-A165-BB6B8FA356BE");
    };


    //! Clears the static atlas pages that are drawn this frame.
    struct ShadowClearAtlasConstants final
    {
        StructuredBufferDescriptor<uint32_t> m_counters;
        StructuredBufferDescriptor<uint32_t> m_dirtyPages;
        RWTexture2DDescriptor<uint32_t> m_atlas;

        FE_RTTI_Reflect("1872DD60-1782-4F94-BB67-43E9B7D4A097");
    };


    //! Copies the static atlas pages of requested entries into the atlas that dynamic casters are added to.
    struct ShadowCopyPagesConstants final
    {
        StructuredBufferDescriptor<uint32_t> m_pageTable;
        StructuredBufferDescriptor<uint32_t> m_owners;
        Texture2DDescriptor<uint32_t> m_source;
        RWTexture2DDescriptor<uint32_t> m_target;
        uint32_t m_block;

        FE_RTTI_Reflect("E0B9E7A5-DC51-4E6F-A9FF-E4D063D5B436");
    };


    //! One page pyramid, written together with all other blocks and layers in a single dispatch.
    struct ShadowPageMaskTarget final
    {
        RWTexture2DDescriptor<float> m_mips[6];
        uint32_t m_level;
        uint32_t m_requiredFlags;
        int2 m_pageOrigin;
        uint32_t m_pagesPerAxis;

        FE_RTTI_Reflect("F485988A-52DB-4031-9FCD-BE5D55BAAAE9");
    };


    struct ShadowPageMaskConstants final
    {
        StructuredBufferDescriptor<uint32_t> m_pageTable;
        ConstantsPtr<ShadowPageMaskTarget> m_targets;

        FE_RTTI_Reflect("DA1D75B4-3D68-491F-B2F5-4F3ABDD108D3");
    };


    //! One view of a shadow mesh pass: a clip level or a mip of a local map. All views of a pass share its viewport of
    //! kShadowVirtualSize texels; smaller views use its top left corner.
    struct ShadowRasterView final
    {
        int2 m_pageOrigin;
        //! The block of the page table that the view draws.
        uint32_t m_level;
        //! Texels per axis of the view.
        uint32_t m_size;

        FE_RTTI_Reflect("26E1A76C-89F6-478B-ACC6-2D93CAE19919");
    };


    //! Read by the shadow depth pixel shader through MeshPassData::m_passData; it writes pages with all of m_requiredFlags.
    struct ShadowRasterData final
    {
        StructuredBufferDescriptor<uint32_t> m_pageTable;
        RWTexture2DDescriptor<uint32_t> m_atlas;
        //! Indexed like the MeshViewData elements of the pass.
        ConstantsPtr<ShadowRasterView> m_views;
        uint32_t m_requiredFlags;

        FE_RTTI_Reflect("C9438732-66F5-451D-A219-B71D3A5FB449");
    };


    //! Base pass of the shadow mesh passes of one layer; pixel shaders write the atlas without render targets.
    struct ShadowRasterPassDesc final
    {
        //! Left invalid: it declares the render target state of a pass without attachments.
        Core::PassDepthTarget m_depthTarget;
        Core::PassViewport m_viewport;

        FE_RTTI_Reflect("A3E1523A-9A5E-43EF-959C-ED7B9D428905");
    };


    //! Read by the page marking pixel shader of transparent surfaces through MeshViewData::m_passData.
    struct ShadowMarkRasterData final
    {
        ConstantsPtr<ShadowData> m_data;
        RWStructuredBufferDescriptor<uint32_t> m_pageTable;
        LocalLightingBinding m_localLighting;
        StructuredBufferDescriptor<LocalShadowMapData> m_localMaps;
        StructuredBufferDescriptor<uint32_t> m_localLightMaps;

        FE_RTTI_Reflect("F1905EB0-46BE-4F0C-9DCE-40D78AA3F97F");
    };


    //! Base pass of the mesh passes that request pages for transparent surfaces in front of the camera depth.
    struct ShadowMarkRasterPassDesc final
    {
        //! Tested but not written, so only surfaces in front of opaque geometry request pages.
        Core::PassDepthTarget m_depthTarget;
        Core::PassViewport m_viewport;

        FE_RTTI_Reflect("465C550C-FB30-48C4-9955-941047DDFB20");
    };


    struct ShadowDebugConstants final
    {
        ShadowBinding m_shadow;
        LocalLightingBinding m_localLighting;
        ConstantsPtr<ViewData> m_view;
        Texture2DDescriptor<float> m_depth;
        Texture2DDescriptor<uint32_t> m_g1;
        RWTexture2DDescriptor<float3> m_output;
        uint2 m_resolution;
        uint32_t m_mode;

        FE_RTTI_Reflect("B505A020-55DF-4B11-94EC-974A31F91BE4");
    };

#if !FE_HOST
    //! Device address loads are vector loads even from a uniform address, since the memory may be written, so their
    //! results stay in vector registers unless they are moved to scalar registers explicitly.
    ShadowData WaveUniformShadowData(ShadowData data)
    {
        data.m_cameraPosition = WaveReadLaneFirst(data.m_cameraPosition);
        data.m_levelCount = WaveReadLaneFirst(data.m_levelCount);
        data.m_isOrthographicCamera = WaveReadLaneFirst(data.m_isOrthographicCamera);
        data.m_level0TexelSize = WaveReadLaneFirst(data.m_level0TexelSize);
        data.m_depthPerUnit = WaveReadLaneFirst(data.m_depthPerUnit);
        data.m_levelBias = WaveReadLaneFirst(data.m_levelBias);
        data.m_screenTraceTexels = WaveReadLaneFirst(data.m_screenTraceTexels);
        data.m_penumbraPerDistance = WaveReadLaneFirst(data.m_penumbraPerDistance);
        data.m_maxKernelRadius = WaveReadLaneFirst(data.m_maxKernelRadius);
        data.m_frameIndex = WaveReadLaneFirst(data.m_frameIndex);
        data.m_rayCount = WaveReadLaneFirst(data.m_rayCount);
        data.m_raySampleCount = WaveReadLaneFirst(data.m_raySampleCount);
        return data;
    }
#endif

#if FE_HOST
    static_assert(sizeof(DirectionalShadowLevel) == 80);
    static_assert(sizeof(ShadowData) == 72);
    static_assert(sizeof(LocalShadowMapData) == 112);
#endif
FE_HOST_END_NAMESPACE
