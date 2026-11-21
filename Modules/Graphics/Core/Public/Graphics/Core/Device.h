#pragma once
#include <Core/Memory/Memory.h>
#include <Graphics/Core/Base.h>

namespace FE::Graphics::Core
{
    struct SparseTileMapper;

    //! The process budget and usage of the local video memory segment group, as reported by the OS.
    struct VideoMemoryBudget final
    {
        uint64_t m_budget = std::numeric_limits<uint64_t>::max();
        uint64_t m_usage = 0;
    };


    struct ComputeCapabilities final
    {
        uint32_t m_waveLaneCount = 0;
        uint32_t m_minWaveLaneCount = 0;
        uint32_t m_maxWaveLaneCount = 0;
        bool m_waveLaneCountControl = false;
    };


    struct Device : public Memory::RefCountedObjectBase
    {
        FE_RTTI("23D426E6-3322-4CB2-9800-DEBA7C3DEAC0");

        [[nodiscard]] virtual ComputeCapabilities GetComputeCapabilities() const = 0;

        //! Queries the OS, so callers cache the result; ConsumeVideoMemoryBudgetChange tells when the budget changed.
        [[nodiscard]] virtual VideoMemoryBudget QueryVideoMemoryBudget() const = 0;

        //! Returns true once after each OS notification that the video memory budget changed.
        virtual bool ConsumeVideoMemoryBudgetChange() = 0;

        virtual void WaitIdle() = 0;
        virtual void EndFrame() = 0;

        virtual Rc<GraphicsQueue> CreateGraphicsQueue() = 0;
        virtual Rc<AsyncCopyQueue> CreateAsyncCopyQueue() = 0;
        //! Returns null when the device cannot bind partially resident textures.
        virtual Rc<SparseTileMapper> CreateSparseTileMapper() = 0;
        virtual Rc<Fence> CreateFence(uint64_t initialValue) = 0;
        virtual Rc<DescriptorManager> CreateDescriptorManager() = 0;
        virtual Rc<ResourcePool> CreateResourcePool(GraphicsQueue* graphicsQueue, AsyncCopyQueue* asyncCopyQueue) = 0;
        virtual Rc<FrameGraph> CreateFrameGraph(DescriptorManager* descriptorManager, ResourcePool* resourcePool,
                                                GraphicsQueue* commandQueue) = 0;
        virtual Rc<Viewport> CreateViewport(ResourcePool* resourcePool, GraphicsQueue* graphicsQueue) = 0;
        virtual Rc<PipelineFactory> CreatePipelineFactory(DescriptorManager* descriptorManager) = 0;

    private:
        friend Resource;

        virtual uint32_t RegisterResource(Resource* resource) = 0;
        virtual void UnregisterResource(uint32_t id, Resource* resource) = 0;
    };
} // namespace FE::Graphics::Core
