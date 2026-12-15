#include <Core/Logging/Trace.h>
#include <Graphics/Core/ShaderCompilerDXC.h>
#include <Graphics/Core/Vulkan/Base/BaseTypes.h>
#include <Graphics/Core/Vulkan/Device.h>
#include <Graphics/Core/Vulkan/Format.h>
#include <festd/vector.h>
#include <mutex>

#include <Graphics/Core/Vulkan/AsyncCopyQueue.h>
#include <Graphics/Core/Vulkan/DescriptorManager.h>
#include <Graphics/Core/Vulkan/DeviceFactory.h>
#include <Graphics/Core/Vulkan/Fence.h>
#include <Graphics/Core/Vulkan/FrameGraph/FrameGraph.h>
#include <Graphics/Core/Vulkan/GraphicsQueue.h>
#include <Graphics/Core/Vulkan/PipelineFactory.h>
#include <Graphics/Core/Vulkan/ResourcePool.h>
#include <Graphics/Core/Vulkan/SparseTileMapper.h>
#include <Graphics/Core/Vulkan/Viewport.h>

namespace FE::Graphics::Vulkan
{
    constexpr auto kRequiredDeviceExtensions = std::array{ VK_KHR_SWAPCHAIN_EXTENSION_NAME,
                                                           VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME,
                                                           VK_EXT_MUTABLE_DESCRIPTOR_TYPE_EXTENSION_NAME,
                                                           VK_EXT_MESH_SHADER_EXTENSION_NAME,
                                                           VK_KHR_SPIRV_1_4_EXTENSION_NAME,
                                                           VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME,
                                                           VK_EXT_SCALAR_BLOCK_LAYOUT_EXTENSION_NAME };


    void Device::FindQueueFamilies()
    {
        FE_PROFILER_ZONE();

        const auto hasQueueFamily = [this](const Core::DeviceQueueType queueType) {
            return std::any_of(m_queueFamilyIndices.begin(), m_queueFamilyIndices.end(), [=](const QueueFamilyData& data) {
                return data.m_queueType == queueType;
            });
        };

        uint32_t familyCount;
        vkGetPhysicalDeviceQueueFamilyProperties(m_nativeAdapter, &familyCount, nullptr);

        festd::inline_vector<VkQueueFamilyProperties> families(familyCount, VkQueueFamilyProperties{});
        vkGetPhysicalDeviceQueueFamilyProperties(m_nativeAdapter, &familyCount, families.data());

        const auto isDedicatedQueue = [&families](const uint32_t familyIndex) {
            return (families[familyIndex].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) == 0;
        };

        for (uint32_t i = 0; i < families.size(); ++i)
        {
            const uint32_t kGraphics = VK_QUEUE_TRANSFER_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT;
            const uint32_t kCompute = VK_QUEUE_TRANSFER_BIT | VK_QUEUE_COMPUTE_BIT;
            const uint32_t kCopy = VK_QUEUE_TRANSFER_BIT;

            // A sparse queue without graphics and compute work binds tiles without delaying frames.
            if ((families[i].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) != 0)
            {
                const bool hasSparseQueue = m_sparseQueueFamily != kInvalidIndex;
                if (!hasSparseQueue || (isDedicatedQueue(i) && !isDedicatedQueue(m_sparseQueueFamily)))
                    m_sparseQueueFamily = i;
            }

            const uint32_t idx = i;
            if ((families[i].queueFlags & kGraphics) == kGraphics && !hasQueueFamily(Core::DeviceQueueType::kGraphics))
            {
                m_queueFamilyIndices.push_back(QueueFamilyData(idx, families[i].queueCount, Core::DeviceQueueType::kGraphics));
            }
            else if ((families[i].queueFlags & kCompute) == kCompute && !hasQueueFamily(Core::DeviceQueueType::kCompute))
            {
                m_queueFamilyIndices.push_back(QueueFamilyData(idx, families[i].queueCount, Core::DeviceQueueType::kCompute));
            }
            else if ((families[i].queueFlags & kCopy) == kCopy && !hasQueueFamily(Core::DeviceQueueType::kTransfer))
            {
                m_queueFamilyIndices.push_back(QueueFamilyData(idx, families[i].queueCount, Core::DeviceQueueType::kTransfer));
            }
        }
    }


