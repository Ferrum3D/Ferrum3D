#pragma once
#include <Core/Logging/Trace.h>
#include <Core/Threading/Mutex.h>
#include <Graphics/Core/Common/Device.h>
#include <Graphics/Core/DeviceFactory.h>
#include <Graphics/Core/Fence.h>
#include <Graphics/Core/Vulkan/Base/Config.h>
#include <Graphics/Core/Vulkan/DeviceQueue.h>
#include <Graphics/Core/Vulkan/Sampler.h>
#include <festd/unordered_map.h>
#include <festd/vector.h>

namespace FE::Graphics::Vulkan
{
    struct Device;

    struct QueueFamilyData
    {
        uint32_t m_familyIndex;
        uint32_t m_queueCount;
        Core::DeviceQueueType m_queueType;
        VkCommandPool m_commandPool = VK_NULL_HANDLE;

        QueueFamilyData(const uint32_t idx, const uint32_t count, const Core::DeviceQueueType queueType)
            : m_familyIndex(idx)
            , m_queueCount(count)
            , m_queueType(queueType)
        {
        }
    };


    template<class TFactory>
    struct VulkanObjectCache final
    {
        using Object = typename TFactory::ObjectType;
        using Desc = typename TFactory::ObjectDesc;

        ~VulkanObjectCache()
        {
            FE_Assert(m_objects.empty(), "Must be explicitly shutdown");
        }

        void Init(Device* device)
        {
            m_device = device;
        }

        void Shutdown()
        {
            for (const auto [hash, object] : m_objects)
            {
                TFactory::Destroy(m_device, object);
            }

            m_objects.clear();
            m_device = nullptr;
        }

        Object Get(const Desc& desc)
        {
            const uint64_t hash = desc.GetHash();
            auto it = m_objects.find(hash);
            if (it != m_objects.end())
                return it->second;

            const Object object = TFactory::Create(m_device, desc);
            m_objects.emplace(hash, object);
            return object;
        }

        // TODO: queue objects for disposal if not accessed for a few frames

        Device* m_device = nullptr;
        festd::unordered_dense_map<uint64_t, Object> m_objects;
    };


    struct CommandList;
    struct DeviceFactory;
    struct Fence;
    struct PipelineFactory;

    struct Device final : public Common::Device
    {
        FE_RTTI("7AE4B802-75AF-439E-AA48-BC72761B7B72");

        Device(Core::DeviceFactory* factory);
        ~Device() override;

        void Init(VkPhysicalDevice nativeAdapter);

        [[nodiscard]] VkDevice GetNative() const
        {
            return m_nativeDevice;
        }

        uint32_t FindMemoryType(uint32_t typeBits, VkMemoryPropertyFlags properties) const;

        VkSampler GetSampler(const Core::SamplerState& desc)
        {
            return m_samplerCache.Get(desc);
        }

        VkCommandPool GetCommandPool(const Core::DeviceQueueType queueType) const
        {
            for (const auto& queue : m_queueFamilyIndices)
            {
                if (queue.m_queueType == queueType)
                    return queue.m_commandPool;
            }

            FE_AssertMsg(false, "Couldn't find command pool");
            return m_queueFamilyIndices.front().m_commandPool;
        }

        VkCommandPool GetCommandPool(const uint32_t queueFamilyIndex)
        {
            for (const auto& queue : m_queueFamilyIndices)
            {
                if (queue.m_familyIndex == queueFamilyIndex)
                    return queue.m_commandPool;
            }

            FE_AssertMsg(false, "Couldn't find command pool");
            return m_queueFamilyIndices.front().m_commandPool;
        }

        uint32_t GetQueueFamilyIndex(const Core::DeviceQueueType queueType) const
        {
            for (const auto& queue : m_queueFamilyIndices)
            {
                if (queue.m_queueType == queueType)
                    return queue.m_familyIndex;
            }

            FE_AssertMsg(false, "Couldn't find queue family");
            return kInvalidIndex;
        }

        DeviceFactory* GetDeviceFactory() const
        {
            return m_deviceFactory;
        }

        const VkPhysicalDeviceProperties& GetAdapterProperties() const
        {
            return m_adapterProperties;
        }

        VkPhysicalDevice GetNativeAdapter() const
        {
            return m_nativeAdapter;
        }

        VmaAllocator GetVmaInstance() const
        {
            return m_vmaInstance;
        }


        Rc<Core::AsyncCopyQueue> CreateAsyncCopyQueue() override;
        Rc<Core::SparseTileMapper> CreateSparseTileMapper() override;
        Core::VideoMemoryBudget QueryVideoMemoryBudget() const override;
        bool ConsumeVideoMemoryBudgetChange() override;

