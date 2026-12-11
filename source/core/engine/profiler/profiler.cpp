#include "pch.h"

#include "profiler.h"


#if defined(ENG_PROFILING_ENABLED)
#include "core/utils/hash.h"

#include <bit>
#include <limits>


namespace eng
{
    static PFN_vkCmdBeginDebugUtilsLabelEXT vkCmdBeginDebugUtilsLabel = nullptr;
    static PFN_vkCmdEndDebugUtilsLabelEXT vkCmdEndDebugUtilsLabel = nullptr;

    static constexpr VkQueryPipelineStatisticFlags PIPELINE_STATS_QUERY_FLAGS =
        VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT |
        VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT |
        VK_QUERY_PIPELINE_STATISTIC_CLIPPING_PRIMITIVES_BIT |
        VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT |
        VK_QUERY_PIPELINE_STATISTIC_COMPUTE_SHADER_INVOCATIONS_BIT;

    static_assert(std::popcount(PIPELINE_STATS_QUERY_FLAGS) == PIPELINE_STAT_COUNT);


    static void AddPipelineStats(PipelineStats& dst, const PipelineStats& src)
    {
        for (uint32_t i = 0; i < PIPELINE_STAT_COUNT; ++i) {
            dst[i] += src[i];
        }
    }


    void PassStats::History::Push(float sample)
    {
        samples[head] = sample;
        head = (head + 1) % HISTORY_SIZE;
        count = std::min(count + 1, HISTORY_SIZE);

        float sum = 0.f;
        min = std::numeric_limits<float>::max();
        max = std::numeric_limits<float>::lowest();

        for (uint32_t i = 0; i < count; ++i) {
            sum += samples[i];
            min = std::min(min, samples[i]);
            max = std::max(max, samples[i]);
        }

        avg = sum / static_cast<float>(count);
    }


    float PassStats::History::GetSample(uint32_t idx) const
    {
        CORE_ASSERT(idx < count);

        const uint32_t oldestIdx = count < HISTORY_SIZE ? 0 : head;
        return samples[(oldestIdx + idx) % HISTORY_SIZE];
    }


    void PassStats::AddFrame(const FrameSample& frame)
    {
        ++m_frameCount;
        m_droppedScopeCount = frame.droppedScopeCount;

        m_framePipelineStats = frame.pipelineStats;
        m_isFramePipelineStatsValid = frame.isPipelineStatsValid;

        m_frameKeys.clear();
        m_rootKeys.clear();

        for (const ScopeSample& scope : frame.scopes) {
            Node& node = m_nodes[scope.key];

            if (node.lastSeenFrame != m_frameCount) {
                node.lastSeenFrame = m_frameCount;
                node.name = scope.name;
                node.color = scope.color;
                node.children.clear();

                node.frameCpuMs = 0.f;
                node.frameGpuMs = 0.f;
                node.framePipelineStats = {};
                node.isFrameGpuValid = true;
                node.isFramePipelineStatsValid = true;

                m_frameKeys.push_back(scope.key);

                if (scope.IsRoot()) {
                    m_rootKeys.push_back(scope.key);
                } else {
                    m_nodes[scope.parentKey].children.push_back(scope.key);
                }
            }

            node.frameCpuMs += scope.cpuMs;
            node.frameGpuMs += scope.gpuMs;
            AddPipelineStats(node.framePipelineStats, scope.pipelineStats);

            node.isFrameGpuValid = node.isFrameGpuValid && scope.isGpuValid;
            node.isFramePipelineStatsValid = node.isFramePipelineStatsValid && scope.isPipelineStatsValid;
        }

        for (uint64_t key : m_frameKeys) {
            Node& node = m_nodes[key];

            node.cpu.Push(node.frameCpuMs);

            if (node.isFrameGpuValid) {
                node.gpu.Push(node.frameGpuMs);
            }

            node.pipelineStats = node.framePipelineStats;
            node.isPipelineStatsValid = node.isFramePipelineStatsValid;
        }

        float gpuFrameTimeMs = 0.f;
        bool isGpuFrameTimeValid = !m_rootKeys.empty();

        for (uint64_t key : m_rootKeys) {
            const Node& node = m_nodes[key];

            gpuFrameTimeMs += node.frameGpuMs;
            isGpuFrameTimeValid = isGpuFrameTimeValid && node.isFrameGpuValid;
        }

        if (isGpuFrameTimeValid) {
            m_gpuFrameTime.Push(gpuFrameTimeMs);
        }

        std::erase_if(m_nodes, [this](const auto& item) {
            return m_frameCount - item.second.lastSeenFrame > HISTORY_SIZE;
        });
    }


