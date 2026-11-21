#pragma once
#include <Core/Math/Octree.h>
#include <Core/Math/Sphere.h>
#include <Core/Memory/BuddyAllocator.h>
#include <Graphics/Assets/Assets.h>
#include <Graphics/Assets/MaterialAssets.h>
#include <Graphics/Base/DrawTag.h>
#include <Graphics/Core/Fence.h>
#include <Graphics/Core/Readback.h>
#include <Graphics/Database/Base.h>
#include <Graphics/Materials/MaterialInstance.h>
#include <Graphics/Scene/ComputePassRegistry.h>
#include <Graphics/Scene/Culling.h>
#include <Graphics/Scene/GpuMeshWorkBuilder.h>
#include <Graphics/Scene/Scene.h>
#include <Graphics/Tables/Forwards.h>
#include <Graphics/Tables/MeshBatchTable.h>
#include <Graphics/Tables/MeshLodInfoTable.h>
#include <Graphics/Tables/MeshMemberTable.h>
#include <festd/base.h>
#include <festd/unordered_map.h>

namespace FE::Graphics
{
    struct MeshSceneModule;

    struct MeshHandle final
    {
        uint32_t m_value = kInvalidIndex;
        uint32_t m_generation = 0;

        [[nodiscard]] bool IsValid() const
        {
            return m_value != kInvalidIndex;
        }

        friend bool operator==(const MeshHandle& lhs, const MeshHandle& rhs)
        {
            return lhs.m_value == rhs.m_value && lhs.m_generation == rhs.m_generation;
        }
    };

    //! How the instance transforms of a batch change after creation.
    enum class MeshMobility : uint32_t
    {
        //! Moved rarely, e.g. by editing; data derived from the transforms may be cached across frames.
        kStatic,
        //! Moved at runtime. Batches also carry DrawTags::Static or DrawTags::Dynamic, so passes can select either.
        kDynamic,
    };


    struct MeshBatch final
    {
        static constexpr uint32_t kMaxInstanceCount = MeshMemberTable::kRowsPerPage;

        OctreeEntry m_octreeEntry;
        MeshSceneModule* m_parent = nullptr;
        DrawTagMask m_drawTagMask;
        MeshMobility m_mobility = MeshMobility::kStatic;
        festd::vector<DB::Ref<MeshInstanceTable>> m_meshInstances;
        festd::vector<MeshHandle> m_handles;
        DB::Ref<MeshBatchTable> m_tableRef;
        DB::Slice<MeshMemberTable> m_members{};
        //! Meshlet work chunks that the members need at their largest resident LODs, valid for m_workChunkRevision of the
        //! module. Bounds the work that one view makes of the batch.
        uint32_t m_workChunkBound = 0;
        uint32_t m_workChunkRevision = 0;
    };


    struct MeshGroup final
    {
        Aabb m_localBounds = Aabb::kInvalid;
        uint32_t m_instanceCount = 0;
        DB::Ref<MeshGroupTable> m_tableRef = DB::Ref<MeshGroupTable>::CreateInvalid();
        DB::Ref<MaterialInstanceTable> m_materialRef = DB::Ref<MaterialInstanceTable>::CreateInvalid();
        DB::Slice<MeshLodInfoTable> m_lodsRef{};
        IO::AssetLease<MeshAsset> m_asset;
        IO::AssetLease<MaterialInstanceAsset> m_material;
        Rc<Core::Buffer> m_buffer;
        uint32_t m_meshGeneration = 0;
        uint32_t m_materialGeneration = kInvalidIndex;
        //! The most detailed resident LOD in asset order, where LOD zero is the least detailed one.
        uint32_t m_residentLod = kInvalidIndex;
        //! Combined refinement counts of the material textures, see TextureAsset::m_refinementCount.
        uint32_t m_textureRefinement = 0;
        //! Shadow casters sample the material textures, so cached shadows are drawn again when the textures are refined.
        bool m_shadowsSampleMaterial = false;
        //! The largest meshlet count of the resident LODs.
        uint32_t m_maxMeshletCount = 0;
        //! Words of meshlet visibility bits each instance needs to cover any of its LODs.
        uint32_t m_meshletVisibilityWords = 0;
        festd::vector<MeshHandle> m_instances;
    };


