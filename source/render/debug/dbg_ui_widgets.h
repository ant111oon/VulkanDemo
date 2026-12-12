#pragma once

// ImGui helpers shared by the Performance and Memory statistics tabs: sortable stats tables, history plots, share bars

#include "dbg_ui.h"

#include "core/engine/profiler/profiler.h"

#include <span>


#if defined(ENG_ENABLE_DBG_DRAW) && defined(ENG_PROFILING_ENABLED)
namespace eng::dbg
{
    struct StatsColumnDesc
    {
        const char* pName;
        const char* pTooltip;
        const char* pWidthSample;  // the widest expected cell text of a fixed column, nullptr if there is no such
        float minWidthInFontSizes; // the minimal width of a fixed column
        ImGuiTableColumnFlags flags;
        bool isSortable;           // a fixed sortable column gets room for the sort arrow
    };


    struct SortKeyDesc
    {
        const char* pName;
        bool isDescendingByDefault; // costs and sizes read best from the largest one
        bool hasColumn;             // whether a column header shows and flips the sort direction
    };


    struct SortSpec
    {
        uint32_t key = 0;
        bool isDescending = false;
    };


    struct PlotFitState
    {
        void Reset()
        {
            isAutoFit = true;
            hasRange = false;
        }

        float minValue = 0.f;
        float maxValue = 0.f;

        bool isAutoFit = true;
        bool hasRange = false;
    };


    struct HistoryPlotDesc
    {
        const char* pXAxisLabel;
        const char* pYAxisFormat;
        const char* pValueFormat; // a sample's value and unit in the hover tooltip
        const char* pAgeUnit;     // the unit of the sample ages on the X axis
        float sampleAge;          // the time between two samples in pAgeUnit
        double maxValue;          // zoom out limit of the Y axis
        double minFitPadding;     // keeps a constant value off the plot borders
    };


    struct PlotSeries
    {
        const char* pName;
        const eng::PassStats::History* pHistory;
        ImVec4 color;
    };


    // Highlights costly passes and memory usage close to the budget
    inline constexpr ImVec4 PERF_HOT_PASS_COLOR(1.f, 0.6f, 0.2f, 1.f);


    void DrawMarkedText(const char* pText, ImU32 markerColor, bool isSquareMarker);


    // A button drawn pressed while active. Returns whether it was clicked
    bool DrawToggleButton(const char* pLabel, bool isActive);


    // Draws a sort direction arrow at the right side of a header cell: up for ascending, down for descending
    void DrawSortArrow(const ImVec2& cellMin, const ImVec2& cellMax, bool isDescending);


    void DrawShareBar(float share, ImU32 color);


    // Plots a history ring buffer with its average as a dashed line, the newest sample on the right.
    // The Y range fits the samples until the user zooms or drags the plot, double-click re-fits it.
    void DrawHistoryPlot(const PlotSeries& series, const HistoryPlotDesc& desc, PlotFitState& fit, float height);


    // The list title, the sort key buttons and the name filter
    void DrawListControls(const char* pTitle, std::span<const SortKeyDesc> sortKeys, SortSpec& sortSpec, ImGuiTextFilter& filter,
        const char* pFilterHint, const char* pFilterTooltip);


    // Sets up the columns of a stats table: fixed ones are wide enough for their name and pWidthSample
    void SetupStatsTableColumns(std::span<const StatsColumnDesc> columns);


    // Replaces ImGui::TableHeadersRow(): the sort key is chosen with the buttons, the sorted column's header flips its direction.
    // sortColumn is -1 if no column is sorted.
    void DrawStatsHeaderRow(std::span<const StatsColumnDesc> columns, int32_t sortColumn, bool& isDescending);
}
#endif
