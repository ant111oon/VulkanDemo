#include "pch.h"

#include "profiler.h"


#if defined(ENG_PROFILING_ENABLED)
#include "core/utils/hash.h"

#include <limits>


namespace eng
{
    static PFN_vkCmdBeginDebugUtilsLabelEXT vkCmdBeginDebugUtilsLabel = nullptr;
    static PFN_vkCmdEndDebugUtilsLabelEXT vkCmdEndDebugUtilsLabel = nullptr;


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


    void PassStats::AddFrame(std::span<const ScopeSample> scopes, uint32_t droppedScopeCount)
    {
        ++m_frameCount;
        m_droppedScopeCount = droppedScopeCount;

        m_frameKeys.clear();
        m_rootKeys.clear();

        for (const ScopeSample& scope : scopes) {
            Node& node = m_nodes[scope.key];

            if (node.lastSeenFrame != m_frameCount) {
                node.lastSeenFrame = m_frameCount;
                node.name = scope.name;
                node.color = scope.color;
                node.children.clear();

                node.frameCpuMs = 0.f;
                node.frameGpuMs = 0.f;
                node.isFrameGpuValid = true;

                m_frameKeys.push_back(scope.key);

                if (scope.IsRoot()) {
                    m_rootKeys.push_back(scope.key);
                } else {
                    m_nodes[scope.parentKey].children.push_back(scope.key);
                }
            }

            node.frameCpuMs += scope.cpuMs;
            node.frameGpuMs += scope.gpuMs;
            node.isFrameGpuValid = node.isFrameGpuValid && scope.isGpuValid;
        }

        for (uint64_t key : m_frameKeys) {
            Node& node = m_nodes[key];

            node.cpu.Push(node.frameCpuMs);

            if (node.isFrameGpuValid) {
                node.gpu.Push(node.frameGpuMs);
            }
        }

        std::erase_if(m_nodes, [this](const auto& item) {
            return m_frameCount - item.second.lastSeenFrame > HISTORY_SIZE;
        });
    }


    void PassStats::AddFrameTime(float frameTimeMs)
    {
        m_frameTime.Push(frameTimeMs);
    }


    void PassStats::Clear()
    {
        m_nodes = {};
        m_rootKeys = {};
        m_frameKeys = {};
        m_frameTime = {};
        m_frameCount = 0;
        m_droppedScopeCount = 0;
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


    const PassStats::History& PassStats::GetFrameTimeHistory() const
    {
        return m_frameTime;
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


    Profiler& Profiler::Create(vkn::Device* pDevice)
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

        m_pFrameCmdBuffer = nullptr;

        m_scopes = {};
        m_openScopeIndices = {};
        m_queryResults = {};
        m_scopeSamples = {};

        m_passStats.Clear();

        m_lastFrameBeginTime = {};
        m_timestampMask = 0;
        m_timestampPeriodNs = 0.f;
        m_frameDroppedScopeCount = 0;
        m_hasPendingFrame = false;

        return *this;
    }


    Profiler& Profiler::BeginFrame(vkn::CmdBuffer& cmd)
    {
        CORE_ASSERT(IsCreated());
        CORE_ASSERT_MSG(m_pFrameCmdBuffer == nullptr, "Profiler frame is already started");

        const Clock::time_point frameBeginTime = Clock::now();

        if (m_lastFrameBeginTime != Clock::time_point{}) {
            m_passStats.AddFrameTime(std::chrono::duration<float, std::milli>(frameBeginTime - m_lastFrameBeginTime).count());
        }

        m_lastFrameBeginTime = frameBeginTime;

        ResolvePendingFrame();

        m_scopes.clear();
        m_openScopeIndices.clear();
        m_frameDroppedScopeCount = 0;

        if (IsGpuTimingSupported()) {
            cmd.CmdResetQueryPool(m_queryPool);
        }

        m_pFrameCmdBuffer = &cmd;

        return *this;
    }


    Profiler& Profiler::EndFrame(vkn::CmdBuffer& cmd)
    {
        CORE_ASSERT(IsCreated());
        CORE_ASSERT_MSG(m_pFrameCmdBuffer == &cmd, "Profiler frame is ended with another command buffer");
        CORE_ASSERT_MSG(m_openScopeIndices.empty(), "Profiler frame is ended with %zu open scopes", m_openScopeIndices.size());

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
            sample.isGpuValid = false;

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

        m_passStats.AddFrame(m_scopeSamples, m_frameDroppedScopeCount);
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
