#pragma once
#include <Graphics/Core/DeviceFactory.h>
#include <Graphics/Core/Vulkan/Base/Config.h>
#include <festd/vector.h>

namespace FE::DI
{
    struct ServiceRegistryBuilder;
}

namespace FE::Graphics::Vulkan
{
    struct Device;

    struct DeviceFactory final : public Core::DeviceFactory
    {
        FE_RTTI("4247535C-3E97-42E7-A869-1DC542AFBF25");

        DeviceFactory();
        ~DeviceFactory() override;

        [[nodiscard]] VkInstance GetNative() const
        {
            return m_instance;
        }

        //! The swapchain maintenance device extension that the enabled surface maintenance instance extension allows, if any.
        [[nodiscard]] const char* GetSwapchainMaintenanceExtension() const
        {
            return m_swapchainMaintenanceExtension;
        }

        Rc<Core::Device> CreateDevice(Env::Name adapterName) override;

        [[nodiscard]] festd::span<const Core::AdapterInfo> EnumerateAdapters() const override;

    private:
        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        VkInstance m_instance = VK_NULL_HANDLE;
        VkDebugReportCallbackEXT m_debug = VK_NULL_HANDLE;
        const char* m_swapchainMaintenanceExtension = nullptr;

        festd::inline_vector<Core::AdapterInfo> m_adapters;
        festd::inline_vector<VkPhysicalDevice> m_nativeAdapters;
    };

    FE_ENABLE_NATIVE_CAST(DeviceFactory);
} // namespace FE::Graphics::Vulkan
