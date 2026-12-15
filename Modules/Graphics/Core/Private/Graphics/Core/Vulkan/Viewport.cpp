#include <Graphics/Core/Vulkan/Barrier.h>
#include <Graphics/Core/Vulkan/CommandBuffer.h>
#include <Graphics/Core/Vulkan/Device.h>
#include <Graphics/Core/Vulkan/DeviceFactory.h>
#include <Graphics/Core/Vulkan/FrameGraph/FrameGraphContext.h>
#include <Graphics/Core/Vulkan/GraphicsQueue.h>
#include <Graphics/Core/Vulkan/Platform/VulkanSurface.h>
#include <Graphics/Core/Vulkan/Viewport.h>
#include <mutex>

#include <Graphics/Core/Common/Texture.h>
#include <Graphics/Core/Vulkan/ResourceInstance.h>

namespace FE::Graphics::Vulkan
{
    namespace
    {
        festd::inline_vector<VkSurfaceFormatKHR> EnumerateSurfaceFormats(const VkPhysicalDevice physicalDevice,
                                                                         const VkSurfaceKHR surface)
        {
            FE_PROFILER_ZONE();

            uint32_t formatCount = 0;
            VerifyVk(vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, nullptr));

            festd::inline_vector<VkSurfaceFormatKHR> formats{ formatCount };
            VerifyVk(vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, formats.data()));
            return formats;
        }


        festd::inline_vector<VkPresentModeKHR> EnumeratePresentModes(const VkPhysicalDevice physicalDevice,
                                                                     const VkSurfaceKHR surface)
        {
            FE_PROFILER_ZONE();

            uint32_t modeCount = 0;
            VerifyVk(vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &modeCount, nullptr));

            festd::inline_vector<VkPresentModeKHR> modes{ modeCount };
            VerifyVk(vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &modeCount, modes.data()));
            return modes;
        }


        VkSurfaceCapabilitiesKHR GetSurfaceCapabilities(const VkPhysicalDevice physicalDevice, const VkSurfaceKHR surface,
                                                        const uint64_t nativeWindow)
        {
            FE_PROFILER_ZONE();

            VkSurfaceCapabilitiesKHR capabilities;
            VerifyVk(QuerySurfaceCapabilities(physicalDevice, surface, nativeWindow, &capabilities));
            return capabilities;
        }


        festd::string_view TransformFlagToString(const VkSurfaceTransformFlagsKHR flag)
        {
            switch (flag)
            {
            case 0:
            case VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR:
                return "Identity";
            case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
                return "Rot90";
            case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
                return "Rot180";
            case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
                return "Rot270";
            case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_BIT_KHR:
                return "HrzMir";
            case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_90_BIT_KHR:
                return "HrzMirRot90";
            case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_180_BIT_KHR:
                return "HrzMirRot180";
            case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_270_BIT_KHR:
                return "HrzMirRot270";
            case VK_SURFACE_TRANSFORM_INHERIT_BIT_KHR:
                return "Inherit";
            default:
                return "Unknown";
            }
        }


        festd::fixed_string ToString(const VkSurfaceTransformFlagBitsKHR transform)
        {
            festd::fixed_string result;
            Bit::Traverse(static_cast<uint32_t>(transform), [&result](const uint32_t bit) {
                if (!result.empty())
                    result += "|";
                result += TransformFlagToString(bit);
            });

            return result;
        }


        festd::string_view ToString(const VkPresentModeKHR mode)
        {
            switch (mode)
            {
            case VK_PRESENT_MODE_IMMEDIATE_KHR:
                return "Immediate";
            case VK_PRESENT_MODE_MAILBOX_KHR:
                return "Mailbox";
            case VK_PRESENT_MODE_FIFO_KHR:
                return "FIFO";
            case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
                return "FIFO Relaxed";
            default:
                return "Unknown";
            }
        }


        void ImageMemoryBarrier(CommandBuffer* commandBuffer, const Device* device, const Core::TextureBarrierDesc& barrier)
        {
            const VkImageMemoryBarrier2 imageMemoryBarrier = TranslateBarrier(barrier, device);

            VkDependencyInfo dependencyInfo = {};
            dependencyInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
            dependencyInfo.imageMemoryBarrierCount = 1;
            dependencyInfo.pImageMemoryBarriers = &imageMemoryBarrier;

            vkCmdPipelineBarrier2(commandBuffer->GetNative(), &dependencyInfo);
        }


        // Tonemapping encodes sRGB in the shader, so presentation uses UNORM attachments.
        constexpr VkFormat kPreferredSwapchainColorFormats[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
        constexpr VkPresentModeKHR kPreferredSwapchainPresentModes[] = { VK_PRESENT_MODE_FIFO_RELAXED_KHR,
                                                                         VK_PRESENT_MODE_FIFO_KHR };
    } // namespace


    Viewport::Viewport(Core::Device* device, Core::ResourcePool* resourcePool, Core::GraphicsQueue* commandQueue)
        : m_resourcePool(resourcePool)
        , m_commandQueue(ImplCast(commandQueue))
    {
        FE_PROFILER_ZONE();

        m_device = device;
        m_deviceFactory = ImplCast(device)->GetDeviceFactory();
    }


    Viewport::~Viewport()
    {
        ReleaseResources();

        const VkDevice vkDevice = NativeCast(m_device);
        const VkInstance vkInstance = m_deviceFactory->GetNative();

        // The swapchain goes before the semaphores that its presents wait on.
        if (m_swapchain)
        {
            vkDestroySwapchainKHR(vkDevice, m_swapchain, nullptr);
            m_swapchain = VK_NULL_HANDLE;
        }

        if (m_surface)
        {
            vkDestroySurfaceKHR(vkInstance, m_surface, nullptr);
            m_surface = VK_NULL_HANDLE;
        }

        m_imageAvailableSemaphores.clear();
        m_renderFinishedSemaphores.clear();

        for (const VkFence fence : m_presentFences)
        {
            if (fence)
                vkDestroyFence(vkDevice, fence, nullptr);
        }
    }


    void Viewport::Init(const Core::ViewportDesc& desc)
    {
        FE_PROFILER_ZONE();

        m_desc = desc;

        Logger::LogDebug("Creating Vulkan swapchain");

        for (uint32_t i = 0; i < kMaxInFlightFrames; ++i)
        {
            m_imageAvailableSemaphores.push_back(Semaphore::Create(m_device, Fmt::FormatName("ImageAvailableSemaphore_{}", i)));
            m_renderFinishedSemaphores.push_back(Semaphore::Create(m_device, Fmt::FormatName("RenderFinishedSemaphore_{}", i)));
        }

        m_usesPresentFences = ImplCast(m_device)->SupportsPresentFences();
        if (m_usesPresentFences)
        {
            VkFenceCreateInfo fenceCI{};
            fenceCI.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            for (VkFence& fence : m_presentFences)
                VerifyVk(vkCreateFence(NativeCast(m_device), &fenceCI, nullptr, &fence));
        }

        CreateSurface();
        if (CreateSwapChain())
            CreateResources();
    }


    const Core::ViewportDesc& Viewport::GetDesc() const
    {
        return m_desc;
    }


    bool Viewport::AcquireNextImage()
    {
        FE_PROFILER_ZONE();

        if (m_needsRecreation)
        {
            if (!CreateSwapChain())
                return false;

            CreateResources();
        }

        const uint64_t frameIndex = m_commandQueue->GetFrameIndex();
        const uint32_t semaphoreIndex = static_cast<uint32_t>(frameIndex % kMaxInFlightFrames);
        // Wait until the previous use consumed this binary semaphore; recording may not have started yet.
        const Core::FenceSyncPoint& completion = m_acquireCompletion[semaphoreIndex];
        if (completion.m_fence)
            completion.Wait();

        // The frame signals the slot's render finished semaphore again, so its last present must have released it.
        WaitForPresent(semaphoreIndex);

        const Semaphore* semaphore = m_imageAvailableSemaphores[semaphoreIndex].Get();
        const VkResult result = vkAcquireNextImageKHR(NativeCast(m_device),
                                                      m_swapchain,
                                                      Constants::kMaxU64,
                                                      semaphore->GetNative(),
                                                      VK_NULL_HANDLE,
                                                      &m_imageIndex);

        if (result == VK_ERROR_OUT_OF_DATE_KHR)
        {
            // Yield to the application loop so minimize/restore events can be processed.
            m_needsRecreation = true;
            return false;
        }

        if (result != VK_SUBOPTIMAL_KHR)
            VerifyVk(result);

        return true;
    }


    void Viewport::CreateSurface()
    {
        FE_PROFILER_ZONE();

        const VkInstance vkInstance = m_deviceFactory->GetNative();

        if (m_surface)
        {
            vkDestroySurfaceKHR(vkInstance, m_surface, nullptr);
            m_surface = VK_NULL_HANDLE;
        }

        VerifyVk(Vulkan::CreateSurface(vkInstance, m_desc.m_nativeWindowHandle, &m_surface));
    }


    bool Viewport::CreateSwapChain()
    {
        FE_PROFILER_ZONE();

        const Device* device = ImplCast(m_device);
        const VkPhysicalDevice physicalDevice = device->GetNativeAdapter();
        const auto surfaceFormats = EnumerateSurfaceFormats(physicalDevice, m_surface);
        const VkSurfaceCapabilitiesKHR capabilities =
            GetSurfaceCapabilities(physicalDevice, m_surface, m_desc.m_nativeWindowHandle);
        const VkExtent2D minExtent = capabilities.minImageExtent;
        const VkExtent2D maxExtent = capabilities.maxImageExtent;

        uint32_t width = m_desc.m_width;
        uint32_t height = m_desc.m_height;
        if (capabilities.currentExtent.width != Constants::kMaxU32)
        {
            width = capabilities.currentExtent.width;
            height = capabilities.currentExtent.height;
        }
        else
        {
            if (width == 0 || height == 0)
                return false;

            width = Math::Clamp(width, minExtent.width, maxExtent.width);
            height = Math::Clamp(height, minExtent.height, maxExtent.height);
        }

        // Keep the old swapchain intact while the surface has no drawable extent.
        if (width == 0 || height == 0)
            return false;

        ReleaseResources();
        const VkSwapchainKHR oldSwapchain = m_swapchain;
        m_desc.m_width = width;
        m_desc.m_height = height;

        VkSwapchainCreateInfoKHR swapchainCI = {};
        swapchainCI.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        swapchainCI.oldSwapchain = oldSwapchain;
        swapchainCI.surface = m_surface;
        swapchainCI.imageFormat = VK_FORMAT_UNDEFINED;
        swapchainCI.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        swapchainCI.imageExtent.width = m_desc.m_width;
        swapchainCI.imageExtent.height = m_desc.m_height;
        swapchainCI.imageArrayLayers = 1;
        swapchainCI.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        swapchainCI.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        swapchainCI.preTransform = capabilities.currentTransform;
        swapchainCI.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        swapchainCI.pQueueFamilyIndices = nullptr;
        swapchainCI.queueFamilyIndexCount = 0;
        swapchainCI.clipped = VK_TRUE;

        FE_Assert(capabilities.maxImageCount >= kMaxInFlightFrames);
        FE_Assert(capabilities.minImageCount <= kMaxInFlightFrames);
        swapchainCI.minImageCount = kMaxInFlightFrames;

        Logger::LogTrace("Swapchain image count: {}", swapchainCI.minImageCount);

        bool formatSelected = false;
        for (const VkFormat requestedFormat : kPreferredSwapchainColorFormats)
        {
            for (const auto [format, colorSpace] : surfaceFormats)
            {
                if (format == requestedFormat && colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                {
                    swapchainCI.imageFormat = format;
                    swapchainCI.imageColorSpace = colorSpace;
                    formatSelected = true;
                    break;
                }
            }

            if (formatSelected)
                break;
        }

        if (swapchainCI.imageFormat == VK_FORMAT_UNDEFINED)
        {
            Logger::LogCritical("Failed to find suitable Vulkan swapchain color format");
            FE_DebugBreak();
        }

        m_rtvFormat = Translate(swapchainCI.imageFormat);
        Logger::LogTrace("Swapchain color format: {}", ToString(m_rtvFormat));
        Logger::LogTrace("Swapchain pre-transform: {}", ToString(swapchainCI.preTransform));

        const auto presentModes = EnumeratePresentModes(physicalDevice, m_surface);
        for (const auto presentMode : kPreferredSwapchainPresentModes)
        {
            for (const VkPresentModeKHR mode : presentModes)
            {
                if (mode == presentMode)
                {
                    swapchainCI.presentMode = mode;
                    break;
                }
            }
        }

        Logger::LogTrace("Swapchain present mode: {}", ToString(swapchainCI.presentMode));

        const VkDevice vkDevice = device->GetNative();
        VerifyVk(vkCreateSwapchainKHR(vkDevice, &swapchainCI, nullptr, &m_swapchain));

        if (oldSwapchain)
        {
            vkDestroySwapchainKHR(vkDevice, oldSwapchain, nullptr);
        }

        m_needsRecreation = false;
        return true;
    }


    void Viewport::CreateResources()
    {
        FE_PROFILER_ZONE();

        const VkDevice vkDevice = NativeCast(m_device);

        const uint32_t width = m_desc.m_width;
        const uint32_t height = m_desc.m_height;

        uint32_t imageCount = 0;
        VerifyVk(vkGetSwapchainImagesKHR(vkDevice, m_swapchain, &imageCount, nullptr));

        Logger::LogDebug("Created Vulkan swapchain with {} images", imageCount);

        festd::inline_vector<VkImage> vkImages{ imageCount };
        VerifyVk(vkGetSwapchainImagesKHR(vkDevice, m_swapchain, &imageCount, vkImages.data()));

        FE_Assert(m_imageAvailableSemaphores.size() == kMaxInFlightFrames);
        FE_Assert(m_renderFinishedSemaphores.size() == kMaxInFlightFrames);
        FE_Assert(m_images.empty());
        FE_Assert(m_imageInstances.empty());

        Core::TextureDesc colorTargetDesc;
        colorTargetDesc.m_width = width;
        colorTargetDesc.m_height = height;
        colorTargetDesc.m_sampleCount = 1;
        colorTargetDesc.m_depth = 1;
        colorTargetDesc.m_arraySize = 1;
        colorTargetDesc.m_mipSliceCount = 1;
        colorTargetDesc.m_dimension = Core::TextureDimension::k2D;
        colorTargetDesc.m_imageFormat = m_rtvFormat;

        m_images.reserve(imageCount);
        m_imageInstances.reserve(imageCount);

        for (uint32_t i = 0; i < imageCount; ++i)
        {
            const Env::Name imageName = Fmt::FormatName("Swapchain Color Target {}", i);

            const Rc image = Core::Texture::Create(m_device, imageName, colorTargetDesc);

            constexpr Core::ResourceCommitParams commitParams{ .m_bindFlags = Core::BarrierAccessFlags::kRenderTarget
                                                                   | Core::BarrierAccessFlags::kCopyDest,
                                                               .m_memory = Core::ResourceMemory::kDeviceLocal };

            auto* imageInstance = TextureInstance::Create(colorTargetDesc, commitParams);
            imageInstance->SetImage(m_device, vkImages[i]);
            m_imageInstances.push_back(imageInstance);

            Common::SubresourceState initialState = {};
            initialState.m_queueType = Core::DeviceQueueType::kGraphics;
            imageInstance->m_subresourceStates.push_back(initialState);

            Common::ImplCast(image.Get())->AssignInstance(imageInstance);

            VkDebugUtilsObjectNameInfoEXT nameInfo{};
            nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
            nameInfo.objectType = VK_OBJECT_TYPE_IMAGE;
            nameInfo.objectHandle = reinterpret_cast<uint64_t>(NativeCast(image.Get()));
            nameInfo.pObjectName = imageName.c_str();
            VerifyVk(vkSetDebugUtilsObjectNameEXT(NativeCast(m_device), &nameInfo));

            m_images.push_back(image);
        }
    }


    void Viewport::ReleaseResources()
    {
        FE_PROFILER_ZONE();

        m_commandQueue->Drain();

        // Queue idle does not cover presents: the swapchain and its semaphores stay in use until they complete.
        WaitForPresents();

        for (const Rc<Core::Texture>& image : m_images)
        {
            Common::ResourceInstance* instance = nullptr;
            Common::ImplCast(image.Get())->SwapInstance(instance);
        }

        for (TextureInstance* imageInstance : m_imageInstances)
        {
            imageInstance->Invalidate(m_device);
            TextureInstance::Delete(imageInstance);
        }

        m_imageInstances.clear();
        m_images.clear();
    }


    void Viewport::WaitForPresent(const uint32_t semaphoreIndex)
    {
        if (!m_isPresentPending[semaphoreIndex])
            return;

        FE_PROFILER_ZONE();

        constexpr uint64_t kHangReportNs = 5'000'000'000;
        const VkFence fence = m_presentFences[semaphoreIndex];
        VkResult result = vkWaitForFences(NativeCast(m_device), 1, &fence, VK_TRUE, kHangReportNs);
        if (result == VK_TIMEOUT)
        {
            Logger::LogError("Viewport present {} has not completed after 5 s", semaphoreIndex);
            result = vkWaitForFences(NativeCast(m_device), 1, &fence, VK_TRUE, Constants::kMaxU64);
        }

        VerifyVk(result);
        m_isPresentPending[semaphoreIndex] = false;
    }


    void Viewport::WaitForPresents()
    {
        for (uint32_t semaphoreIndex = 0; semaphoreIndex < kMaxInFlightFrames; ++semaphoreIndex)
            WaitForPresent(semaphoreIndex);
    }


    void Viewport::Resize(const uint32_t width, const uint32_t height)
    {
        FE_PROFILER_ZONE();

        m_desc.m_width = width;
        m_desc.m_height = height;

        m_needsRecreation = true;
    }


    Core::Texture* Viewport::GetCurrentColorTarget()
    {
        return m_images[m_imageIndex].Get();
    }


    void Viewport::PrepareBlit()
    {
        FE_PROFILER_ZONE();

        Common::Texture* renderTarget = Common::ImplCast(m_images[m_imageIndex].Get());
        const Core::TextureSubresource subresource = Core::TextureSubresource::CreateWhole(renderTarget->GetDesc());

        Common::SubresourceState state = renderTarget->GetState(subresource);
        if (state.m_layout == Core::BarrierLayout::kRenderTarget
            && Bit::AllSet(state.m_access, Core::BarrierAccessFlags::kRenderTarget)
            && Bit::AllSet(state.m_sync, Core::BarrierSyncFlags::kRenderTarget))
        {
            return;
        }

        Core::TextureBarrierDesc barrier;
        barrier.m_texture = renderTarget;
        barrier.m_subresource = subresource;
        barrier.m_layoutBefore = state.m_layout;
        barrier.m_layoutAfter = Core::BarrierLayout::kRenderTarget;
        barrier.m_accessBefore = state.m_access;
        barrier.m_accessAfter = Core::BarrierAccessFlags::kRenderTarget;
        // Chain the layout transition after the acquire semaphore's color/transfer wait stages.
        barrier.m_syncBefore = state.m_sync | Core::BarrierSyncFlags::kRenderTarget | Core::BarrierSyncFlags::kCopy;
        barrier.m_syncAfter = Core::BarrierSyncFlags::kRenderTarget;
        barrier.m_queueBefore = Core::DeviceQueueType::kGraphics;
        barrier.m_queueAfter = Core::DeviceQueueType::kGraphics;

        ImageMemoryBarrier(m_commandQueue->GetCurrentCommandBuffer(), ImplCast(m_device), barrier);

        state.m_layout = barrier.m_layoutAfter;
        state.m_access = barrier.m_accessAfter;
        state.m_sync = barrier.m_syncAfter;
        state.m_queueType = Core::DeviceQueueType::kGraphics;
        renderTarget->SetState(subresource, state);
    }


    void Viewport::RecordPresent(CommandBuffer* commandBuffer)
    {
        FE_PROFILER_ZONE();

        Common::Texture* renderTarget = Common::ImplCast(m_images[m_imageIndex].Get());
        const Core::TextureSubresource subresource = Core::TextureSubresource::CreateWhole(renderTarget->GetDesc());
        Common::SubresourceState state = renderTarget->GetState(subresource);

        Core::TextureBarrierDesc barrier;
        barrier.m_texture = renderTarget;
        barrier.m_subresource = subresource;
        barrier.m_layoutBefore = state.m_layout;
        barrier.m_layoutAfter = Core::BarrierLayout::kPresentSource;
        barrier.m_accessBefore = state.m_access;
        barrier.m_accessAfter = Core::BarrierAccessFlags::kNone;
        barrier.m_syncBefore = state.m_sync;
        barrier.m_syncAfter = Core::BarrierSyncFlags::kNone;
        barrier.m_queueBefore = Core::DeviceQueueType::kGraphics;
        barrier.m_queueAfter = Core::DeviceQueueType::kGraphics;

        ImageMemoryBarrier(commandBuffer, ImplCast(m_device), barrier);

        state.m_layout = barrier.m_layoutAfter;
        state.m_access = barrier.m_accessAfter;
        state.m_sync = barrier.m_syncAfter;
        state.m_queueType = Core::DeviceQueueType::kGraphics;
        renderTarget->SetState(subresource, state);

        const uint64_t frameIndex = m_commandQueue->GetFrameIndex();
        m_presentSemaphoreIndex = static_cast<uint32_t>(frameIndex % kMaxInFlightFrames);
        const VkPipelineStageFlags stageFlags = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        commandBuffer->EnqueueSemaphoreToWait(m_imageAvailableSemaphores[m_presentSemaphoreIndex].Get(), stageFlags);
        commandBuffer->EnqueueSemaphoreToSignal(m_renderFinishedSemaphores[m_presentSemaphoreIndex].Get());
    }


    void Viewport::QueuePresent(const Core::FenceSyncPoint& completion)
    {
        FE_PROFILER_ZONE();

        m_acquireCompletion[m_presentSemaphoreIndex] = completion;

        const VkSemaphore waitSemaphore = m_renderFinishedSemaphores[m_presentSemaphoreIndex]->GetNative();

        VkPresentInfoKHR presentInfo{};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &waitSemaphore;
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = &m_swapchain;
        presentInfo.pImageIndices = &m_imageIndex;

        VkSwapchainPresentFenceInfoEXT presentFenceInfo{};
        if (m_usesPresentFences)
        {
            WaitForPresent(m_presentSemaphoreIndex);
            VerifyVk(vkResetFences(NativeCast(m_device), 1, &m_presentFences[m_presentSemaphoreIndex]));

            presentFenceInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT;
            presentFenceInfo.swapchainCount = 1;
            presentFenceInfo.pFences = &m_presentFences[m_presentSemaphoreIndex];
            presentInfo.pNext = &presentFenceInfo;
        }

        const VkResult presentResult = m_commandQueue->GetDeviceQueue()->Present(presentInfo);

        // Rejected presents still execute their semaphore waits and signal their fences.
        m_isPresentPending[m_presentSemaphoreIndex] = m_usesPresentFences;
        if (presentResult == VK_SUBOPTIMAL_KHR || presentResult == VK_ERROR_OUT_OF_DATE_KHR)
        {
            m_needsRecreation = true;
        }
        else
        {
            VerifyVk(presentResult);
        }
    }
} // namespace FE::Graphics::Vulkan
