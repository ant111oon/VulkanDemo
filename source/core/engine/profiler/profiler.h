#pragma once

#include <array>
#include <cstdint>
#include <string_view>


#if defined(ENG_PROFILING_ENABLED)
#include "render/core/vulkan/vk_cmd.h"
#include "render/core/vulkan/vk_query.h"

#include <chrono>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <tracy/Tracy.hpp>
#include <tracy/TracyVulkan.hpp>

#include "core/core.h"


namespace eng
{
    enum PipelineStatID : uint32_t
    {
        PIPELINE_STAT_IA_PRIMITIVES,
        PIPELINE_STAT_VS_INVOCATIONS,
        PIPELINE_STAT_CLIPPING_PRIMITIVES,
        PIPELINE_STAT_FS_INVOCATIONS,
        PIPELINE_STAT_CS_INVOCATIONS,

        PIPELINE_STAT_COUNT,
    };

    using PipelineStats = std::array<uint64_t, PIPELINE_STAT_COUNT>;


    struct ScopeSample
    {
        bool IsRoot() const { return parentKey == 0; }

        uint64_t key;
        uint64_t parentKey;

        std::string_view name;
        uint32_t color;

        float cpuMs;
        float gpuMs;

        PipelineStats pipelineStats;

        bool isGpuValid;
        bool isPipelineStatsValid;
    };


    struct FrameSample
    {
        std::span<const ScopeSample> scopes;

        PipelineStats pipelineStats;
        bool isPipelineStatsValid;

        uint32_t droppedScopeCount;
    };


    class PassStats
    {
    public:
        static constexpr uint32_t HISTORY_SIZE = 256;

        struct History
        {
            void Push(float sample);

            float GetSample(uint32_t idx) const;

            std::array<float, HISTORY_SIZE> samples = {};
            uint32_t count = 0;
            uint32_t head = 0;

            float avg = 0.f;
            float min = 0.f;
            float max = 0.f;
        };

        struct Node
        {
            std::string name;
            std::vector<uint64_t> children;

            History cpu;
            History gpu;

            // The last frame's ones. Not valid if any of the pass boundaries is inside a render pass:
            // pipeline statistics queries can't be split there.
            PipelineStats pipelineStats = {};

            uint64_t lastSeenFrame = 0;
            uint32_t color = 0;

            PipelineStats framePipelineStats = {};
            float frameCpuMs = 0.f;
            float frameGpuMs = 0.f;

            bool isPipelineStatsValid = false;

            bool isFrameGpuValid = false;
            bool isFramePipelineStatsValid = false;
        };

    public:
        void AddFrame(const FrameSample& frame);
        void AddFrameTime(float frameTimeMs);

        void Clear();

        std::span<const uint64_t> GetRootKeys() const;
        const Node* FindNode(uint64_t key) const;

        const History& GetCpuFrameTimeHistory() const;
        const History& GetGpuFrameTimeHistory() const;

        const PipelineStats& GetFramePipelineStats() const;
        bool IsFramePipelineStatsValid() const;

        // Scopes of the last added frame that were not profiled because of the per frame scope limit
        uint32_t GetDroppedScopeCount() const;

    private:
        std::unordered_map<uint64_t, Node> m_nodes;
        std::vector<uint64_t> m_rootKeys;
        std::vector<uint64_t> m_frameKeys;

        History m_cpuFrameTime;
        History m_gpuFrameTime;

        PipelineStats m_framePipelineStats = {};

        uint64_t m_frameCount = 0;
        uint32_t m_droppedScopeCount = 0;

        bool m_isFramePipelineStatsValid = false;
    };


    class Profiler
    {
    public:
        static constexpr uint32_t MAX_SCOPES_PER_FRAME = 1024;

    public:
        static Profiler& Instance();

    public:
        ENG_DECL_CLASS_NO_COPIABLE(Profiler);
        ENG_DECL_CLASS_NO_MOVABLE(Profiler);

        ~Profiler();

        Profiler& Create(vkn::Device* pDevice, bool isPipelineStatsQueryEnabled);
        Profiler& Destroy();

        // The GPU must have finished the previously profiled frame: its timings are read back here.
        // Must be called outside of a render pass.
        Profiler& BeginFrame(vkn::CmdBuffer& cmd);
        // All the frame's scopes must be closed. Must be called outside of a render pass.
        Profiler& EndFrame(vkn::CmdBuffer& cmd);