    struct MeshInstanceDesc final
    {
        IO::AssetLease<MeshAsset> m_asset;
        MeshBatch* m_batch = nullptr;
        IO::AssetLease<MaterialInstanceAsset> m_material;
        Matrix3x4 m_transform = Matrix3x4::kIdentity;
    };


    struct MeshBatchDesc final
    {
        Aabb m_bounds = Aabb::kInvalid;
        DrawTagMask m_drawTagMask;
        MeshMobility m_mobility = MeshMobility::kStatic;
    };


    //! A pass that culls and draws several views of the scene with one chain of culling passes and one mesh pass, instead of
    //! one chain per view. The mesh shader of the role reads the view of each meshlet from VisibleMeshlet::m_viewIndex and
    //! places it in the viewport of the pass.
    struct MeshMultiViewPass final
    {
        //! Frustum, LOD camera, culling settings and occluder pyramid of each view. Every view has an occluder pyramid.
        festd::span<const Culling::PassData> m_views;
        //! The size in pixels that each view renders at, which its LOD selection targets.
        festd::span<const Vector2> m_viewSizes;
        Core::BasePassDescToken m_passDescToken;
        DrawTag m_drawTag;
        Env::Name m_techniqueRole;
        //! Read by the shaders of the role through MeshPassData::m_passData.
        AnyConstantsPtr m_passData;
        //! Receives the culling statistics summed over the views a few frames later, when not null. A pass without views
        //! still resolves them, and reports zero counters once the frames that drew are read back.
        Culling::Stats* m_stats = nullptr;
    };


    struct MeshSceneModule final : public SceneModuleBase
    {
        FE_RTTI("1784843C-5085-4289-AA82-04C480E423EE");

        explicit MeshSceneModule(Scene* scene);
        ~MeshSceneModule() override;

        [[nodiscard]] MeshBatch* CreateBatch(const MeshBatchDesc& desc);
        void DestroyBatch(MeshBatch* batch);
        void SetBatchDrawTags(MeshBatch* batch, DrawTagMask tags);
        void SetBatchMobility(MeshBatch* batch, MeshMobility mobility);

        [[nodiscard]] MeshHandle CreateInstance(const MeshInstanceDesc& desc);
        void DestroyInstance(MeshHandle instance);

        void Update() override;

        //! Concurrent calls require distinct instances. Join callers before structural changes or Update().
        void UpdateTransform(MeshHandle instance, const Matrix3x4& transform);
        void MoveInstance(MeshHandle instance, MeshBatch* batch);
        void UpdateMaterial(MeshHandle handle, const IO::AssetLease<MaterialInstanceAsset>& materialLease);

        void UpdateRenderData(Core::FrameGraph& graph, Core::RingUploader& uploader) override;
        void PrepareRenderView(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard,
                               Core::RingUploader& uploader) override;
        void AddRenderPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard, Core::RingUploader& uploader,
                             const SceneRenderPass& pass) override;

