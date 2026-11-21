#pragma once
#include <Core/Threading/Mutex.h>
#include <Graphics/Core/Vulkan/Base/BaseTypes.h>

namespace FE::Graphics::Vulkan
{
    //! A native queue that several queue objects may submit to. Host access to a VkQueue must be externally synchronized,
    //! so every access goes through the lock of this object and users do not need to know about each other.
    struct DeviceQueue final : public Memory::RefCountedObjectBase
    {
        DeviceQueue(VkQueue queue, uint32_t familyIndex);

        [[nodiscard]] uint32_t GetFamilyIndex() const
        {
            return m_familyIndex;
        }

        void Submit(const VkSubmitInfo& submitInfo, VkFence fence = VK_NULL_HANDLE);
        [[nodiscard]] VkResult BindSparse(const VkBindSparseInfo& bindInfo, VkFence fence);
        [[nodiscard]] VkResult Present(const VkPresentInfoKHR& presentInfo);
        void WaitIdle();

        //! Calls the function with the native queue while holding the lock, e.g. for third-party code that submits.
        template<class TFunction>
        decltype(auto) Synchronize(TFunction&& function)
        {
            std::lock_guard lock{ m_mutex };
            return function(m_queue);
        }

    private:
        friend struct Device;

        void DoRelease() override;

        Threading::Mutex m_mutex;
        VkQueue m_queue = VK_NULL_HANDLE;
        uint32_t m_familyIndex = 0;
    };
} // namespace FE::Graphics::Vulkan
