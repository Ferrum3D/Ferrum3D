#pragma once
#include <Graphics/Core/Barrier.h>
#include <Graphics/Core/Buffer.h>
#include <Graphics/Core/Texture.h>

namespace FE::Graphics::Core
{
    struct ResourceCommitParams final
    {
        BarrierAccessFlags m_bindFlags = BarrierAccessFlags::kNone;
        ResourceMemory m_memory = ResourceMemory::kNotCommitted;
        DeviceQueueType m_queue = DeviceQueueType::kGraphics;
        bool m_isTransient = false;

        //! Queues that access the texture at the same time, e.g. to copy its mips into a replacement while the graphics
        //! queue samples it. Such a texture stays in the general layout and only these queues may use it. kNone makes
        //! the texture exclusive to one queue at a time, with ownership transfers in between.
        DeviceQueueFlags m_sharedQueues = DeviceQueueFlags::kNone;
    };


    struct ResourcePool : public Memory::RefCountedObjectBase
    {
        ~ResourcePool() override = default;

        FE_RTTI("389492DC-7AE2-4B58-984C-6A1529EDFB41");

        [[nodiscard]] Device* GetDevice() const
        {
            return m_device;
        }

        virtual void CommitTextureMemory(Texture* texture, const ResourceCommitParams& params) = 0;
        virtual void CommitBufferMemory(Buffer* buffer, const ResourceCommitParams& params) = 0;

        virtual void DecommitTextureMemory(Texture* texture) = 0;
        virtual void DecommitBufferMemory(Buffer* buffer) = 0;

        virtual void EndFrame() = 0;

    protected:
        Device* m_device = nullptr;
    };
} // namespace FE::Graphics::Core