        //! Cull and draw the views of the pass together. The blackboard is the one of the camera view that owns the pass.
        void AddMultiViewRenderPasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard,
                                      Core::RingUploader& uploader, const MeshMultiViewPass& pass);

        // Indexed batch slots; destroyed batches leave null pointers until their slots are reused.
        [[nodiscard]] const festd::vector<MeshBatch*>& GetBatches() const
        {
            return m_batches;
        }

        [[nodiscard]] const festd::vector<MeshGroup*>& GetGroups() const
        {
            return m_meshGroups;
        }

        [[nodiscard]] IO::AssetRead<MeshAsset> FindAsset(DB::Ref<MeshGroupTable> group) const;

        //! Visibility-buffer object identity for this generation-checked instance; zero means absent.
        [[nodiscard]] uint32_t GetVisibilityID(MeshHandle handle) const;

        [[nodiscard]] MeshInstanceTable* GetMeshInstanceTable() const
        {
            return m_meshInstanceTable.Get();
        }

        [[nodiscard]] MeshGroupTable* GetMeshGroupTable() const
        {
            return m_meshGroupTable.Get();
        }

        [[nodiscard]] MeshLodInfoTable* GetMeshLodInfoTable() const
        {
            return m_meshLodInfoTable.Get();
        }

        [[nodiscard]] MaterialInstanceTable* GetMaterialInstanceTable() const
        {
            return m_materialInstanceTable.Get();
        }

        [[nodiscard]] IO::AssetRead<MaterialInstanceAsset> FindMaterial(DB::Ref<MeshGroupTable> group) const;

        [[nodiscard]] uint32_t GetEvaluationWaveLaneCount() const
        {
            return m_evaluationWaveLaneCount;
        }

        //! World bounds where static casters moved, appeared or disappeared before the last Update(), so caches of data
        //! derived from them can invalidate those regions. Bounds before and after a change are both listed.
        [[nodiscard]] festd::span<const Aabb> GetStaticChanges() const
        {
            return m_staticChanges;
        }

        [[nodiscard]] festd::span<const Aabb> GetDynamicBounds() const
        {
            return m_dynamicBounds;
        }

        //! World bounds of the batches drawn by forward transparency, as of the last Update().
        [[nodiscard]] festd::span<const Aabb> GetTransparentBounds() const
        {
            return m_transparentBounds;
        }

    private:
        void DoRelease() override;

        static constexpr uint32_t kCullingStatsReadbackCount = 4;

        using CullingStatValues = festd::array<uint32_t, MeshPass::CullStat::kCount>;

        //! Statistics only feed diagnostics, so each view samples them once per this many frames.
        static constexpr uint32_t kCullingStatsInterval = 8;

        //! Culling state that persists across the frames of one view.
        struct ViewCullingState final
        {
            const View* m_view = nullptr;
            Culling::Stats* m_statsTarget = nullptr;
            uint64_t m_lastFrameIndex = 0;
            Core::StructuredBuffer<uint32_t> m_visibility;
            uint32_t m_visibilityCapacity = 0;
            Core::StructuredBuffer<uint32_t> m_meshletVisibility;
            uint32_t m_meshletVisibilityCapacity = 0;
            Core::StructuredBuffer<uint32_t> m_stats;
            uint64_t m_nextStatsFrameIndex = 0;
            Core::Readback<CullingStatValues, kCullingStatsReadbackCount> m_statsReadback;
        };

        struct InstanceRecord final
        {
            Matrix3x4* m_transform = nullptr;
            Matrix3x4 m_lastRenderedTransform = Matrix3x4::kIdentity;
            bool m_hasMotion = false;
            bool m_transformDirty = false;
            DB::Ref<MeshInstanceTable> m_tableRef = DB::Ref<MeshInstanceTable>::CreateInvalid();
            MeshBatch* m_batch = nullptr;
            MeshGroup* m_group = nullptr;
            MaterialParameterAllocator::Allocation m_parameters;
            Memory::BuddyAllocator::Handle m_meshletVisibility;
            uint32_t m_materialGeneration = 0;
            uint32_t m_generation = 1;
        };

        MeshHandle AllocateHandle(DB::Ref<MeshInstanceTable> sourceIndex, MeshBatch* batch, MeshGroup* group,
                                  MaterialParameterAllocator::Allocation parameters);
        void FreeHandle(MeshHandle handle);
        void EnsureCapacity();
        void DestroyGroup(MeshGroup* group);
        void UpdateGroup(MeshGroup* group);
        void UpdateMaterialTextures(DB::Ref<MaterialInstanceTable> materialRef, const MaterialInstanceAsset& material);
        void ReleaseGroupPipelines(MeshGroup* group);
        MeshPipelineRegistry& UpdatePipelineRegistry(Core::FrameGraph& graph, Core::RingUploader& uploader, Env::Name role);
        [[nodiscard]] Aabb CalculateBatchBounds(const MeshBatch* batch) const;
        void UpdateBatchMembership(MeshBatch* batch);
        [[nodiscard]] uint32_t GetBatchWorkChunkBound(MeshBatch* batch) const;
        void AddStaticChange(const MeshBatch* batch, const Aabb& bounds);
        //! Collect the cull dispatches of the batches that the culling view sees and that have any of the tags.
        void CollectCullDispatches(const Culling::PassData& culling, DrawTagMask tagFilter);
        [[nodiscard]] ConstantsPtr<MeshPass::MeshViewData> CreateMeshViewData(Core::FrameGraph& graph,
                                                                              Core::FrameGraphBlackboard& blackboard,
                                                                              const Culling::PassData& culling) const;
        void CullCollectedDispatches(Core::FrameGraph& graph, Core::RingUploader& uploader,
                                     ConstantsPtr<MeshPass::MeshViewData> view, uint32_t phase,
                                     const MeshCullViewResources& resources, CulledMeshView& culled);
        [[nodiscard]] CulledMeshView CullIndependentView(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard,
                                                         Core::RingUploader& uploader, const SceneRenderPass& pass);
        void AllocateMeshletVisibility(InstanceRecord& record);
        void FreeMeshletVisibility(InstanceRecord& record);
        ViewCullingState& AcquireViewCullingState(Core::FrameGraph& graph, Core::RingUploader& uploader, const View* view,
                                                  Culling::Stats* statsTarget = nullptr);
        void ReleaseUnusedViewCullingStates();
        void ResolveCullingStats(ViewCullingState& state, Culling::Stats* output) const;
        //! Reports zero counters for a frame that culls nothing, once the readbacks of earlier frames are resolved.
        void ResetIdleCullingStats(const ViewCullingState& state, Culling::Stats* output) const;
        void ScheduleCullingStatsReadback(Core::FrameGraph& graph, ViewCullingState& state) const;

        MeshGroup* FindOrCreateMeshGroup(const IO::AssetLease<MeshAsset>& meshAsset,
                                         const IO::AssetLease<MaterialInstanceAsset>& material);

        DB::Ref<MeshInstanceTable> TranslateHandle(MeshHandle handle) const;

        festd::bit_vector m_freeHandles;
        festd::vector<InstanceRecord> m_instances;

        festd::vector<MeshGroup*> m_meshGroups;
        festd::vector<MeshBatch*> m_batches;
        festd::bit_vector m_activeMeshGroups;
        festd::bit_vector m_boundsDirty;
        festd::bit_vector m_membershipDirty;
        festd::vector<uint32_t> m_dirtyBatches;
        festd::vector<Aabb> m_dirtyBatchBounds;
        festd::vector<Aabb> m_pendingStaticChanges;
        festd::vector<Aabb> m_staticChanges;
        festd::vector<Aabb> m_dynamicBounds;
        festd::vector<Aabb> m_transparentBounds;
        festd::vector<MeshPass::CullDispatch> m_cullDispatches[Octree::kMaxTraversalTasks];
        //! The dispatches of every view of the multi-view pass being added.
        festd::vector<MeshPass::CullDispatch> m_multiViewDispatches;
        festd::vector<festd::unique_ptr<ViewCullingState>> m_viewCullingStates;
        Memory::BuddyAllocator m_meshletVisibilityAllocator;

        //! The end of the highest meshlet visibility range allocated so far, in words.
        uint32_t m_meshletVisibilityWordCount = 0;
        uint64_t m_frameIndex = 0;

        Rc<MeshLodInfoTable> m_meshLodInfoTable;
        Rc<MeshGroupTable> m_meshGroupTable;
        Rc<MeshInstanceTable> m_meshInstanceTable;
        Rc<MaterialInstanceTable> m_materialInstanceTable;
        Rc<MaterialTextureTable> m_materialTextureTable;
        Rc<MeshBatchTable> m_batchTable;
        Rc<MeshMemberTable> m_memberTable;
        festd::vector<MeshPipelineRegistry> m_registries;
        uint32_t m_evaluationWaveLaneCount = 32;
        ConstantsPtr<MeshPass::MeshSceneData> m_sceneData;
        uint32_t m_visibilityType = 0;
        uint32_t m_revision = 1;

        Visibility::SurfaceRouting m_evaluationRouting;
        uint32_t m_evaluationRoutingRevision = 0;
        uint32_t m_evaluationPipelineRevision = 0;
        uint32_t m_evaluationGroupRowCount = 0;

        Octree m_octree;
    };
} // namespace FE::Graphics