    void PassStats::AddFrameTime(float frameTimeMs)
    {
        m_cpuFrameTime.Push(frameTimeMs);
    }


    void PassStats::Clear()
    {
        m_nodes = {};
        m_rootKeys = {};
        m_frameKeys = {};
        m_cpuFrameTime = {};
        m_gpuFrameTime = {};
        m_framePipelineStats = {};
        m_frameCount = 0;
        m_droppedScopeCount = 0;
        m_isFramePipelineStatsValid = false;
    }


    std::span<const uint64_t> PassStats::GetRootKeys() const
    {
        return m_rootKeys;
    }


    const PassStats::Node* PassStats::FindNode(uint64_t key) const
    {
        const auto it = m_nodes.find(key);
        return it != m_nodes.cend() ? &it->second : nullptr;
    }


    const PassStats::History& PassStats::GetCpuFrameTimeHistory() const
    {
        return m_cpuFrameTime;
    }


    const PassStats::History& PassStats::GetGpuFrameTimeHistory() const
    {
        return m_gpuFrameTime;
    }


    const PipelineStats& PassStats::GetFramePipelineStats() const
    {
        return m_framePipelineStats;
    }


    bool PassStats::IsFramePipelineStatsValid() const
    {
        return m_isFramePipelineStatsValid;
    }



    uint32_t PassStats::GetDroppedScopeCount() const
    {
        return m_droppedScopeCount;
    }


    Profiler& Profiler::Instance()
    {
        static Profiler profiler;
        return profiler;
    }


    Profiler::~Profiler()
    {
        Destroy();
    }


    Profiler& Profiler::Create(vkn::Device* pDevice, bool isPipelineStatsQueryEnabled)
    {
        if (IsCreated()) {
            CORE_LOG_WARN("Recreation of profiler");
            Destroy();
        }

        CORE_ASSERT(pDevice && pDevice->IsCreated());

        vkn::PhysicalDevice& physDevice = pDevice->GetPhysDevice();
        vkn::Instance& inst = physDevice.GetInstance();

        if (vkCmdBeginDebugUtilsLabel == nullptr) {
            vkCmdBeginDebugUtilsLabel = (PFN_vkCmdBeginDebugUtilsLabelEXT)inst.GetProcAddr("vkCmdBeginDebugUtilsLabelEXT");
        }

        if (vkCmdEndDebugUtilsLabel == nullptr) {
            vkCmdEndDebugUtilsLabel = (PFN_vkCmdEndDebugUtilsLabelEXT)inst.GetProcAddr("vkCmdEndDebugUtilsLabelEXT");
        }

        const uint32_t queueFamilyIdx = pDevice->GetQueue().GetFamilyIndex();

        // Tracy
        vkn::CmdPoolCreateInfo cmdPoolCreateInfo = {};
        cmdPoolCreateInfo.pDevice = pDevice;
        cmdPoolCreateInfo.queueFamilyIndex = queueFamilyIdx;
        cmdPoolCreateInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cmdPoolCreateInfo.size = 1;

        m_tracyCmdPool.Create(cmdPoolCreateInfo).SetDebugName("PROFILER_CMD_POOL");
        CORE_ASSERT(m_tracyCmdPool.IsCreated());

        m_pTracyCmdBuffer = m_tracyCmdPool.AllocCmdBuffer(VK_COMMAND_BUFFER_LEVEL_PRIMARY);
        m_pTracyCmdBuffer->SetDebugName("PROFILER_CMD_BUFFER");

        m_tracyCtx = TracyVkContext(physDevice.Get(), pDevice->Get(), pDevice->GetQueue().Get(), m_pTracyCmdBuffer->Get());
        CORE_ASSERT_MSG(m_tracyCtx != nullptr, "Failed to create Tracy Vulkan context");

        const char* pContextName = "Vulkan Queue";
        TracyVkContextName(m_tracyCtx, pContextName, strlen(pContextName));

        // Pass timings
        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physDevice.Get(), &queueFamilyCount, nullptr);

