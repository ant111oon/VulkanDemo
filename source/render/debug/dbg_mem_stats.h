#pragma once

// The MEMORY tab of the Performance header: VRAM usage and budget, memory heaps and the textures and buffers taking them

#include <cstddef>


#if defined(ENG_ENABLE_DBG_DRAW) && defined(ENG_PROFILING_ENABLED)
namespace eng::dbg
{
    // Samples the VRAM usage for the tab's history. Call it every frame, also while the tab is closed:
    // samples are taken at a fixed period.
    void UpdateMemoryStats(size_t frameNumber);

    void DrawMemoryStatsTab(bool isMemoryBudgetExtEnabled);
}
#endif
