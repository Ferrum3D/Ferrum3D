#pragma once
#include <Graphics/Core/BaseTypes.h>
#include <Graphics/Core/Vulkan/Base/Config.h>
#include <festd/string.h>
#include <festd/vector.h>

namespace FE::Graphics::Vulkan
{
    //! Timestamps of the named zones of a queue, read back after their frame completes and logged as averages over a window
    //! of frames. Enabled with --gpu-timings[=frames]; independent of the Tracy profiler, so it works in any build.
    struct GpuTimings final
    {
        ~GpuTimings();

        void Init(Core::Device* device, Core::DeviceQueueType queueType);
        void Shutdown();

        //! Read back the zones recorded in the slot of the frame, which must have completed, and reset the slot.
        void BeginFrame(VkCommandBuffer commandBuffer, uint64_t frameIndex);
        void BeginZone(VkCommandBuffer commandBuffer, const char* name);
        void EndZone(VkCommandBuffer commandBuffer);

        [[nodiscard]] bool IsEnabled() const
        {
            return m_device != VK_NULL_HANDLE;
        }

    private:
        static constexpr uint32_t kQueriesPerFrame = 4096;

        struct Zone final
        {
            uint32_t m_path = 0;
            uint32_t m_beginQuery = 0;
            uint32_t m_endQuery = 0;
        };

        struct FrameSlot final
        {
            VkQueryPool m_queryPool = VK_NULL_HANDLE;
            festd::vector<Zone> m_zones;
            uint32_t m_queryCount = 0;
            bool m_isRecorded = false;
        };

        //! Total time of a zone path over the frames of the current window.
        struct PathTotal final
        {
            festd::string m_path;
            uint32_t m_depth = 0;
            double m_milliseconds = 0.0;
            double m_maxFrameMilliseconds = 0.0;
            double m_frameMilliseconds = 0.0;
        };

        uint32_t FindPath(uint32_t parent, const char* name);
        void ReadSlot(FrameSlot& slot);
        void LogWindow();

        VkDevice m_device = VK_NULL_HANDLE;
        float m_timestampPeriod = 1.0f;
        uint64_t m_timestampMask = ~0ull;
        uint32_t m_windowFrames = 120;
        uint32_t m_framesInWindow = 0;
        festd::vector<FrameSlot> m_slots;
        FrameSlot* m_currentSlot = nullptr;
        //! Indices into m_zones of the current slot for the zones that are open.
        festd::vector<uint32_t> m_openZones;
        festd::vector<PathTotal> m_paths;
    };
} // namespace FE::Graphics::Vulkan