        std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(physDevice.Get(), &queueFamilyCount, queueFamilies.data());

        CORE_ASSERT(queueFamilyIdx < queueFamilyCount);
        const uint32_t timestampValidBits = queueFamilies[queueFamilyIdx].timestampValidBits;

        if (timestampValidBits >= 64) {
            m_timestampMask = std::numeric_limits<uint64_t>::max();
        } else if (timestampValidBits > 0) {
            m_timestampMask = (1ull << timestampValidBits) - 1;
        } else {
            m_timestampMask = 0;
        }

        m_timestampPeriodNs = physDevice.GetProperties().properties.limits.timestampPeriod;

        if (IsGpuTimingSupported()) {
            vkn::QueryCreateInfo queryPoolCreateInfo = {};
            queryPoolCreateInfo.pDevice = pDevice;
            queryPoolCreateInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
            queryPoolCreateInfo.queryCount = 2 * MAX_SCOPES_PER_FRAME;

            m_queryPool.Create(queryPoolCreateInfo).SetDebugName("PROFILER_QUERY_POOL");
            CORE_ASSERT(m_queryPool.IsCreated());
        } else {
            CORE_LOG_WARN("Profiler: the queue doesn't support timestamps, GPU pass timings are disabled");
        }

        if (isPipelineStatsQueryEnabled) {
            const VkQueueFlags queueFlags = queueFamilies[queueFamilyIdx].queueFlags;
            CORE_ASSERT_MSG((queueFlags & VK_QUEUE_GRAPHICS_BIT) && (queueFlags & VK_QUEUE_COMPUTE_BIT),
                "Graphics and compute pipeline statistics need a graphics and compute queue");

            vkn::QueryCreateInfo pipelineStatsPoolCreateInfo = {};
            pipelineStatsPoolCreateInfo.pDevice = pDevice;
            pipelineStatsPoolCreateInfo.queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS;
            pipelineStatsPoolCreateInfo.pipelineStatistics = PIPELINE_STATS_QUERY_FLAGS;
            pipelineStatsPoolCreateInfo.queryCount = MAX_SEGMENTS_PER_FRAME;

            m_pipelineStatsQueryPool.Create(pipelineStatsPoolCreateInfo).SetDebugName("PROFILER_PIPELINE_STATS_QUERY_POOL");
            CORE_ASSERT(m_pipelineStatsQueryPool.IsCreated());
        } else {
            CORE_LOG_WARN("Profiler: pipelineStatisticsQuery device feature isn't enabled, pass pipeline statistics are disabled");
        }

        m_scopes.reserve(MAX_SCOPES_PER_FRAME);