        // Opens a debug label. Returns true if the scope is also timed: cmd is the frame command buffer and
        // MAX_SCOPES_PER_FRAME isn't reached. The returned value must be passed to EndScope().
        // If pipeline statistics are supported, the frame is split into pipeline statistics queries at every timed scope
        // boundary outside of a render pass, which adds some GPU work between passes.
        bool BeginScope(vkn::CmdBuffer& cmd, std::string_view name, uint32_t color);
        void EndScope(vkn::CmdBuffer& cmd, bool isTimed);

        const PassStats& GetPassStats() const;

        TracyVkCtx GetTracyCtx() const;

        bool IsGpuTimingSupported() const;
        bool IsPipelineStatsSupported() const;
        bool IsCreated() const;

    private:
        using Clock = std::chrono::steady_clock;

        struct Scope
        {
            bool IsRoot() const { return parentKey == 0; }

            uint64_t key;
            uint64_t parentKey;

            Clock::time_point cpuBegin;
            Clock::time_point cpuEnd;

            uint32_t firstSegment;
            uint32_t endSegment;

            uint32_t color;

            char name[64];
        };

        struct QueryResult
        {
            uint64_t timestamp;
            uint64_t availability;
        };

        struct PipelineStatsQueryResult
        {
            PipelineStats stats;
            uint64_t availability;
        };

        static constexpr uint32_t INVALID_SEGMENT = UINT32_MAX;
        static constexpr uint32_t MAX_SEGMENTS_PER_FRAME = 2 * MAX_SCOPES_PER_FRAME + 1;

    private:
        Profiler() = default;

        void ResolvePendingFrame();

        // Ends the current pipeline statistics segment and begins the next one. Returns the new segment index or
        // INVALID_SEGMENT if the segments can't be split: pipeline statistics aren't supported or rendering is started.
        uint32_t SplitPipelineStatsSegment(vkn::CmdBuffer& cmd);
        
        // Sums the statistics of segments [firstSegment, endSegment) of the resolved frame. Returns false if any of them is unavailable.
        bool SumPipelineStats(uint32_t firstSegment, uint32_t endSegment, PipelineStats& outStats) const;

    private:
        vkn::CmdPool m_tracyCmdPool;
        vkn::CmdBuffer* m_pTracyCmdBuffer = nullptr;
        TracyVkCtx m_tracyCtx = nullptr;

        vkn::QueryPool m_queryPool;
        vkn::QueryPool m_pipelineStatsQueryPool;

        vkn::CmdBuffer* m_pFrameCmdBuffer = nullptr;

        std::vector<Scope> m_scopes;
        std::vector<uint32_t> m_openScopeIndices;
        std::vector<QueryResult> m_queryResults;
        std::vector<PipelineStatsQueryResult> m_pipelineStatsResults;
        std::vector<ScopeSample> m_scopeSamples;

        std::vector<PipelineStats> m_segmentStatsPrefixSums;
        std::vector<uint32_t> m_segmentUnavailablePrefixCounts;

        PassStats m_passStats;

        Clock::time_point m_lastFrameBeginTime = {};

        uint64_t m_timestampMask = 0; // 0 if the queue doesn't support timestamps
        float m_timestampPeriodNs = 0.f;

        uint32_t m_frameDroppedScopeCount = 0;
        uint32_t m_segmentCount = 0;

        bool m_hasPendingFrame = false;
    };


    class GpuMarker
    {
    public:
        GpuMarker(vkn::CmdBuffer& cmd, std::string_view name, uint32_t color = 0x7f7f7f);
        ~GpuMarker();

    private:
        vkn::CmdBuffer& m_cmdBuf;
        bool m_isTimed = false;
    };


    inline std::string_view BuildMarkerName(std::string_view name)
    {
        thread_local char buff[256];

        const size_t size = std::min(name.size(), sizeof(buff) - 1);

        memcpy(buff, name.data(), size);
        buff[size] = '\0';

        return std::string_view(buff, size);
    }

    template <typename... Args>
    inline std::string_view BuildMarkerName(std::string_view fmt, Args&&... args)
    {
        thread_local char buff[256] = {0};
        sprintf_s(buff, fmt.data(), std::forward<Args>(args)...);

        return buff;
    }


    void SetName(tracy::ScopedZone& marker, std::string_view name);
}


