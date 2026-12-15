#pragma once
#include <Graphics/Core/ResourcePool.h>
#include <Graphics/Core/Viewport.h>
#include <Graphics/Core/Vulkan/Base/BaseTypes.h>
#include <Graphics/Core/Vulkan/Format.h>

namespace FE::Graphics::Vulkan
{
    struct TextureInstance;
    struct DeviceFactory;
    struct CommandBuffer;
    struct GraphicsQueue;

    struct Viewport final : public Core::Viewport
    {
        FE_RTTI("1182BF45-88B6-4763-A120-BC823919D74D");

        Viewport(Core::Device* device, Core::ResourcePool* resourcePool, Core::GraphicsQueue* commandQueue);
        ~Viewport() override;

        void Init(const Core::ViewportDesc& desc) override;
        [[nodiscard]] const Core::ViewportDesc& GetDesc() const override;

        void Resize(uint32_t width, uint32_t height);

        Core::Texture* GetCurrentColorTarget() override;
        [[nodiscard]] bool AcquireNextImage() override;
        void PrepareBlit() override;

        //! Transition the acquired image for presentation and attach the frame's swapchain semaphores.
        void RecordPresent(CommandBuffer* commandBuffer);
        //! Present the acquired image after the frame submission that signals the completion fence.
        void QueuePresent(const Core::FenceSyncPoint& completion);

    private:
        void CreateSurface();
        bool CreateSwapChain();
        void CreateResources();

        void ReleaseResources();

        //! Wait until the presentation engine released the semaphores of the slot's last present.
        void WaitForPresent(uint32_t semaphoreIndex);
        void WaitForPresents();

        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        Core::ViewportDesc m_desc;
        Core::Format m_rtvFormat = Core::Format::kUndefined;

        uint32_t m_imageIndex = 0;
        uint32_t m_presentSemaphoreIndex = 0;

        DeviceFactory* m_deviceFactory = nullptr;
        Core::ResourcePool* m_resourcePool = nullptr;
        GraphicsQueue* m_commandQueue = nullptr;

        VkSurfaceKHR m_surface = VK_NULL_HANDLE;
        VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
        VkSurfaceFormatKHR m_colorFormat = {};
        VkSurfaceCapabilitiesKHR m_capabilities = {};
        bool m_needsRecreation = true;
        Core::FenceSyncPoint m_acquireCompletion[kMaxInFlightFrames];
        bool m_usesPresentFences = false;
        bool m_isPresentPending[kMaxInFlightFrames] = {};
        VkFence m_presentFences[kMaxInFlightFrames] = {};

        festd::inline_vector<Rc<Semaphore>> m_imageAvailableSemaphores;
        festd::inline_vector<Rc<Semaphore>> m_renderFinishedSemaphores;

        festd::inline_vector<Rc<Core::Texture>> m_images;
        festd::inline_vector<TextureInstance*> m_imageInstances;
    };

    FE_ENABLE_IMPL_CAST(Viewport);
} // namespace FE::Graphics::Vulkan
