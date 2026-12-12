#pragma once

// The Performance header of the Debug window: GPU and CPU time and pipeline statistics per pass, and the memory tab

#include <cstdint>


#if defined(ENG_ENABLE_DBG_DRAW) && defined(ENG_PROFILING_ENABLED)
namespace eng::dbg
{
    struct PerfStatsDrawInfo
    {
        uint32_t renderWidth;          // PS invocations per pixel are relative to the render area
        uint32_t renderHeight;
        bool isMemoryBudgetExtEnabled; // without VK_EXT_memory_budget the memory tab shows the allocator's estimates
    };


    void DrawPerfStats(const PerfStatsDrawInfo& info);
}
#endif
