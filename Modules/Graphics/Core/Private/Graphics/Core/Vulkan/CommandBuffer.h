#pragma once
#include <Core/Containers/SegmentedVector.h>
#include <Core/Memory/LinearAllocator.h>
#include <Graphics/Core/Fence.h>
#include <Graphics/Core/Vulkan/Base/BaseTypes.h>
#include <Graphics/Core/Vulkan/DeviceQueue.h>

namespace FE::Graphics::Vulkan
{
    struct CommandBufferDesc final
    {
        VkCommandBufferLevel m_level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        Env::Name m_name;
        DeviceQueue* m_queue = nullptr;
        VkCommandPool m_commandPool = VK_NULL_HANDLE;
        std::pmr::memory_resource* m_pageAllocator = nullptr;
    };


    struct CommandBuffer final : public Memory::RefCountedObjectBase
    {
        FE_RTTI("F14E4F22-6734-4747-BB3C-FE3BA6697E46");

        ~CommandBuffer() override;

        static CommandBuffer* Create(Core::Device* device, const CommandBufferDesc& desc);

        [[nodiscard]] VkCommandBuffer GetNative() const
        {
            return m_nativeCommandBuffer;
        }

        void EnqueueFenceToWait(const Core::FenceSyncPoint& fence)
        {
            FE_Assert(fence.m_fence);

            for (Core::FenceSyncPoint& existing : m_waitFences)
            {
                if (existing.m_fence.Get() == fence.m_fence.Get())
                {
                    if (fence.m_value > existing.m_value)
                        existing.m_value = fence.m_value;
                    return;
                }
            }

            m_waitFences.push_back(fence);
        }

        void EnqueueFenceToSignal(const Core::FenceSyncPoint& fence)
        {
            FE_Assert(fence.m_fence);
            m_signalFences.push_back(fence);
        }

        void EnqueueSemaphoreToWait(Semaphore* semaphore, const VkPipelineStageFlags stageMask)
        {
            FE_Assert(semaphore && semaphore->GetNative());
            m_waitSemaphores.push_back({ semaphore, stageMask });
        }

        void EnqueueSemaphoreToSignal(Semaphore* semaphore)
        {
            FE_Assert(semaphore && semaphore->GetNative());
            m_signalSemaphores.push_back(semaphore);
        }

        void Begin();
        void Submit();

        [[nodiscard]] bool IsRecording() const
        {
            return m_isRecording;
        }

    private:
        explicit CommandBuffer(Core::Device* device, const CommandBufferDesc& desc);

        void DoRelease() override;

        Core::Device* m_device = nullptr;
        Memory::LinearAllocator m_linearAllocator;

        Rc<DeviceQueue> m_queue;
        VkCommandBuffer m_nativeCommandBuffer = VK_NULL_HANDLE;
        VkCommandPool m_nativeCommandPool = VK_NULL_HANDLE;

        struct WaitSemaphore final
        {
            Rc<Semaphore> m_semaphore;
            VkPipelineStageFlags m_stageMask;
        };

        bool m_wasUsed = false;
        bool m_isRecording = false;

        SegmentedVector<Rc<Semaphore>, 256> m_signalSemaphores;
        SegmentedVector<WaitSemaphore, 512> m_waitSemaphores;

        SegmentedVector<Core::FenceSyncPoint, 256> m_signalFences;
        SegmentedVector<Core::FenceSyncPoint, 256> m_waitFences;
    };
} // namespace FE::Graphics::Vulkan