#define TM_CPU_MARKER_VAR    TracyConcat(_cpuMarker,TracyLine)
#define TM_GPU_MARKER_VAR    TracyConcat(_gpuMarker,TracyLine)

#define TM_PROFILER          eng::Profiler::Instance()
#define TM_GPU_TRACY_CTX     TM_PROFILER.GetTracyCtx()


#pragma region CPU MARKERS
#define TM_FRAME(NAME) FrameMarkNamed(NAME)

#define TM_BEGIN_FRAME(NAME) FrameMarkStart(NAME)
#define TM_END_FRAME(NAME)   FrameMarkEnd(NAME)

#define TM_MARKER_N(NAME, LABEL)         ZoneNamedN(NAME, LABEL, true)
#define TM_MARKER_NC(NAME, COLOR, LABEL) ZoneNamedNC(NAME, LABEL, COLOR, true)

#define TM_MARKER_NC_FMT(NAME, COLOR, FMT, ...)                                                      \
    ZoneNamed(NAME, true); eng::SetName(NAME, eng::BuildMarkerName(FMT, __VA_ARGS__)); ZoneColorV(NAME, COLOR)

#define TM_MARKER_N_FMT(NAME, FMT, ...) TM_MARKER_NC_FMT(NAME, 0x828282, FMT, __VA_ARGS__)

#define TM_MARKER(LABEL)          ZoneScopedN(LABEL)
#define TM_MARKER_C(COLOR, LABEL) ZoneScopedNC(LABEL, COLOR)

#define TM_MARKER_C_FMT(COLOR, FMT, ...) TM_MARKER_NC_FMT(TM_CPU_MARKER_VAR, COLOR, FMT, __VA_ARGS__)

#define TM_MARKER_FMT(FMT, ...) TM_MARKER_C_FMT(0x828282, FMT, __VA_ARGS__)

// For very short-lived events that is called frequently
#define TM_TRANSIENT_MARKER_N(NAME, LABEL)         ZoneTransientN(NAME, LABEL, true)

// For very short-lived events that is called frequently
#define TM_TRANSIENT_MARKER_NC(NAME, COLOR, LABEL) ZoneTransientNC(NAME, LABEL, COLOR, true)

// For very short-lived events that is called frequently
#define TM_TRANSIENT_MARKER(LABEL) TM_TRANSIENT_MARKER_N(TM_CPU_MARKER_VAR, LABEL)

// For very short-lived events that is called frequently
#define TM_TRANSIENT_MARKER_C(COLOR, LABEL) TM_TRANSIENT_MARKER_NC(TM_CPU_MARKER_VAR, COLOR, LABEL)

#define TM_MARKER_N_TEXT(NAME, FMT, ...)  ZoneTextVF(NAME, FMT, __VA_ARGS__)
#define TM_MARKER_N_VALUE(NAME, VALUE)    ZoneValueV(NAME, VALUE)

#define TM_MARKER_TEXT(FMT, ...)  ZoneTextF(FMT, __VA_ARGS__)
#define TM_MARKER_VALUE(VALUE)    ZoneValue(VALUE)

#define TM_IS_MARKER_ACTIVE()       ZoneIsActive
#define TM_IS_MARKER_ACTIVE_N(NAME) ZoneIsActiveV(NAME)

#define TM_LOG_C(COLOR, TEXT) TracyMessageC(TEXT, strlen(TEXT), COLOR)

#pragma endregion CPU MARKERS


#pragma region GPU MARKERS
#define TM_GPU_MARKER_NC(CMD_BUFFER, NAME, COLOR, LABEL)    \
    TracyVkNamedZoneC(                                      \
        TM_GPU_TRACY_CTX,                                   \
        TracyConcat(NAME,_Tracy),                           \
        CMD_BUFFER.Get(),                                   \
        LABEL,                                              \
        COLOR,                                              \
        true);                                              \
    eng::GpuMarker NAME(CMD_BUFFER, LABEL, COLOR)

#define TM_GPU_MARKER_N(CMD_BUFFER, NAME, LABEL) TM_GPU_MARKER_NC(CMD_BUFFER, NAME, 0x7f7f7f, LABEL)

