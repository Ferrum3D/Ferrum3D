#include <Core/CLI/CommandLine.h>
#include <Graphics/Core/Vulkan/Device.h>
#include <Graphics/Core/Vulkan/GpuTimings.h>
#include <charconv>

namespace FE::Graphics::Vulkan
{
    GpuTimings::~GpuTimings()
    {
        FE_Assert(m_device == VK_NULL_HANDLE, "Shut down GPU timings after joining queue work");
    }


    void GpuTimings::Init(Core::Device* device, const Core::DeviceQueueType queueType)
    {
        if (!Cli::Check("--gpu-timings"))
            return;

        if (const auto value = Cli::GetValue("--gpu-timing-frames"))
        {
            uint32_t frames = 0;
            const auto [end, error] = std::from_chars(value->data(), value->data() + value->size(), frames);
            if (error == std::errc{} && frames > 0)
                m_windowFrames = frames;
        }

        const auto* vkDevice = ImplCast(device);
        const uint32_t familyIndex = vkDevice->GetQueueFamilyIndex(queueType);
        uint32_t familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(vkDevice->GetNativeAdapter(), &familyCount, nullptr);
        festd::inline_vector<VkQueueFamilyProperties> families(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(vkDevice->GetNativeAdapter(), &familyCount, families.data());
        const uint32_t validBits = families[familyIndex].timestampValidBits;
        if (validBits == 0)
        {
            Logger::LogWarning("GPU timings are unavailable: queue timestamps are unsupported");
            return;
        }

        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(vkDevice->GetNativeAdapter(), &properties);
        m_timestampPeriod = properties.limits.timestampPeriod;
        m_timestampMask = validBits >= 64 ? ~0ull : (1ull << validBits) - 1;
        m_device = vkDevice->GetNative();

        m_slots.resize(kMaxInFlightFrames);
        for (FrameSlot& slot : m_slots)
        {
            VkQueryPoolCreateInfo poolInfo{ .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
            poolInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
            poolInfo.queryCount = kQueriesPerFrame;
            VerifyVk(vkCreateQueryPool(m_device, &poolInfo, nullptr, &slot.m_queryPool));
        }

        Logger::LogInfo("GPU timings are logged as averages over {} frames", m_windowFrames);
    }


    void GpuTimings::Shutdown()
    {
        if (m_device == VK_NULL_HANDLE)
            return;

        for (FrameSlot& slot : m_slots)
            vkDestroyQueryPool(m_device, slot.m_queryPool, nullptr);

        m_slots.clear();
        m_device = VK_NULL_HANDLE;
    }


    void GpuTimings::BeginFrame(const VkCommandBuffer commandBuffer, const uint64_t frameIndex)
    {
        if (m_device == VK_NULL_HANDLE)
            return;

        FE_Assert(m_openZones.empty());
        FrameSlot& slot = m_slots[frameIndex % kMaxInFlightFrames];
        if (slot.m_isRecorded)
            ReadSlot(slot);

        vkCmdResetQueryPool(commandBuffer, slot.m_queryPool, 0, kQueriesPerFrame);
        slot.m_zones.clear();
        slot.m_queryCount = 0;
        slot.m_isRecorded = true;
        m_currentSlot = &slot;
    }


    void GpuTimings::BeginZone(const VkCommandBuffer commandBuffer, const char* name)
    {
        if (m_currentSlot == nullptr)
            return;

        FrameSlot& slot = *m_currentSlot;
        const uint32_t parent = m_openZones.empty() ? kInvalidIndex : slot.m_zones[m_openZones.back()].m_path;
        m_openZones.push_back(slot.m_zones.size());

        Zone& zone = slot.m_zones.emplace_back();
        zone.m_path = FindPath(parent, name);
        zone.m_beginQuery = kInvalidIndex;
        zone.m_endQuery = kInvalidIndex;
        if (slot.m_queryCount + 2 > kQueriesPerFrame)
            return;

        zone.m_beginQuery = slot.m_queryCount++;
        zone.m_endQuery = slot.m_queryCount++;
        vkCmdWriteTimestamp2(commandBuffer, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, slot.m_queryPool, zone.m_beginQuery);
    }


    void GpuTimings::EndZone(const VkCommandBuffer commandBuffer)
    {
        if (m_currentSlot == nullptr)
            return;

        FE_Assert(!m_openZones.empty());
        const Zone& zone = m_currentSlot->m_zones[m_openZones.back()];
        m_openZones.pop_back();
        if (zone.m_endQuery != kInvalidIndex)
            vkCmdWriteTimestamp2(commandBuffer,
                                 VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                 m_currentSlot->m_queryPool,
                                 zone.m_endQuery);
    }


    uint32_t GpuTimings::FindPath(const uint32_t parent, const char* name)
    {
        festd::string path;
        if (parent != kInvalidIndex)
        {
            path = m_paths[parent].m_path;
            path.append("/");
        }

        path.append(name);
        for (uint32_t pathIndex = 0; pathIndex < m_paths.size(); ++pathIndex)
        {
            if (m_paths[pathIndex].m_path == path)
                return pathIndex;
        }

        PathTotal& total = m_paths.emplace_back();
        total.m_path = std::move(path);
        total.m_depth = parent == kInvalidIndex ? 0 : m_paths[parent].m_depth + 1;
        return m_paths.size() - 1;
    }


    void GpuTimings::ReadSlot(FrameSlot& slot)
    {
        slot.m_isRecorded = false;
        if (slot.m_queryCount == 0)
            return;

        festd::inline_vector<uint64_t, 256> timestamps(slot.m_queryCount);
        const VkResult result = vkGetQueryPoolResults(m_device,
                                                      slot.m_queryPool,
                                                      0,
                                                      slot.m_queryCount,
                                                      timestamps.size() * sizeof(uint64_t),
                                                      timestamps.data(),
                                                      sizeof(uint64_t),
                                                      VK_QUERY_RESULT_64_BIT);
        if (result != VK_SUCCESS)
            return;

        for (PathTotal& total : m_paths)
            total.m_frameMilliseconds = 0.0;

        const double millisecondsPerTick = static_cast<double>(m_timestampPeriod) * 1e-6;
        for (const Zone& zone : slot.m_zones)
        {
            if (zone.m_endQuery == kInvalidIndex)
                continue;

            const uint64_t ticks = (timestamps[zone.m_endQuery] - timestamps[zone.m_beginQuery]) & m_timestampMask;
            m_paths[zone.m_path].m_frameMilliseconds += static_cast<double>(ticks) * millisecondsPerTick;
        }

        for (PathTotal& total : m_paths)
        {
            total.m_milliseconds += total.m_frameMilliseconds;
            total.m_maxFrameMilliseconds = Math::Max(total.m_maxFrameMilliseconds, total.m_frameMilliseconds);
        }

        if (++m_framesInWindow >= m_windowFrames)
            LogWindow();
    }


    void GpuTimings::LogWindow()
    {
        Logger::LogInfo("GPU timings over {} frames (average us / max us per frame):", m_framesInWindow);
        for (PathTotal& total : m_paths)
        {
            const double average = total.m_milliseconds / m_framesInWindow;
            if (total.m_maxFrameMilliseconds > 0.0)
            {
                Logger::LogInfo("GPU {} / {} {}{}",
                                static_cast<uint32_t>(average * 1000.0 + 0.5),
                                static_cast<uint32_t>(total.m_maxFrameMilliseconds * 1000.0 + 0.5),
                                festd::string(total.m_depth * 2, ' ').c_str(),
                                total.m_path.c_str());
            }

            total.m_milliseconds = 0.0;
            total.m_maxFrameMilliseconds = 0.0;
        }

        m_framesInWindow = 0;
    }
} // namespace FE::Graphics::Vulkan
