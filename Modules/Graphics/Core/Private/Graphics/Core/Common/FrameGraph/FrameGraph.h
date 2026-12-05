#pragma once
#include <Core/Containers/SegmentedVector.h>
#include <Graphics/Core/Barrier.h>
#include <Graphics/Core/Common/FrameGraph/ConstantAllocator.h>
#include <Graphics/Core/Common/ResourceBarrierBatcher.h>
#include <Graphics/Core/DescriptorManager.h>
#include <Graphics/Core/FrameGraph/FrameGraph.h>
#include <Graphics/Core/FrameGraph/FrameGraphPass.h>
#include <festd/unordered_map.h>

namespace FE::Graphics::Common
{
    namespace InternalPassDesc
    {
        struct CopyBufferToBuffer final
        {
            Core::PassBufferAccess m_destination;
            Core::PassBufferAccess m_source;

            FE_RTTI_Reflect("BBA1B6AA-ADD5-4970-8AD0-B4121D8FC577");
        };


        struct CopyTextureToBuffer final
        {
            Core::PassBufferAccess m_destination;
            Core::PassTextureAccess m_source;

            FE_RTTI_Reflect("6D7BB46F-5869-407C-B735-73DEAFF1AEE9");
        };
    } // namespace InternalPassDesc


    enum class PassStateFlags
    {
        kNone = 0,
        kPushConstants = 1 << 0,
        kColorTarget = 1 << 1,
        kDepthTarget = 1 << 2,
        kViewport = 1 << 3,
        kScissor = 1 << 4,
        kGraphicsPipeline = 1 << 5,
        kComputePipeline = 1 << 6,
        kIndirectArgs = 1 << 7,
        kRenderTargets = 1 << 8,
    };

    FE_ENUM_OPERATORS(PassStateFlags);


    struct FrameGraph : public Core::FrameGraph
    {
        FE_RTTI("39F873DC-8F3D-4821-BA66-92FCD380B69A");

        void CompileAndExecute() override;
        void BeginScope(festd::string_view name) override;
        void EndScope() override;

        TextureSRVDescriptor GetSRV(Core::TextureView texture) override;
        TextureUAVDescriptor GetUAV(Core::TextureView texture) override;
        BufferSRVDescriptor GetSRV(Core::BufferView buffer) override;
        BufferUAVDescriptor GetUAV(Core::BufferView buffer) override;
        SamplerDescriptor GetSampler(Core::SamplerState sampler) override;

        void AddCopyPass(const Core::BufferView& destination, const Core::BufferView& source) override;
        void AddCopyPass(const Core::BufferView& destination, const Core::TextureView& source) override;
        void AddUploadCopy(const Core::BufferView& destination, const Core::BufferView& source,
                           Core::UploadReaders readers) override;

    protected:
        struct TextureAccess final
        {
            uint32_t m_localResourceIndex = kInvalidIndex;
            Core::BarrierSyncFlags m_syncFlags = Core::BarrierSyncFlags::kNone;
            Core::BarrierAccessFlags m_accessFlags = Core::BarrierAccessFlags::kNone;
            Core::BarrierLayout m_layout = Core::BarrierLayout::kUndefined;
            Core::TextureSubresource m_subresource = Core::TextureSubresource::kInvalid;
        };

        struct BufferAccess final
        {
            uint32_t m_localResourceIndex = kInvalidIndex;
            Core::BarrierSyncFlags m_syncFlags = Core::BarrierSyncFlags::kNone;
            Core::BarrierAccessFlags m_accessFlags = Core::BarrierAccessFlags::kNone;
        };

        struct PassNode final
        {
            explicit PassNode(std::pmr::memory_resource* allocator);

            Env::Name m_name;
            uint32_t m_passIndex = kInvalidIndex;

            void* m_functor = nullptr;
            void (*m_execute)(void* functor, Core::FrameGraphContext& context) = nullptr;
            void (*m_destroy)(void* functor, void* userPassDesc) = nullptr;

            Rtti::TypeID m_userPassDescTypeID = Rtti::TypeID::kNull;
            void* m_userPassDescPtr = nullptr;
            Core::BasePassDescToken m_basePassDescToken;

            festd::pmr::vector<Core::TextureBarrierDesc> m_textureOwnershipTransferBarriers;
            festd::pmr::vector<Core::BufferBarrierDesc> m_bufferOwnershipTransferBarriers;
            festd::pmr::vector<Core::TextureBarrierDesc> m_texturePostOwnershipBarriers;
            festd::pmr::vector<Core::FenceSyncPoint> m_ownershipTransferWaits;

            ResourceBarrierBatcher m_barrierBatcher;

            festd::pmr::inline_vector<TextureAccess, 4> m_accessedTextures;
            festd::pmr::inline_vector<BufferAccess, 4> m_accessedBuffers;

            PassStateFlags m_specifiedStatesMask = PassStateFlags::kNone;

            Rc<Core::PipelineBase> m_pipeline;

            festd::span<const std::byte> m_pushConstants;

            festd::fixed_vector<uint32_t, Core::Limits::Pipeline::kMaxColorAttachments> m_colorTargetAccessIndices;
            uint32_t m_depthTargetAccessIndex = kInvalidIndex;
            Core::BufferView m_indirectArgs = Core::BufferView::kInvalid;

            RectF m_viewport{ kForceInit };
            RectInt m_scissor{ kForceInit };
        };