        return *this;
    }


    Profiler& Profiler::Destroy()
    {
        if (!IsCreated()) {
            return *this;
        }

        TracyVkDestroy(m_tracyCtx);
        m_tracyCtx = nullptr;

        m_tracyCmdPool.FreeCmdBuffer(*m_pTracyCmdBuffer);
        m_pTracyCmdBuffer = nullptr;
        m_tracyCmdPool.Destroy();

        m_queryPool.Destroy();
        m_pipelineStatsQueryPool.Destroy();

        m_pFrameCmdBuffer = nullptr;

        m_scopes = {};
        m_openScopeIndices = {};
        m_queryResults = {};
        m_pipelineStatsResults = {};
        m_scopeSamples = {};
        m_segmentStatsPrefixSums = {};
        m_segmentUnavailablePrefixCounts = {};

        m_passStats.Clear();

        m_lastFrameBeginTime = {};
        m_timestampMask = 0;
        m_timestampPeriodNs = 0.f;
        m_frameDroppedScopeCount = 0;
        m_segmentCount = 0;
        m_hasPendingFrame = false;

        return *this;
    }


    Profiler& Profiler::BeginFrame(vkn::CmdBuffer& cmd)
    {
        CORE_ASSERT(IsCreated());
        CORE_ASSERT_MSG(m_pFrameCmdBuffer == nullptr, "Profiler frame is already started");
        CORE_ASSERT_MSG(!cmd.IsRenderingStarted(), "Profiler frame must be begun outside of a render pass");

        const Clock::time_point frameBeginTime = Clock::now();

        if (m_lastFrameBeginTime != Clock::time_point{}) {
            m_passStats.AddFrameTime(std::chrono::duration<float, std::milli>(frameBeginTime - m_lastFrameBeginTime).count());
        }

        m_lastFrameBeginTime = frameBeginTime;

        ResolvePendingFrame();

        m_scopes.clear();
        m_openScopeIndices.clear();
        m_frameDroppedScopeCount = 0;
        m_segmentCount = 0;

        if (IsGpuTimingSupported()) {
            cmd.CmdResetQueryPool(m_queryPool);
        }

        if (IsPipelineStatsSupported()) {
            cmd.CmdResetQueryPool(m_pipelineStatsQueryPool);
        }

        m_pFrameCmdBuffer = &cmd;

        // The first segment covers the frame till its first scope
        SplitPipelineStatsSegment(cmd);

        return *this;
    }


    Profiler& Profiler::EndFrame(vkn::CmdBuffer& cmd)
    {
        CORE_ASSERT(IsCreated());
        CORE_ASSERT_MSG(m_pFrameCmdBuffer == &cmd, "Profiler frame is ended with another command buffer");
        CORE_ASSERT_MSG(m_openScopeIndices.empty(), "Profiler frame is ended with %zu open scopes", m_openScopeIndices.size());
        CORE_ASSERT_MSG(!cmd.IsRenderingStarted(), "Profiler frame must be ended outside of a render pass");

        if (IsPipelineStatsSupported()) {
            CORE_ASSERT(m_segmentCount > 0);
            cmd.CmdEndQuery(m_pipelineStatsQueryPool, m_segmentCount - 1);
        }

        TracyVkCollect(m_tracyCtx, cmd.Get());

        m_pFrameCmdBuffer = nullptr;
        m_hasPendingFrame = true;

        return *this;
    }


    bool Profiler::BeginScope(vkn::CmdBuffer& cmd, std::string_view name, uint32_t color)
    {
        CORE_ASSERT(IsCreated());
        VK_ASSERT_MSG(cmd.IsStarted(), "Attempt to begin profiler scope within not started command buffer: %s", cmd.GetDebugName().data());

        VkDebugUtilsLabelEXT dbgLabel = {};
        dbgLabel.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
        dbgLabel.pLabelName = name.data();
        dbgLabel.color[0] = static_cast<float>((color >> 16) & 0xFF) / 255.f;
        dbgLabel.color[1] = static_cast<float>((color >> 8) & 0xFF)  / 255.f;
        dbgLabel.color[2] = static_cast<float>(color & 0xFF)         / 255.f;
        dbgLabel.color[3] = 1.f;

        vkCmdBeginDebugUtilsLabel(cmd.Get(), &dbgLabel);

        if (m_pFrameCmdBuffer != &cmd) {
            return false;
        }

        if (m_scopes.size() >= MAX_SCOPES_PER_FRAME) {
            ++m_frameDroppedScopeCount;
            return false;
        }

        const uint64_t parentKey = m_openScopeIndices.empty() ? 0 : m_scopes[m_openScopeIndices.back()].key;

        const uint32_t scopeIdx = static_cast<uint32_t>(m_scopes.size());

        HashBuilder keyBuilder;
        keyBuilder.AddValue(parentKey);
        keyBuilder.AddValue(name);

        Scope& scope = m_scopes.emplace_back();
        scope.key = keyBuilder.Value();
        scope.parentKey = parentKey;
        scope.color = color;

        const size_t nameLength = std::min(name.size(), sizeof(scope.name) - 1);
        memcpy(scope.name, name.data(), nameLength);
        scope.name[nameLength] = '\0';

        m_openScopeIndices.push_back(scopeIdx);

        // Split before the begin timestamp, so the query switch isn't timed as a part of the scope
        scope.firstSegment = SplitPipelineStatsSegment(cmd);
        scope.endSegment = INVALID_SEGMENT;

        if (IsGpuTimingSupported()) {
            cmd.CmdWriteTimestamp(m_queryPool, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 2 * scopeIdx);
        }

        scope.cpuBegin = Clock::now();

        return true;
    }


    void Profiler::EndScope(vkn::CmdBuffer& cmd, bool isTimed)
    {
        CORE_ASSERT(IsCreated());
        VK_ASSERT_MSG(cmd.IsStarted(), "Attempt to end profiler scope within not started command buffer: %s", cmd.GetDebugName().data());

        if (isTimed) {
            CORE_ASSERT_MSG(m_pFrameCmdBuffer == &cmd, "Timed profiler scope is ended with another command buffer");
            CORE_ASSERT_MSG(!m_openScopeIndices.empty(), "Timed profiler scope is ended without being begun");

            const uint32_t scopeIdx = m_openScopeIndices.back();
            m_openScopeIndices.pop_back();

            m_scopes[scopeIdx].cpuEnd = Clock::now();

            if (IsGpuTimingSupported()) {
                cmd.CmdWriteTimestamp(m_queryPool, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 2 * scopeIdx + 1);
            }

            m_scopes[scopeIdx].endSegment = SplitPipelineStatsSegment(cmd);
        }

        vkCmdEndDebugUtilsLabel(cmd.Get());
    }


    const PassStats& Profiler::GetPassStats() const
    {
        return m_passStats;
    }


    TracyVkCtx Profiler::GetTracyCtx() const
    {
        CORE_ASSERT(IsCreated());
        return m_tracyCtx;
    }


    bool Profiler::IsGpuTimingSupported() const
    {
        return m_timestampMask != 0;
    }


    bool Profiler::IsPipelineStatsSupported() const
    {
        return m_pipelineStatsQueryPool.IsCreated();
    }


    bool Profiler::IsCreated() const
    {
        return m_tracyCtx != nullptr;
    }


    void Profiler::ResolvePendingFrame()
    {
        if (!m_hasPendingFrame) {
            return;
        }

        m_hasPendingFrame = false;

        const uint32_t queryCount = 2 * static_cast<uint32_t>(m_scopes.size());
        const bool hasGpuTimings = IsGpuTimingSupported() && queryCount > 0;

        if (hasGpuTimings) {
            m_queryResults.assign(queryCount, QueryResult{});

            m_queryPool.GetResults(0, queryCount, queryCount * sizeof(QueryResult), m_queryResults.data(), sizeof(QueryResult),
                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        }

        const bool hasPipelineStats = IsPipelineStatsSupported() && m_segmentCount > 0;

        if (hasPipelineStats) {
            m_pipelineStatsResults.assign(m_segmentCount, PipelineStatsQueryResult{});

            m_pipelineStatsQueryPool.GetResults(0, m_segmentCount, m_segmentCount * sizeof(PipelineStatsQueryResult),
                m_pipelineStatsResults.data(), sizeof(PipelineStatsQueryResult), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);

            m_segmentStatsPrefixSums.assign(m_segmentCount + 1, PipelineStats{});
            m_segmentUnavailablePrefixCounts.assign(m_segmentCount + 1, 0);

            for (uint32_t i = 0; i < m_segmentCount; ++i) {
                const PipelineStatsQueryResult& result = m_pipelineStatsResults[i];

                m_segmentStatsPrefixSums[i + 1] = m_segmentStatsPrefixSums[i];
                AddPipelineStats(m_segmentStatsPrefixSums[i + 1], result.stats);

                m_segmentUnavailablePrefixCounts[i + 1] = m_segmentUnavailablePrefixCounts[i] + (result.availability != 0 ? 0 : 1);
            }
        }

        m_scopeSamples.clear();

        for (size_t i = 0; i < m_scopes.size(); ++i) {
            const Scope& scope = m_scopes[i];

            ScopeSample& sample = m_scopeSamples.emplace_back();
            sample.key = scope.key;
            sample.parentKey = scope.parentKey;
            sample.name = scope.name;
            sample.color = scope.color;
            sample.cpuMs = std::chrono::duration<float, std::milli>(scope.cpuEnd - scope.cpuBegin).count();
            sample.gpuMs = 0.f;
            sample.pipelineStats = {};
            sample.isGpuValid = false;
            sample.isPipelineStatsValid = hasPipelineStats && SumPipelineStats(scope.firstSegment, scope.endSegment, sample.pipelineStats);

            if (hasGpuTimings) {
                const QueryResult& begin = m_queryResults[2 * i];
                const QueryResult& end = m_queryResults[2 * i + 1];

                if (begin.availability != 0 && end.availability != 0) {
                    const uint64_t ticks = (end.timestamp - begin.timestamp) & m_timestampMask;

                    sample.gpuMs = static_cast<float>(static_cast<double>(ticks) * m_timestampPeriodNs * 1e-6);
                    sample.isGpuValid = true;
                }
            }
        }

        FrameSample frame = {};
        frame.scopes = m_scopeSamples;
        frame.isPipelineStatsValid = hasPipelineStats && SumPipelineStats(0, m_segmentCount, frame.pipelineStats);
        frame.droppedScopeCount = m_frameDroppedScopeCount;

        m_passStats.AddFrame(frame);
    }


    uint32_t Profiler::SplitPipelineStatsSegment(vkn::CmdBuffer& cmd)
    {
        // Pipeline statistics queries can't be nested and one begun outside of a render pass must end outside of it
        if (!IsPipelineStatsSupported() || cmd.IsRenderingStarted()) {
            return INVALID_SEGMENT;
        }

        CORE_ASSERT(m_segmentCount < MAX_SEGMENTS_PER_FRAME);

        if (m_segmentCount > 0) {
            cmd.CmdEndQuery(m_pipelineStatsQueryPool, m_segmentCount - 1);
        }

        cmd.CmdBeginQuery(m_pipelineStatsQueryPool, m_segmentCount);

        return m_segmentCount++;
    }


    bool Profiler::SumPipelineStats(uint32_t firstSegment, uint32_t endSegment, PipelineStats& outStats) const
    {
        if (firstSegment == INVALID_SEGMENT || endSegment == INVALID_SEGMENT) {
            return false;
        }

        CORE_ASSERT(firstSegment <= endSegment && endSegment < m_segmentStatsPrefixSums.size());

        if (m_segmentUnavailablePrefixCounts[endSegment] != m_segmentUnavailablePrefixCounts[firstSegment]) {
            return false;
        }

        const PipelineStats& endSum = m_segmentStatsPrefixSums[endSegment];
        const PipelineStats& firstSum = m_segmentStatsPrefixSums[firstSegment];

        for (uint32_t i = 0; i < PIPELINE_STAT_COUNT; ++i) {
            outStats[i] = endSum[i] - firstSum[i];
        }

        return true;
    }


    GpuMarker::GpuMarker(vkn::CmdBuffer& cmd, std::string_view name, uint32_t color)
        : m_cmdBuf(cmd), m_isTimed(Profiler::Instance().BeginScope(cmd, name, color))
    {
    }


    GpuMarker::~GpuMarker()
    {
        Profiler::Instance().EndScope(m_cmdBuf, m_isTimed);
    }


    void SetName(tracy::ScopedZone& marker, std::string_view name)
    {
        ZoneNameV(marker, name.data(), name.size());
    }
}
#endif
