#include <Graphics/Core/Vulkan/DeviceQueue.h>

namespace FE::Graphics::Vulkan
{
    DeviceQueue::DeviceQueue(const VkQueue queue, const uint32_t familyIndex)
        : m_queue(queue)
        , m_familyIndex(familyIndex)
    {
    }


    void DeviceQueue::Submit(const VkSubmitInfo& submitInfo, const VkFence fence)
    {
        std::lock_guard lock{ m_mutex };
        VerifyVk(vkQueueSubmit(m_queue, 1, &submitInfo, fence));
    }


    VkResult DeviceQueue::BindSparse(const VkBindSparseInfo& bindInfo, const VkFence fence)
    {
        std::lock_guard lock{ m_mutex };
        return vkQueueBindSparse(m_queue, 1, &bindInfo, fence);
    }


    VkResult DeviceQueue::Present(const VkPresentInfoKHR& presentInfo)
    {
        std::lock_guard lock{ m_mutex };
        return vkQueuePresentKHR(m_queue, &presentInfo);
    }


    void DeviceQueue::WaitIdle()
    {
        std::lock_guard lock{ m_mutex };
        VerifyVk(vkQueueWaitIdle(m_queue));
    }


    void DeviceQueue::DoRelease()
    {
        Memory::DefaultDelete(this);
    }
} // namespace FE::Graphics::Vulkan