        [[nodiscard]] uint32_t GetSparseQueueFamily() const
        {
            return m_sparseQueueFamily;
        }

        [[nodiscard]] bool SupportsSparseTextures() const
        {
            return m_supportsSparseTextures;
        }

        //! Whether presents can signal fences once the presentation engine no longer uses their semaphores.
        [[nodiscard]] bool SupportsPresentFences() const
        {
            return m_supportsPresentFences;
        }

        //! The first queue of a family. Queue objects that use the same family share it, along with its lock.
        [[nodiscard]] Rc<DeviceQueue> GetQueue(uint32_t familyIndex) const;

        Rc<Core::GraphicsQueue> CreateGraphicsQueue() override;
        Rc<Core::Fence> CreateFence(uint64_t initialValue) override;
        Rc<Core::DescriptorManager> CreateDescriptorManager() override;
        Rc<Core::PipelineFactory> CreatePipelineFactory(Core::DescriptorManager* descriptorManager) override;
        Rc<Core::ResourcePool> CreateResourcePool(Core::GraphicsQueue* graphicsQueue,
                                                  Core::AsyncCopyQueue* asyncCopyQueue) override;
        Rc<Core::FrameGraph> CreateFrameGraph(Core::DescriptorManager* descriptorManager, Core::ResourcePool* resourcePool,
                                              Core::GraphicsQueue* commandQueue) override;
        Rc<Core::Viewport> CreateViewport(Core::ResourcePool* resourcePool, Core::GraphicsQueue* graphicsQueue) override;

        Core::ComputeCapabilities GetComputeCapabilities() const override;
        void WaitIdle() override;

        //! @brief Finish the frame, then advance shader hot reload of every pipeline factory.
        void EndFrame() override;

        void RegisterPipelineFactory(PipelineFactory* factory);
        void UnregisterPipelineFactory(PipelineFactory* factory);

        //! @brief Register the fence of a queue whose recorded work retired objects must outlive.
        //!
        //! @param lastUsedValue The fence value of the latest work recorded on the queue.
        //! The queue must be drained before it is unregistered.
        void RegisterQueueTimeline(Fence* fence, const std::atomic<uint64_t>* lastUsedValue);
        void UnregisterQueueTimeline(const Fence* fence);

        //! @brief Destroy a native object once every registered queue completes the work recorded so far.
        void Retire(VkPipeline pipeline);
        void Retire(VkPipelineLayout pipelineLayout);

    private:
        struct QueueTimeline final
        {
            Fence* m_fence = nullptr;
            const std::atomic<uint64_t>* m_lastUsedValue = nullptr;
        };


        struct RetiredObject final
        {
            VkObjectType m_type = VK_OBJECT_TYPE_UNKNOWN;
            uint64_t m_handle = 0;
            festd::inline_vector<Core::FenceSyncPoint, 2> m_syncPoints;
        };

        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        void RetireNative(VkObjectType type, uint64_t handle);
        void CollectRetired(bool force);
        void DestroyRetired(const RetiredObject& object) const;

        void InitializeVideoMemoryBudget();
        void ShutdownVideoMemoryBudget();
        void CreateQueue(uint32_t familyIndex);

        void* m_videoMemoryAdapter = nullptr;
        void* m_videoMemoryBudgetEvent = nullptr;
        uint32_t m_videoMemoryBudgetCookie = 0;
        uint32_t m_sparseQueueFamily = kInvalidIndex;
        bool m_supportsSparseTextures = false;
        bool m_supportsPresentFences = false;
        festd::fixed_vector<Rc<DeviceQueue>, 4> m_queues;

        VkDevice m_nativeDevice = VK_NULL_HANDLE;
        VkPhysicalDevice m_nativeAdapter = VK_NULL_HANDLE;
        VkPhysicalDeviceProperties m_adapterProperties{};
        Core::ComputeCapabilities m_computeCapabilities{};

        VmaAllocator m_vmaInstance = VK_NULL_HANDLE;

        VulkanObjectCache<SamplerFactory> m_samplerCache;

        DeviceFactory* m_deviceFactory = nullptr;
        festd::inline_vector<QueueFamilyData> m_queueFamilyIndices;

        Threading::SpinLock m_pipelineFactoriesLock;
        festd::inline_vector<PipelineFactory*, 2> m_pipelineFactories;

        Threading::SpinLock m_retireLock;
        festd::inline_vector<QueueTimeline, 2> m_queueTimelines;
        festd::vector<RetiredObject> m_retiredObjects;

        void FindQueueFamilies();
    };

    FE_ENABLE_NATIVE_CAST(Device);
} // namespace FE::Graphics::Vulkan
