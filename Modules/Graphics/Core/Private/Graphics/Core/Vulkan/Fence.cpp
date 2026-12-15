#include <Graphics/Core/Vulkan/Base/BaseTypes.h>
#include <Graphics/Core/Vulkan/Device.h>
#include <Graphics/Core/Vulkan/Fence.h>

namespace FE::Graphics::Vulkan
{
    namespace
    {
        // Longer than the OS GPU timeout detection, so a wait this long is a hang, not a slow frame.
        constexpr uint64_t kFirstHangReportNs = 5'000'000'000;
        constexpr uint64_t kMaxHangReportIntervalNs = 60'000'000'000;
        constexpr uint64_t kNsPerSecond = 1'000'000'000;
    } // namespace


    FE_DECLARE_VULKAN_OBJECT_POOL(Fence);


    Fence* Fence::Create(Core::Device* device, const Env::Name name, const uint64_t initialValue)
    {
        return new (GFencePool.AllocateMemory()) Fence(device, name, initialValue);
    }


    Fence::Fence(Core::Device* device, const Env::Name name, const uint64_t initialValue)
        : m_name(name)
    {
        FE_PROFILER_ZONE();

        m_device = device;

        VkSemaphoreTypeCreateInfo typeCI{};
        typeCI.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        typeCI.initialValue = initialValue;
        typeCI.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;

        VkSemaphoreCreateInfo semaphoreCI{};
        semaphoreCI.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        semaphoreCI.pNext = &typeCI;

        VerifyVk(vkCreateSemaphore(NativeCast(m_device), &semaphoreCI, nullptr, &m_timelineSemaphore));

        VkDebugUtilsObjectNameInfoEXT nameInfo{};
        nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
        nameInfo.objectType = VK_OBJECT_TYPE_SEMAPHORE;
        nameInfo.objectHandle = reinterpret_cast<uint64_t>(m_timelineSemaphore);
        nameInfo.pObjectName = m_name.c_str();
        VerifyVk(vkSetDebugUtilsObjectNameEXT(NativeCast(m_device), &nameInfo));
    }


    void Fence::DoRelease()
    {
        GFencePool.Delete(this);
    }


    void Fence::Signal(const uint64_t value)
    {
        FE_PROFILER_ZONE();

        VkSemaphoreSignalInfo signalInfo{};
        signalInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
        signalInfo.value = value;
        signalInfo.semaphore = m_timelineSemaphore;
        VerifyVk(vkSignalSemaphore(NativeCast(m_device), &signalInfo));
    }


    void Fence::Wait(const uint64_t value)
    {
        FE_PROFILER_ZONE();

        VkSemaphoreWaitInfo waitInfo{};
        waitInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
        waitInfo.semaphoreCount = 1;
        waitInfo.pSemaphores = &m_timelineSemaphore;
        waitInfo.pValues = &value;

        // Wait in growing slices: a GPU that stops making progress reports what it is stuck on instead of hanging silently.
        uint64_t timeout = kFirstHangReportNs;
        uint64_t waitedNs = 0;
        for (;;)
        {
            const VkResult result = vkWaitSemaphores(NativeCast(m_device), &waitInfo, timeout);
            if (result != VK_TIMEOUT)
            {
                VerifyVk(result);
                if (waitedNs != 0)
                    Logger::LogWarning("Fence '{}' reached {} after more than {} s", m_name, value, waitedNs / kNsPerSecond);

                return;
            }

            waitedNs += timeout;
            Logger::LogError("Fence '{}' has waited {} s for value {}; the GPU has completed {}",
                             m_name,
                             waitedNs / kNsPerSecond,
                             value,
                             GetCompletedValue());

            timeout = Math::Min(timeout * 2, kMaxHangReportIntervalNs);
        }
    }


    uint64_t Fence::GetCompletedValue()
    {
        uint64_t result;
        VerifyVk(vkGetSemaphoreCounterValue(NativeCast(m_device), m_timelineSemaphore, &result));
        return result;
    }


    Fence::~Fence()
    {
        if (m_timelineSemaphore)
            vkDestroySemaphore(NativeCast(m_device), m_timelineSemaphore, nullptr);
    }
} // namespace FE::Graphics::Vulkan
