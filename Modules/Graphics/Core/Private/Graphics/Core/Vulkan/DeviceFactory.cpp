#include <Core/Base/Platform.h>
#include <Core/CLI/CommandLine.h>
#include <Core/IO/Async.h>
#include <Core/Logging/Trace.h>
#include <festd/vector.h>

#include <Graphics/Core/AdapterInfo.h>
#include <Graphics/Core/Vulkan/Base/Config.h>
#include <Graphics/Core/Vulkan/Device.h>
#include <Graphics/Core/Vulkan/DeviceFactory.h>

namespace FE::Graphics::Vulkan
{
    namespace
    {
        // Promoted from the EXT extensions with the same structures; older SDK headers only define the EXT names.
        constexpr const char* kKhrSurfaceMaintenance = "VK_KHR_surface_maintenance1";
        constexpr const char* kKhrSwapchainMaintenance = "VK_KHR_swapchain_maintenance1";


        Logger::Severity GetLogMessageType(const VkDebugReportFlagsEXT flags)
        {
            switch (static_cast<VkDebugReportFlagBitsEXT>(flags))
            {
            case VK_DEBUG_REPORT_DEBUG_BIT_EXT:
            case VK_DEBUG_REPORT_INFORMATION_BIT_EXT:
                return Logger::Severity::kInfo;
            case VK_DEBUG_REPORT_WARNING_BIT_EXT:
            case VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT:
                return Logger::Severity::kWarning;
            case VK_DEBUG_REPORT_ERROR_BIT_EXT:
                return Logger::Severity::kError;
            default:
                return Logger::Severity::kInfo;
            }
        }


        VKAPI_ATTR VkBool32 VKAPI_CALL DebugReportCallback(const VkDebugReportFlagsEXT flags,
                                                           [[maybe_unused]] VkDebugReportObjectTypeEXT objectType,
                                                           [[maybe_unused]] uint64_t object, [[maybe_unused]] size_t location,
                                                           [[maybe_unused]] int32_t messageCode,
                                                           [[maybe_unused]] const char* pLayerPrefix, const char* pMessage,
                                                           [[maybe_unused]] void* pUserData)
        {
            constexpr static auto ignoredMessages =
                std::array{ "vkCreateShaderModule(): SPIR-V Extension SPV_GOOGLE_hlsl_functionality1",
                            "VUID-vkQueueSubmit-pSignalSemaphores-00067",
                            "VkShaderModuleCreateInfo-pCode-08742" };

            const festd::string_view message = pMessage;
            for (auto& msg : ignoredMessages)
            {
                if (message.find(msg) != message.end())
                    return VK_FALSE;
            }

            const Logger::Severity type = GetLogMessageType(flags);
            Logger::Log(type, "{}", message);

            if (Platform::IsDebuggerPresent() && type == Logger::Severity::kError)
                FE_DebugBreak();

            return VK_FALSE;
        }


        Core::AdapterKind Translate(const VkPhysicalDeviceType src) noexcept
        {
            switch (src)
            {
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
                return Core::AdapterKind::kIntegrated;
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
                return Core::AdapterKind::kDiscrete;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
                return Core::AdapterKind::kVirtual;
            case VK_PHYSICAL_DEVICE_TYPE_CPU:
                return Core::AdapterKind::kCPU;

            default:
            case VK_PHYSICAL_DEVICE_TYPE_OTHER:
            case VK_PHYSICAL_DEVICE_TYPE_MAX_ENUM:
                return Core::AdapterKind::kNone;
            }
        }
    } // namespace


    DeviceFactory::~DeviceFactory()
    {
        if (m_debug != VK_NULL_HANDLE)
            vkDestroyDebugReportCallbackEXT(m_instance, m_debug, VK_NULL_HANDLE);
        vkDestroyInstance(m_instance, VK_NULL_HANDLE);
        Logger::LogInfo("Vulkan instance was destroyed");
    }


    Rc<Core::Device> DeviceFactory::CreateDevice(const Env::Name adapterName)
    {
        FE_PROFILER_ZONE();

        for (uint32_t adapterIndex = 0; adapterIndex < m_adapters.size(); ++adapterIndex)
        {
            if (m_adapters[adapterIndex].m_name == adapterName)
            {
                Rc device = Memory::DefaultNew<Device>(this);
                device->Init(m_nativeAdapters[adapterIndex]);
                return device;
            }
        }

        FE_AssertMsg(false, "Adapter {} was not found", adapterName);
        return nullptr;
    }


    DeviceFactory::DeviceFactory()
    {
        FE_PROFILER_ZONE();

        m_api = Core::GraphicsApi::kVulkan;
        VerifyVk(volkInitialize());

        const bool gpuValidation = Cli::Check("--gpu-validation");
        const bool apiValidation = gpuValidation || Cli::Check("--api-validation");
        const festd::span<const char* const> requiredLayers =
            apiValidation ? festd::span<const char* const>(kRequiredInstanceLayers) : festd::span<const char* const>();

        uint32_t layerCount;
        VerifyVk(vkEnumerateInstanceLayerProperties(&layerCount, nullptr));

        festd::vector layers(layerCount, VkLayerProperties{});
        VerifyVk(vkEnumerateInstanceLayerProperties(&layerCount, layers.data()));
        for (const char* layer : requiredLayers)
        {
            const festd::string_view layerSlice{ layer };
            const bool found = eastl::any_of(layers.begin(), layers.end(), [&](const VkLayerProperties& props) {
                return layerSlice == props.layerName;
            });
            FE_AssertMsg(found, "Vulkan instance layer {} was not found", layerSlice);
        }

        uint32_t extensionCount;
        VerifyVk(vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr));