        struct ScopeEvent final
        {
            Env::Name m_name;
            uint32_t m_passIndex;
            bool m_isBegin;
        };


        struct PassResourceAccess final
        {
            uint32_t m_passIndex = kInvalidIndex;
            uint32_t m_accessIndex = kInvalidIndex;
        };

        struct ResourceNode final
        {
            explicit ResourceNode(std::pmr::memory_resource* allocator);

            Rc<Core::Resource> m_resource;
            festd::pmr::inline_vector<PassResourceAccess, 4> m_accesses;

            uint32_t m_previousBarrierPassIndex = kInvalidIndex;
            Core::BarrierAccessFlags m_bindFlags = Core::BarrierAccessFlags::kNone;
            bool m_isOwnedByGraph = false;
            //! Batched uploads to the buffer are read by shaders through its device address.
            bool m_isUploadReadThroughDeviceAddress = false;
        };

        FrameGraph(Core::Device* device, Core::DescriptorManager* descriptorManager, Core::ResourcePool* resourcePool);

        void AddPassInternal(const PassNodeDesc& desc) override;
        [[nodiscard]] AnyConstantsPtr CreateConstantsInternal(const Rtti::Type& type, const void* data, uint32_t count) override;

        virtual void PrepareExecuteInternal() = 0;
        virtual void FinishExecuteInternal() = 0;
        virtual void BeginMarkerInternal(Env::Name name) = 0;
        virtual void ExecutePassBarriersInternal(PassNode& pass) = 0;
        virtual void EndMarkerInternal() = 0;

        //! A resource access that a descriptor in constants or push constants declares.
        struct DescriptorAccess final
        {
            enum class Kind : uint32_t
            {
                kNone,
                kTextureSRV,
                kTextureUAV,
                kBufferSRV,
                kBufferUAV,
            };

            Kind m_kind = Kind::kNone;
            uint32_t m_descriptor = kInvalidIndex;
        };

        void RegisterDescriptorAccess(PassNode& pass, DescriptorAccess access, Core::BarrierSyncFlags shaderSyncFlags);
        void RegisterConstantsAccesses(PassNode& pass, AnyConstantsPtr constants, Core::BarrierSyncFlags shaderSyncFlags);
        void ParsePassPushConstants(PassNode& pass, const Rtti::Type& type, const void* data);
        void SetPassPushConstants(PassNode& pass, const Rtti::Type& type, const void* data);
        void SetPassIndirectArgs(PassNode& pass, Core::BufferView arguments);
        void PrepareComputePass(PassNode& pass, const PassNodeDesc& desc);
        void PreparePassCompileInfo(PassNode& pass);
        void AccumulateBindFlags(ResourceNode& resource);
        void CompilePassBarriers(PassNode& pass);

        void Compile();
        void Execute();

        uint32_t RegisterResource(Core::Resource* resource, PassNode& pass, const TextureAccess& access);
        uint32_t RegisterResource(Core::Resource* resource, PassNode& pass, const BufferAccess& access);

        //! The first two passes of every graph: batched upload copies and the barriers to their first readers.
        static constexpr uint32_t kUploadPassIndex = 0;
        static constexpr uint32_t kUploadReadPassIndex = 1;

        struct UploadCopy final
        {
            Core::BufferView m_destination;
            Core::BufferView m_source;
        };

        void EnsureUploadPasses();
        [[nodiscard]] bool CanBatchUploadCopy(const Core::BufferView& destination) const;
        void AddUploadReadAccesses();
        static void ExecuteUploadCopies(void* functor, Core::FrameGraphContext& context);

        festd::vector<UploadCopy> m_uploadCopies;

        ConstantAllocator m_constantAllocator;

        //! Descriptors of each constants allocation of this frame that holds any, including those of nested constants.
        festd::unordered_dense_map<uint64_t, festd::span<const DescriptorAccess>> m_constantsAccesses;

        struct TextureViewKey final
        {
            uint32_t m_resourceID;
            Core::TextureSubresource m_subresource;
            Core::DescriptorType m_type;
            FE_DECLARE_POD_HASH(TextureViewKey);
        };


        struct BufferViewKey final
        {
            uint32_t m_resourceID;
            Core::BufferSlice m_slice;
            Core::DescriptorType m_type;
            FE_DECLARE_POD_HASH(BufferViewKey);
        };

        uint32_t ReserveDescriptor(Core::TextureView texture, Core::DescriptorType type);
        uint32_t ReserveDescriptor(Core::BufferView buffer, Core::DescriptorType type);
        const Core::ResourceDescriptorInfo& GetResourceInfo(uint32_t descriptorIndex, Core::DescriptorType type) const;

        festd::unordered_dense_map<TextureViewKey, uint32_t, TextureViewKey::Hash, TextureViewKey::Eq> m_textureViews;
        festd::unordered_dense_map<BufferViewKey, uint32_t, BufferViewKey::Hash, BufferViewKey::Eq> m_bufferViews;
        festd::vector<Core::ResourceDescriptorInfo> m_descriptorViews;

        Rc<Core::FrameGraphContext> m_currentContext;
        SegmentedVector<PassNode> m_passes;
        festd::pmr::vector<ScopeEvent> m_scopeEvents;
        uint32_t m_scopeDepth = 0;
        SegmentedVector<ResourceNode> m_resources;
        festd::segmented_unordered_dense_map<uint32_t, uint32_t> m_resourceIndexMap;
    };
} // namespace FE::Graphics::Common