    uint32_t Device::FindMemoryType(const uint32_t typeBits, const VkMemoryPropertyFlags properties) const
    {
        FE_PROFILER_ZONE();

        VkPhysicalDeviceMemoryProperties memProperties;
        vkGetPhysicalDeviceMemoryProperties(m_nativeAdapter, &memProperties);

        for (uint32_t i = 0; i < memProperties.memoryTypeCount; ++i)
        {
            if ((typeBits & (1 << i)) && (memProperties.memoryTypes[i].propertyFlags & properties) == properties)
            {
                return i;
            }
        }

        FE_Assert(false, "Memory type not found");
        return kInvalidIndex;
    }


    Device::Device(Core::DeviceFactory* factory)
        : m_deviceFactory(ImplCast(factory))
    {
    }


    void Device::Init(VkPhysicalDevice nativeAdapter)
    {
        FE_PROFILER_ZONE();

        FE_Assert(m_nativeAdapter == VK_NULL_HANDLE);
        FE_Assert(m_nativeDevice == VK_NULL_HANDLE);

        m_nativeAdapter = nativeAdapter;

        VkPhysicalDeviceSubgroupSizeControlProperties sizeProperties{};
        sizeProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES;
        VkPhysicalDeviceSubgroupProperties subgroupProperties{};
        subgroupProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
        subgroupProperties.pNext = &sizeProperties;
        VkPhysicalDeviceProperties2 properties{};
        properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties.pNext = &subgroupProperties;
        vkGetPhysicalDeviceProperties2(nativeAdapter, &properties);
        m_adapterProperties = properties.properties;

        VkPhysicalDeviceVulkan13Features supported13{};
        supported13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        VkPhysicalDeviceVulkan12Features supported12{};
        supported12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        supported12.pNext = &supported13;
        VkPhysicalDeviceFeatures2 supportedFeatures{};
        supportedFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        supportedFeatures.pNext = &supported12;
        vkGetPhysicalDeviceFeatures2(nativeAdapter, &supportedFeatures);

        const bool computeSubgroups = (subgroupProperties.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0;
        m_computeCapabilities.m_waveLaneCount = computeSubgroups ? subgroupProperties.subgroupSize : 0;
        m_computeCapabilities.m_minWaveLaneCount = sizeProperties.minSubgroupSize;
        m_computeCapabilities.m_maxWaveLaneCount = sizeProperties.maxSubgroupSize;
        m_computeCapabilities.m_waveLaneCountControl =
            supported13.subgroupSizeControl && (sizeProperties.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0;
        Logger::LogInfo("Creating Vulkan Device on GPU: {}...", m_adapterProperties.deviceName);

        FindQueueFamilies();
        const VkPhysicalDeviceFeatures& features = supportedFeatures.features;
        const bool hasSparseFeatures = features.sparseBinding && features.sparseResidencyImage2D;
        m_supportsSparseTextures = hasSparseFeatures && m_sparseQueueFamily != kInvalidIndex;
        InitializeVideoMemoryBudget();

        uint32_t availableExtCount;
        vkEnumerateDeviceExtensionProperties(m_nativeAdapter, nullptr, &availableExtCount, nullptr);
        festd::inline_vector<VkExtensionProperties> availableExt(availableExtCount, VkExtensionProperties{});
        vkEnumerateDeviceExtensionProperties(m_nativeAdapter, nullptr, &availableExtCount, availableExt.data());
        for (const char* extension : kRequiredDeviceExtensions)
        {
            const bool found = std::any_of(availableExt.begin(), availableExt.end(), [&](const VkExtensionProperties& props) {
                return festd::string_view(extension) == props.extensionName;
            });
            FE_AssertMsg(found, "Vulkan device extension {} was not found", festd::string_view(extension));
        }

        festd::inline_vector<const char*> enabledExtensions;
        for (const char* extension : kRequiredDeviceExtensions)
            enabledExtensions.push_back(extension);

        VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT swapchainMaintenanceFeatures{};
        swapchainMaintenanceFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT;
        const char* swapchainMaintenance = m_deviceFactory->GetSwapchainMaintenanceExtension();
        const bool hasSwapchainMaintenance = swapchainMaintenance != nullptr
            && std::any_of(availableExt.begin(), availableExt.end(), [swapchainMaintenance](const VkExtensionProperties& props) {
                                                 return festd::string_view(swapchainMaintenance) == props.extensionName;
                                             });

        if (hasSwapchainMaintenance)
        {
            VkPhysicalDeviceFeatures2 query{};
            query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            query.pNext = &swapchainMaintenanceFeatures;
            vkGetPhysicalDeviceFeatures2(nativeAdapter, &query);
            m_supportsPresentFences = swapchainMaintenanceFeatures.swapchainMaintenance1;
        }

        if (m_supportsPresentFences)
            enabledExtensions.push_back(swapchainMaintenance);

        Logger::LogInfo("Present fences: {}", m_supportsPresentFences ? swapchainMaintenance : "off");

        constexpr float queuePriority = 1.0f;
        festd::inline_vector<VkDeviceQueueCreateInfo> queuesCI{};
        for (auto& queue : m_queueFamilyIndices)
        {
            auto& queueCI = queuesCI.emplace_back();
            queueCI.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            queueCI.queueFamilyIndex = queue.m_familyIndex;
            queueCI.queueCount = 1;
            queueCI.pQueuePriorities = &queuePriority;
        }

        if (m_supportsSparseTextures
            && std::none_of(queuesCI.begin(), queuesCI.end(), [this](const VkDeviceQueueCreateInfo& queue) {
                   return queue.queueFamilyIndex == m_sparseQueueFamily;
               }))
        {
            queuesCI.push_back({ .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                 .queueFamilyIndex = m_sparseQueueFamily,
                                 .queueCount = 1,
                                 .pQueuePriorities = &queuePriority });
        }

        VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR computeShaderDerivativesFeatures{};
        computeShaderDerivativesFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR;
        computeShaderDerivativesFeatures.pNext = m_supportsPresentFences ? &swapchainMaintenanceFeatures : nullptr;
        computeShaderDerivativesFeatures.computeDerivativeGroupLinear = true;
        computeShaderDerivativesFeatures.computeDerivativeGroupQuads = true;

        VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR barycentricFeatures{};
        barycentricFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR;
        barycentricFeatures.pNext = &computeShaderDerivativesFeatures;
        barycentricFeatures.fragmentShaderBarycentric = true;

        VkPhysicalDeviceMeshShaderFeaturesEXT meshShaderFeatures{};
        meshShaderFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT;
        meshShaderFeatures.pNext = &barycentricFeatures;
        meshShaderFeatures.meshShader = true;
        meshShaderFeatures.taskShader = true;

        VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT mutableDescriptorTypeFeatures{};
        mutableDescriptorTypeFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MUTABLE_DESCRIPTOR_TYPE_FEATURES_EXT;
        mutableDescriptorTypeFeatures.pNext = &meshShaderFeatures;
        mutableDescriptorTypeFeatures.mutableDescriptorType = true;

        VkPhysicalDeviceVulkan13Features deviceFeatures13{};
        deviceFeatures13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        deviceFeatures13.pNext = &mutableDescriptorTypeFeatures;
        deviceFeatures13.synchronization2 = true;
        deviceFeatures13.dynamicRendering = true;
        // DXC lowers discard to OpDemoteToHelperInvocation, used by alpha tested pixel shaders.
        deviceFeatures13.shaderDemoteToHelperInvocation = true;
        deviceFeatures13.subgroupSizeControl = supported13.subgroupSizeControl;

        VkPhysicalDeviceVulkan12Features deviceFeatures12{};
        deviceFeatures12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        deviceFeatures12.pNext = &deviceFeatures13;
        deviceFeatures12.timelineSemaphore = true;
#if defined(TRACY_ENABLE)
        deviceFeatures12.hostQueryReset = supported12.hostQueryReset;
#endif
        deviceFeatures12.scalarBlockLayout = true;
        deviceFeatures12.descriptorIndexing = true;
        deviceFeatures12.runtimeDescriptorArray = true;
        deviceFeatures12.descriptorBindingPartiallyBound = true;
        deviceFeatures12.descriptorBindingVariableDescriptorCount = true;
        deviceFeatures12.descriptorBindingSampledImageUpdateAfterBind = true;
        deviceFeatures12.descriptorBindingStorageImageUpdateAfterBind = true;
        deviceFeatures12.descriptorBindingStorageBufferUpdateAfterBind = true;
        deviceFeatures12.descriptorBindingUniformTexelBufferUpdateAfterBind = true;
        deviceFeatures12.descriptorBindingStorageTexelBufferUpdateAfterBind = true;
        deviceFeatures12.bufferDeviceAddress = true;

        deviceFeatures12.shaderSampledImageArrayNonUniformIndexing = true;
        deviceFeatures12.shaderStorageBufferArrayNonUniformIndexing = true;
        deviceFeatures12.shaderStorageImageArrayNonUniformIndexing = true;
        deviceFeatures12.shaderUniformTexelBufferArrayNonUniformIndexing = true;
        deviceFeatures12.shaderStorageTexelBufferArrayNonUniformIndexing = true;

        VkPhysicalDeviceFeatures2 deviceFeatures2{};
        deviceFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        deviceFeatures2.pNext = &deviceFeatures12;

        VkPhysicalDeviceFeatures& deviceFeatures = deviceFeatures2.features;
        deviceFeatures.geometryShader = true;
        deviceFeatures.tessellationShader = true;
        deviceFeatures.samplerAnisotropy = true;
        deviceFeatures.sampleRateShading = true;
        deviceFeatures.independentBlend = true;
        deviceFeatures.shaderImageGatherExtended = true;
        deviceFeatures.shaderInt64 = true;
        deviceFeatures.fragmentStoresAndAtomics = true;
        deviceFeatures.sparseBinding = m_supportsSparseTextures;
        deviceFeatures.sparseResidencyImage2D = m_supportsSparseTextures;
        deviceFeatures.shaderResourceMinLod = true;
        deviceFeatures.shaderStorageImageExtendedFormats = supportedFeatures.features.shaderStorageImageExtendedFormats;
        deviceFeatures.shaderStorageImageReadWithoutFormat = supportedFeatures.features.shaderStorageImageReadWithoutFormat;
        deviceFeatures.shaderStorageImageWriteWithoutFormat = supportedFeatures.features.shaderStorageImageWriteWithoutFormat;

        VkDeviceCreateInfo deviceCI{};
        deviceCI.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        deviceCI.pNext = &deviceFeatures2;
        deviceCI.queueCreateInfoCount = queuesCI.size();
        deviceCI.pQueueCreateInfos = queuesCI.data();
        deviceCI.enabledExtensionCount = enabledExtensions.size();
        deviceCI.ppEnabledExtensionNames = enabledExtensions.data();

        VerifyVk(vkCreateDevice(m_nativeAdapter, &deviceCI, VK_NULL_HANDLE, &m_nativeDevice));
        volkLoadDevice(m_nativeDevice);

        for (const VkDeviceQueueCreateInfo& queueCI : queuesCI)
            CreateQueue(queueCI.queueFamilyIndex);

        for (auto& queueFamilyData : m_queueFamilyIndices)
        {
            VkCommandPoolCreateInfo poolCI{};
            poolCI.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            poolCI.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            poolCI.queueFamilyIndex = queueFamilyData.m_familyIndex;
            vkCreateCommandPool(m_nativeDevice, &poolCI, VK_NULL_HANDLE, &queueFamilyData.m_commandPool);
        }

        VmaAllocatorCreateInfo createInfo = {};
        createInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
        createInfo.device = m_nativeDevice;
        createInfo.physicalDevice = m_nativeAdapter;
        createInfo.instance = NativeCast(m_deviceFactory);
        createInfo.vulkanApiVersion = VK_API_VERSION_1_3;
        VerifyVk(vmaCreateAllocator(&createInfo, &m_vmaInstance));

        m_samplerCache.Init(this);
    }


    Core::ComputeCapabilities Device::GetComputeCapabilities() const
    {
        return m_computeCapabilities;
    }


    Rc<Core::AsyncCopyQueue> Device::CreateAsyncCopyQueue()
    {
        return Memory::DefaultNew<AsyncCopyQueue>(this);
    }


    Rc<Core::GraphicsQueue> Device::CreateGraphicsQueue()
    {
        return Memory::DefaultNew<GraphicsQueue>(this);
    }


    Rc<Core::Fence> Device::CreateFence(const uint64_t initialValue)
    {
        return Fence::Create(this, "Fence", initialValue);
    }


    Rc<Core::DescriptorManager> Device::CreateDescriptorManager()
    {
        return Memory::DefaultNew<DescriptorManager>(this);
    }


    Rc<Core::PipelineFactory> Device::CreatePipelineFactory(Core::DescriptorManager* descriptorManager)
    {
        return Memory::DefaultNew<PipelineFactory>(this, descriptorManager);
    }


    void Device::EndFrame()
    {
        FE_PROFILER_ZONE();

        {
            std::lock_guard lock{ m_pipelineFactoriesLock };
            for (PipelineFactory* factory : m_pipelineFactories)
                factory->UpdateShaderHotReload();
        }

        CollectRetired(false);
    }


    void Device::RegisterPipelineFactory(PipelineFactory* factory)
    {
        std::lock_guard lock{ m_pipelineFactoriesLock };
        m_pipelineFactories.push_back(factory);
    }


    void Device::UnregisterPipelineFactory(PipelineFactory* factory)
    {
        std::lock_guard lock{ m_pipelineFactoriesLock };

        const uint32_t index = festd::find_index(festd::span{ m_pipelineFactories.data(), m_pipelineFactories.size() }, factory);
        FE_Assert(index != kInvalidIndex);
        m_pipelineFactories.erase(m_pipelineFactories.begin() + index);
    }


    void Device::RegisterQueueTimeline(Fence* fence, const std::atomic<uint64_t>* lastUsedValue)
    {
        FE_Assert(fence && lastUsedValue);

        std::lock_guard lock{ m_retireLock };
        m_queueTimelines.push_back({ fence, lastUsedValue });
    }


    void Device::UnregisterQueueTimeline(const Fence* fence)
    {
        std::lock_guard lock{ m_retireLock };

        const uint32_t index = festd::find_index_if(m_queueTimelines, [fence](const QueueTimeline& timeline) {
            return timeline.m_fence == fence;
        });

        FE_Assert(index != kInvalidIndex);
        m_queueTimelines.erase(m_queueTimelines.begin() + index);
    }


    void Device::Retire(const VkPipeline pipeline)
    {
        RetireNative(VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<uint64_t>(pipeline));
    }


    void Device::Retire(const VkPipelineLayout pipelineLayout)
    {
        RetireNative(VK_OBJECT_TYPE_PIPELINE_LAYOUT, reinterpret_cast<uint64_t>(pipelineLayout));
    }


    void Device::RetireNative(const VkObjectType type, const uint64_t handle)
    {
        if (handle == 0)
            return;

        std::lock_guard lock{ m_retireLock };

        RetiredObject& object = m_retiredObjects.push_back();
        object.m_type = type;
        object.m_handle = handle;
        for (const QueueTimeline& timeline : m_queueTimelines)
            object.m_syncPoints.push_back({ timeline.m_fence, timeline.m_lastUsedValue->load(std::memory_order_acquire) });
    }


    void Device::CollectRetired(const bool force)
    {
        FE_PROFILER_ZONE();

        std::lock_guard lock{ m_retireLock };
        if (m_retiredObjects.empty())
            return;

        // Query each registered fence once; fences of unregistered queues were drained and are queried directly.
        festd::inline_vector<uint64_t, 3> completedValues;
        for (const QueueTimeline& timeline : m_queueTimelines)
            completedValues.push_back(force ? Constants::kMaxU64 : timeline.m_fence->GetCompletedValue());

        const auto isComplete = [&](const Core::FenceSyncPoint& syncPoint) {
            const uint32_t timelineIndex = festd::find_index_if(m_queueTimelines, [&syncPoint](const QueueTimeline& timeline) {
                return timeline.m_fence == syncPoint.m_fence.Get();
            });

            if (timelineIndex == kInvalidIndex)
                return force || syncPoint.IsReady();

            return completedValues[timelineIndex] >= syncPoint.m_value;
        };

        const auto destroyIfComplete = [&](const RetiredObject& object) {
            if (!std::all_of(object.m_syncPoints.begin(), object.m_syncPoints.end(), isComplete))
                return false;

            DestroyRetired(object);
            return true;
        };

        m_retiredObjects.erase(eastl::remove_if(m_retiredObjects.begin(), m_retiredObjects.end(), destroyIfComplete),
                               m_retiredObjects.end());
    }


    void Device::DestroyRetired(const RetiredObject& object) const
    {
        switch (object.m_type)
        {
        case VK_OBJECT_TYPE_PIPELINE:
            vkDestroyPipeline(m_nativeDevice, reinterpret_cast<VkPipeline>(object.m_handle), nullptr);
            break;
        case VK_OBJECT_TYPE_PIPELINE_LAYOUT:
            vkDestroyPipelineLayout(m_nativeDevice, reinterpret_cast<VkPipelineLayout>(object.m_handle), nullptr);
            break;
        default:
            FE_DebugBreak();
            break;
        }
    }


    Rc<Core::ResourcePool> Device::CreateResourcePool(Core::GraphicsQueue* graphicsQueue, Core::AsyncCopyQueue* asyncCopyQueue)
    {
        return Memory::DefaultNew<ResourcePool>(this, graphicsQueue, asyncCopyQueue);
    }


    Rc<Core::FrameGraph> Device::CreateFrameGraph(Core::DescriptorManager* descriptorManager, Core::ResourcePool* resourcePool,
                                                  Core::GraphicsQueue* commandQueue)
    {
        return Memory::DefaultNew<FrameGraph>(this, descriptorManager, resourcePool, commandQueue);
    }


    Rc<Core::Viewport> Device::CreateViewport(Core::ResourcePool* resourcePool, Core::GraphicsQueue* graphicsQueue)
    {
        return Memory::DefaultNew<Viewport>(this, resourcePool, graphicsQueue);
    }


    Rc<Core::SparseTileMapper> Device::CreateSparseTileMapper()
    {
        if (!m_supportsSparseTextures)
            return {};

        return Memory::DefaultNew<SparseTileMapper>(this);
    }


#if !FE_PLATFORM_WINDOWS
    void Device::InitializeVideoMemoryBudget() {}


    void Device::ShutdownVideoMemoryBudget() {}


    Core::VideoMemoryBudget Device::QueryVideoMemoryBudget() const
    {
        return {};
    }


    bool Device::ConsumeVideoMemoryBudgetChange()
    {
        return false;
    }
#endif


    void Device::CreateQueue(const uint32_t familyIndex)
    {
        if (GetQueue(familyIndex))
            return;

        VkQueue queue = VK_NULL_HANDLE;
        vkGetDeviceQueue(m_nativeDevice, familyIndex, 0, &queue);
        m_queues.push_back(Rc<DeviceQueue>(Memory::DefaultNew<DeviceQueue>(queue, familyIndex)));
    }


    Rc<DeviceQueue> Device::GetQueue(const uint32_t familyIndex) const
    {
        for (const Rc<DeviceQueue>& queue : m_queues)
        {
            if (queue->GetFamilyIndex() == familyIndex)
                return queue;
        }

        return nullptr;
    }


    void Device::WaitIdle()
    {
        FE_PROFILER_ZONE();

        // vkDeviceWaitIdle synchronizes every queue of the device; locks are always taken in the same order.
        for (const Rc<DeviceQueue>& queue : m_queues)
            queue->m_mutex.lock();

        VerifyVk(vkDeviceWaitIdle(m_nativeDevice));
        for (uint32_t index = m_queues.size(); index > 0; --index)
            m_queues[index - 1]->m_mutex.unlock();

        CollectRetired(true);
    }


    Device::~Device()
    {
        FE_Assert(m_queueTimelines.empty(), "Queues must be destroyed before the device");

        vkDeviceWaitIdle(m_nativeDevice);
        CollectRetired(true);

        ShutdownVideoMemoryBudget();
        m_samplerCache.Shutdown();

        for (const auto& family : m_queueFamilyIndices)
            vkDestroyCommandPool(m_nativeDevice, family.m_commandPool, VK_NULL_HANDLE);

        m_queueFamilyIndices.clear();
        m_queues.clear();

        vmaDestroyAllocator(m_vmaInstance);
        vkDestroyDevice(m_nativeDevice, VK_NULL_HANDLE);
        m_nativeDevice = VK_NULL_HANDLE;
    }
} // namespace FE::Graphics::Vulkan
