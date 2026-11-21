#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <dxgi1_4.h>

#include <Core/Base/PlatformInclude.h>
#include <Graphics/Core/Vulkan/Device.h>

namespace FE::Graphics::Vulkan
{
    void Device::InitializeVideoMemoryBudget()
    {
        VkPhysicalDeviceIDProperties id{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES };
        VkPhysicalDeviceProperties2 properties{ .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &id };
        vkGetPhysicalDeviceProperties2(m_nativeAdapter, &properties);
        if (!id.deviceLUIDValid)
            return;

        LUID luid;
        static_assert(sizeof(luid) == VK_LUID_SIZE);
        memcpy(&luid, id.deviceLUID, sizeof(luid));

        IDXGIFactory4* factory = nullptr;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return;

        IDXGIAdapter3* adapter = nullptr;
        if (SUCCEEDED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter))))
            m_videoMemoryAdapter = adapter;

        factory->Release();
        if (adapter == nullptr)
            return;

        // The OS signals the auto-reset event whenever the budget of the process changes, so the budget is only
        // queried again when it can have changed.
        const HANDLE event = CreateEventW(nullptr, FALSE, TRUE, nullptr);
        if (event == nullptr)
            return;

        DWORD cookie = 0;
        if (FAILED(adapter->RegisterVideoMemoryBudgetChangeNotificationEvent(event, &cookie)))
        {
            CloseHandle(event);
            return;
        }

        m_videoMemoryBudgetEvent = event;
        m_videoMemoryBudgetCookie = cookie;
    }


    void Device::ShutdownVideoMemoryBudget()
    {
        auto* adapter = static_cast<IDXGIAdapter3*>(m_videoMemoryAdapter);
        if (adapter == nullptr)
            return;

        if (m_videoMemoryBudgetEvent)
        {
            adapter->UnregisterVideoMemoryBudgetChangeNotification(m_videoMemoryBudgetCookie);
            CloseHandle(m_videoMemoryBudgetEvent);
            m_videoMemoryBudgetEvent = nullptr;
        }

        adapter->Release();
        m_videoMemoryAdapter = nullptr;
    }


    Core::VideoMemoryBudget Device::QueryVideoMemoryBudget() const
    {
        const auto adapter = static_cast<IDXGIAdapter3*>(m_videoMemoryAdapter);
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (adapter && SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
            return { info.Budget, info.CurrentUsage };

        return {};
    }


    bool Device::ConsumeVideoMemoryBudgetChange()
    {
        if (m_videoMemoryBudgetEvent == nullptr)
            return false;

        return WaitForSingleObject(m_videoMemoryBudgetEvent, 0) == WAIT_OBJECT_0;
    }
} // namespace FE::Graphics::Vulkan