#define TM_GPU_MARKER_NC_FMT(CMD_BUFFER, NAME, COLOR, FMT, ...) \
    TracyVkZoneTransient(                                       \
        TM_GPU_TRACY_CTX,                                       \
        TracyConcat(NAME,_Tracy),                               \
        CMD_BUFFER.Get(),                                       \
        eng::BuildMarkerName(FMT, __VA_ARGS__).data(),          \
        true);                                                  \
    eng::GpuMarker NAME(CMD_BUFFER, eng::BuildMarkerName(FMT, __VA_ARGS__), COLOR)

#define TM_GPU_MARKER_N_FMT(CMD_BUFFER, NAME, FMT, ...)     TM_GPU_MARKER_NC_FMT(CMD_BUFFER, NAME, 0x7f7f7f, FMT, __VA_ARGS__)

#define TM_GPU_MARKER(CMD_BUFFER, LABEL)                    TM_GPU_MARKER_N(CMD_BUFFER, TM_GPU_MARKER_VAR, LABEL)
#define TM_GPU_MARKER_C(CMD_BUFFER, COLOR, LABEL)           TM_GPU_MARKER_NC(CMD_BUFFER, TM_GPU_MARKER_VAR, COLOR, LABEL)
#define TM_GPU_MARKER_FMT(CMD_BUFFER, FMT, ...)             TM_GPU_MARKER_N_FMT(CMD_BUFFER, TM_GPU_MARKER_VAR, FMT, __VA_ARGS__)
#define TM_GPU_MARKER_C_FMT(CMD_BUFFER, COLOR, FMT, ...)    TM_GPU_MARKER_NC_FMT(CMD_BUFFER, TM_GPU_MARKER_VAR, COLOR, FMT, __VA_ARGS__)

#define TM_PROFILER_BEGIN_FRAME(CMD_BUFFER) TM_PROFILER.BeginFrame(CMD_BUFFER)
#define TM_PROFILER_END_FRAME(CMD_BUFFER)   TM_PROFILER.EndFrame(CMD_BUFFER)
#pragma endregion GPU MARKERS
#else
#pragma region CPU MARKERS
#define TM_FRAME(NAME)

#define TM_BEGIN_FRAME(NAME)
#define TM_END_FRAME(NAME)

#define TM_MARKER_N(NAME, LABEL)
#define TM_MARKER_NC(NAME, COLOR, LABEL)
#define TM_MARKER_NC_FMT(NAME, COLOR, FMT, ...)
#define TM_MARKER_N_FMT(NAME, FMT, ...)

#define TM_MARKER(LABEL)
#define TM_MARKER_C(COLOR, LABEL)
#define TM_MARKER_C_FMT(COLOR, FMT, ...)
#define TM_MARKER_FMT(FMT, ...)

#define TM_TRANSIENT_MARKER_N(NAME, LABEL)
#define TM_TRANSIENT_MARKER_NC(NAME, COLOR, LABEL)
#define TM_TRANSIENT_MARKER(LABEL)
#define TM_TRANSIENT_MARKER_C(COLOR, LABEL)

#define TM_MARKER_N_TEXT(NAME, FMT, ...)
#define TM_MARKER_N_VALUE(NAME, VALUE)

#define TM_MARKER_TEXT(FMT, ...)
#define TM_MARKER_VALUE(VALUE)

#define TM_IS_MARKER_ACTIVE()
#define TM_IS_MARKER_ACTIVE_N(NAME)

#define TM_LOG_C(COLOR, TEXT)
#pragma endregion CPU MARKERS


#pragma region GPU MARKERS
#define TM_GPU_MARKER_NC(CMD_BUFFER, NAME, COLOR, LABEL)
#define TM_GPU_MARKER_N(CMD_BUFFER, NAME, LABEL)
#define TM_GPU_MARKER_NC_FMT(CMD_BUFFER, NAME, COLOR, FMT, ...)
#define TM_GPU_MARKER_N_FMT(CMD_BUFFER, NAME, FMT, ...)

#define TM_GPU_MARKER(CMD_BUFFER, LABEL)
#define TM_GPU_MARKER_C(CMD_BUFFER, COLOR, LABEL)
#define TM_GPU_MARKER_FMT(CMD_BUFFER, FMT, ...)
#define TM_GPU_MARKER_C_FMT(CMD_BUFFER, COLOR, FMT, ...)

#define TM_PROFILER_BEGIN_FRAME(CMD_BUFFER)
#define TM_PROFILER_END_FRAME(CMD_BUFFER)
#pragma endregion GPU MARKERS
#endif
