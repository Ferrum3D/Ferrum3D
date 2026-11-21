#pragma once
#include <Graphics/Core/Fence.h>
#include <Graphics/Core/Texture.h>
#include <festd/span.h>

namespace FE::Graphics::Core
{
    struct Buffer;
    struct Viewport;

    struct GraphicsQueue : public Memory::RefCountedObjectBase
    {
        FE_RTTI("BFA35DB4-E1AA-4914-87FB-D392B0308B34");

        ~GraphicsQueue() override = default;

        [[nodiscard]] Device* GetDevice() const
        {
            return m_device;
        }

        virtual FenceSyncPoint GetCurrentFence() const = 0;

        //! The fence of the latest frame begun with BeginFrame. Once it completes, every frame that could have used a
        //! descriptor or table snapshot taken before the call has finished.
        virtual FenceSyncPoint GetLatestFrameFence() const = 0;

        //! Acquires a resource released by the copy queue before the draws of the next frame, which completes the
        //! queue family ownership transfer of the upload.
        virtual void PublishShaderRead(Buffer* buffer) = 0;

        //! Returns the fence of the first frame that may sample the texture.
        virtual FenceSyncPoint PublishShaderRead(TextureView texture) = 0;

        //! Reserve the frame timeline; command storage waits are deferred until recording starts.
        virtual void BeginFrame() = 0;
        //! Submit the frame, then present the viewports that acquired an image during it.
        //! Frames without presentation images (suspended/out-of-date viewports) pass no viewports.
        virtual void SubmitFrame(festd::span<Viewport* const> presentedViewports = {}) = 0;
        virtual FenceSyncPoint CloseFrame() = 0;
        virtual void Drain() = 0;

    protected:
        Device* m_device = nullptr;
    };
} // namespace FE::Graphics::Core