        festd::vector extensions(extensionCount, VkExtensionProperties{});
        VerifyVk(vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, extensions.data()));
        for (const char* ext : kRequiredInstanceExtensions)
        {
            const festd::string_view extSlice{ ext };
            const bool found = eastl::any_of(extensions.begin(), extensions.end(), [&](const VkExtensionProperties& props) {
                return extSlice == props.extensionName;
            });
            FE_AssertMsg(found, "Vulkan instance extension {} was not found", extSlice);
        }

        const auto hasExtension = [&extensions](const festd::string_view name) {
            return eastl::any_of(extensions.begin(), extensions.end(), [name](const VkExtensionProperties& props) {
                return name == props.extensionName;
            });
        };

        festd::inline_vector<const char*> enabledExtensions;
        for (const char* extension : kRequiredInstanceExtensions)
            enabledExtensions.push_back(extension);

        // Present fences need surface maintenance on the instance; without it swapchains fall back to idle waits.
        const bool allowPresentFences = !Cli::Check("--no-present-fences");
        if (allowPresentFences && hasExtension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME))
        {
            if (hasExtension(kKhrSurfaceMaintenance))
            {
                enabledExtensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
                enabledExtensions.push_back(kKhrSurfaceMaintenance);
                m_swapchainMaintenanceExtension = kKhrSwapchainMaintenance;
            }
            else if (hasExtension(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME))
            {
                enabledExtensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
                enabledExtensions.push_back(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
                m_swapchainMaintenanceExtension = VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
            }
        }

        VkApplicationInfo appInfo{};
        appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        appInfo.apiVersion = VK_API_VERSION_1_3;
        appInfo.pEngineName = "Ferrum3D";
        appInfo.pApplicationName = Env::GetApplicationInfo().m_name;

        constexpr VkValidationFeatureEnableEXT enabledValidationFeatures[] = { VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT };
        VkValidationFeaturesEXT validationFeatures = {};
        validationFeatures.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
        validationFeatures.enabledValidationFeatureCount = festd::size(enabledValidationFeatures);
        validationFeatures.pEnabledValidationFeatures = enabledValidationFeatures;

        VkInstanceCreateInfo instanceCI{};
        instanceCI.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        instanceCI.pNext = gpuValidation ? &validationFeatures : nullptr;
        instanceCI.pApplicationInfo = &appInfo;
        instanceCI.enabledLayerCount = requiredLayers.size();
        instanceCI.ppEnabledLayerNames = requiredLayers.data();
        instanceCI.enabledExtensionCount = enabledExtensions.size();
        instanceCI.ppEnabledExtensionNames = enabledExtensions.data();

        VerifyVk(vkCreateInstance(&instanceCI, VK_NULL_HANDLE, &m_instance));
        volkLoadInstance(m_instance);

        if (apiValidation)
        {
            VkDebugReportCallbackCreateInfoEXT debugCI{};
            debugCI.sType = VK_STRUCTURE_TYPE_DEBUG_REPORT_CALLBACK_CREATE_INFO_EXT;
            debugCI.flags |= VK_DEBUG_REPORT_WARNING_BIT_EXT;
            debugCI.flags |= VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT;
            debugCI.flags |= VK_DEBUG_REPORT_ERROR_BIT_EXT;
            debugCI.flags |= VK_DEBUG_REPORT_DEBUG_BIT_EXT;
            debugCI.pfnCallback = &DebugReportCallback;
            VerifyVk(vkCreateDebugReportCallbackEXT(m_instance, &debugCI, VK_NULL_HANDLE, &m_debug));
        }

        Logger::LogInfo("Vulkan instance created successfully");
        Logger::LogInfo("API validation: {}; GPU validation: {}", apiValidation ? "on" : "off", gpuValidation ? "on" : "off");

        uint32_t adapterCount;
        VerifyVk(vkEnumeratePhysicalDevices(m_instance, &adapterCount, nullptr));

        m_nativeAdapters.resize(adapterCount, VkPhysicalDevice{});
        VerifyVk(vkEnumeratePhysicalDevices(m_instance, &adapterCount, m_nativeAdapters.data()));
        for (const VkPhysicalDevice physicalDevice : m_nativeAdapters)
        {
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(physicalDevice, &props);
            Logger::LogInfo("Found Vulkan-compatible GPU: {}", festd::string_view(props.deviceName));

            Core::AdapterInfo& info = m_adapters.emplace_back();
            info.m_kind = Translate(props.deviceType);
            info.m_name = Env::Name{ props.deviceName };
        }
    }


    festd::span<const Core::AdapterInfo> DeviceFactory::EnumerateAdapters() const
    {
        return m_adapters;
    }
} // namespace FE::Graphics::Vulkan
