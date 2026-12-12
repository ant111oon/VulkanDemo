#include "pch.h"

#include "dbg_perf_stats.h"
#include "dbg_mem_stats.h"
#include "dbg_ui_widgets.h"

#include "core/math/math.h"

#include <unordered_set>


#if defined(ENG_ENABLE_DBG_DRAW) && defined(ENG_PROFILING_ENABLED)
namespace eng::dbg
{
    enum PassStatsColumn : int32_t
    {
        PASS_STATS_COLUMN_NAME,
        PASS_STATS_COLUMN_SHARE,
        PASS_STATS_COLUMN_AVG,
        PASS_STATS_COLUMN_MAX,
        PASS_STATS_COLUMN_PERCENT,
        PASS_STATS_COLUMN_TREND,

        PASS_STATS_COLUMN_PRIMS,
        PASS_STATS_COLUMN_VS_INVOCATIONS,
        PASS_STATS_COLUMN_CLIP_PRIMS,
        PASS_STATS_COLUMN_PS_INVOCATIONS,
        PASS_STATS_COLUMN_PS_PER_PIXEL,
        PASS_STATS_COLUMN_CS_INVOCATIONS,

        PASS_STATS_COLUMN_COUNT,

        PASS_STATS_COLUMN_FIRST_PIPELINE_STAT = PASS_STATS_COLUMN_PRIMS,
    };

    enum PassStatsSortKey : uint32_t
    {
        PASS_STATS_SORT_KEY_EXECUTION_ORDER,
        PASS_STATS_SORT_KEY_NAME,
        PASS_STATS_SORT_KEY_AVG,
        PASS_STATS_SORT_KEY_MAX,

        PASS_STATS_SORT_KEY_COUNT,
    };


    static constexpr StatsColumnDesc PASS_STATS_COLUMNS[] = {
        { "Pass",       "Right-click a header to show or hide columns",                         nullptr,   12.f, ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide, true },
        { "Share",      "Average time relative to the frame's",                                 nullptr,    5.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "ms",         "Average time over the plotted frames",                                 "000.00",   0.f, ImGuiTableColumnFlags_WidthFixed, true },
        { "Max",        "Highest time over the plotted frames",                                 "000.00",   0.f, ImGuiTableColumnFlags_WidthFixed, true },
        { "%",          "Average time relative to the frame's",                                 "100.0%",   0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Trend",      "Time over the plotted frames",                                         nullptr,    5.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Prims",      "Input assembly primitives of the last frame",                          "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "VS Inv",     "Vertex shader invocations of the last frame",                          "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Clip Prims", "Primitives output by the clipping stage in the last frame",            "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "PS Inv",     "Fragment shader invocations of the last frame",                        "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "PS/Px",      "Fragment shader invocations per screen pixel: overdraw of full resolution passes", "000.00", 0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "CS Inv",     "Compute shader invocations of the last frame",                         "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
    };
    static_assert(_countof(PASS_STATS_COLUMNS) == PASS_STATS_COLUMN_COUNT);


    static constexpr SortKeyDesc PASS_STATS_SORT_KEYS[] = {
        { "Frame order", false, false },
        { "Name",        false, true },
        { "By cost",     true,  true },
        { "By max",      true,  true },
    };
    static_assert(_countof(PASS_STATS_SORT_KEYS) == PASS_STATS_SORT_KEY_COUNT);


    static constexpr HistoryPlotDesc PASS_HISTORY_PLOT_DESC = {
        "dashed = avg | click a pass to plot it | double-click to re-fit", "%.2f", "%.3f ms", "frames", 1.f, 10'000.0, 0.001 };


    static constexpr ImVec4 PERF_GPU_FRAME_COLOR(0.4f, 0.7f, 1.f, 1.f);
    static constexpr ImVec4 PERF_CPU_FRAME_COLOR(0.55f, 0.85f, 0.55f, 1.f);

    // Passes taking at least this share of the frame have their time highlighted
    static constexpr float PERF_HOT_PASS_SHARE = 0.1f;


    struct PassStatsTabState
    {
        void Select(uint64_t key)
        {
            selectedKey = key == selectedKey ? 0 : key;
            plotFit.Reset();
        }

        ImGuiTextFilter filter;

        SortSpec sortSpec = { PASS_STATS_SORT_KEY_EXECUTION_ORDER, false };
        PlotFitState plotFit;

        uint64_t selectedKey = 0;
    };


    struct PassFilterResult
    {
        std::unordered_set<uint64_t> visibleKeys;
        std::unordered_set<uint64_t> openKeys; // ancestors of the passes matching the filter
    };


    struct PassRowsContext
    {
        const eng::PassStats* pStats;
        PassStatsTabState* pState;
        const PassFilterResult* pFilterResult; // nullptr if the filter is empty

        double renderPixelCount;
        float frameMs;

        bool isGpu;
        bool hasPipelineStats;
    };


    static const eng::PassStats::History& GetPassHistory(const eng::PassStats::Node& node, bool isGpu)
    {
        return isGpu ? node.gpu : node.cpu;
    }


    static float GetFrameShare(float ms, float frameMs)
    {
        return frameMs > 0.f ? ms / frameMs : 0.f;
    }


    // Marker colors are 0xRRGGBB. Dark ones are lightened, keeping their hue, so they stay readable on the dark UI.
    static ImVec4 MarkerColorToImGui(uint32_t color)
    {
        static constexpr float MIN_LUMINANCE = 0.4f;

        glm::float3 rgb = glm::float3(
            static_cast<float>((color >> 16) & 0xFF),
            static_cast<float>((color >> 8) & 0xFF),
            static_cast<float>(color & 0xFF)) / 255.f;

        const float luminance = glm::dot(rgb, glm::float3(0.2126f, 0.7152f, 0.0722f));

        if (luminance < MIN_LUMINANCE) {
            rgb = glm::mix(rgb, ONEF3, (MIN_LUMINANCE - luminance) / (1.f - luminance));
        }

        return ImVec4(rgb.x, rgb.y, rgb.z, 1.f);
    }


    static ImU32 MarkerColorToU32(uint32_t color)
    {
        return ImGui::ColorConvertFloat4ToU32(MarkerColorToImGui(color));
    }


    static std::array<char, 16> FormatCount(uint64_t count)
    {
        std::array<char, 16> text = {};
        const double value = static_cast<double>(count);

        if (value >= 1e9) {
            snprintf(text.data(), text.size(), "%.2fG", value * 1e-9);
        } else if (value >= 1e6) {
            snprintf(text.data(), text.size(), "%.2fM", value * 1e-6);
        } else if (value >= 1e3) {
            snprintf(text.data(), text.size(), "%.1fK", value * 1e-3);
        } else {
            snprintf(text.data(), text.size(), "%llu", static_cast<unsigned long long>(count));
        }

        return text;
    }


    static void DrawCountText(uint64_t count)
    {
        if (count == 0) {
            ImGui::TextDisabled("-");
        } else {
            ImGui::TextUnformatted(FormatCount(count).data());
        }
    }


    static void DrawPerPixelText(uint64_t count, double pixelCount)
    {
        if (count == 0 || pixelCount <= 0.0) {
            ImGui::TextDisabled("-");
        } else {
            ImGui::Text("%.2f", static_cast<double>(count) / pixelCount);
        }
    }


    static std::span<const uint64_t> GetFrameLevelKeys(const eng::PassStats& stats)
    {
        std::span<const uint64_t> keys = stats.GetRootKeys();

        while (keys.size() == 1) {
            const eng::PassStats::Node* pNode = stats.FindNode(keys[0]);
            CORE_ASSERT(pNode != nullptr);

            if (pNode->children.empty()) {
                break;
            }

            keys = pNode->children;
        }

        return keys;
    }


    // A pass is visible if it, any of its ancestors or any of its descendants passes the filter. Returns whether the pass is visible.
    static bool CollectFilteredPasses(const eng::PassStats& stats, uint64_t key, const ImGuiTextFilter& filter, bool isAncestorMatched, PassFilterResult& result)
    {
        const eng::PassStats::Node* pNode = stats.FindNode(key);
        CORE_ASSERT(pNode != nullptr);

        const bool isMatched = isAncestorMatched || filter.PassFilter(pNode->name.c_str());

        bool hasVisibleChild = false;

        for (uint64_t childKey : pNode->children) {
            hasVisibleChild = CollectFilteredPasses(stats, childKey, filter, isMatched, result) || hasVisibleChild;
        }

        if (!isMatched && hasVisibleChild) {
            result.openKeys.insert(key);
        }

        const bool isVisible = isMatched || hasVisibleChild;

        if (isVisible) {
            result.visibleKeys.insert(key);
        }

        return isVisible;
    }


    static bool PassStatsLess(const eng::PassStats::Node& lhs, const eng::PassStats::Node& rhs, bool isGpu, uint32_t sortKey)
    {
        const eng::PassStats::History& lhsHistory = GetPassHistory(lhs, isGpu);
        const eng::PassStats::History& rhsHistory = GetPassHistory(rhs, isGpu);

        switch (sortKey) {
            case PASS_STATS_SORT_KEY_NAME: return lhs.name < rhs.name;
            case PASS_STATS_SORT_KEY_AVG:  return lhsHistory.avg < rhsHistory.avg;
            case PASS_STATS_SORT_KEY_MAX:  return lhsHistory.max < rhsHistory.max;
            default:
                CORE_ASSERT_FAIL("Invalid pass stats sort key: %u", sortKey);
                return false;
        }
    }


    static int32_t GetPassStatsSortColumn(uint32_t sortKey)
    {
        switch (sortKey) {
            case PASS_STATS_SORT_KEY_NAME: return PASS_STATS_COLUMN_NAME;
            case PASS_STATS_SORT_KEY_AVG:  return PASS_STATS_COLUMN_AVG;
            case PASS_STATS_SORT_KEY_MAX:  return PASS_STATS_COLUMN_MAX;
            default: return -1;
        }
    }


    static eng::PipelineStatID GetColumnPipelineStat(int32_t column)
    {
        switch (column) {
            case PASS_STATS_COLUMN_PRIMS:          return eng::PIPELINE_STAT_IA_PRIMITIVES;
            case PASS_STATS_COLUMN_VS_INVOCATIONS: return eng::PIPELINE_STAT_VS_INVOCATIONS;
            case PASS_STATS_COLUMN_CLIP_PRIMS:     return eng::PIPELINE_STAT_CLIPPING_PRIMITIVES;
            case PASS_STATS_COLUMN_PS_INVOCATIONS: return eng::PIPELINE_STAT_FS_INVOCATIONS;
            case PASS_STATS_COLUMN_PS_PER_PIXEL:   return eng::PIPELINE_STAT_FS_INVOCATIONS;
            case PASS_STATS_COLUMN_CS_INVOCATIONS: return eng::PIPELINE_STAT_CS_INVOCATIONS;
            default:
                CORE_ASSERT_FAIL("Column %d has no pipeline statistic", column);
                return eng::PIPELINE_STAT_COUNT;
        }
    }


    static void DrawSparkline(const eng::PassStats::History& history, ImU32 color)
    {
        const ImVec2 size(glm::max(ImGui::GetContentRegionAvail().x, 1.f), ImGui::GetTextLineHeight());
        const ImVec2 pos = ImGui::GetCursorScreenPos();

        ImGui::Dummy(size);

        if (history.count < 2 || !ImGui::IsItemVisible()) {
            return;
        }

        // The range is at least 5% of the highest time, so the noise of a steady pass stays flat
        float minMs = history.min;
        float maxMs = history.max;

        const float minRangeMs = glm::max(maxMs * 0.05f, 0.001f);

        if (maxMs - minMs < minRangeMs) {
            const float centerMs = (minMs + maxMs) * 0.5f;

            minMs = centerMs - minRangeMs * 0.5f;
            maxMs = centerMs + minRangeMs * 0.5f;
        }

        std::array<ImVec2, eng::PassStats::HISTORY_SIZE> points;

        const float stepX = size.x / static_cast<float>(history.count - 1);

        for (uint32_t i = 0; i < history.count; ++i) {
            const float t = (history.GetSample(i) - minMs) / (maxMs - minMs);
            points[i] = ImVec2(pos.x + stepX * static_cast<float>(i), pos.y + size.y - 1.f - t * (size.y - 2.f));
        }

        ImGui::GetWindowDrawList()->AddPolyline(points.data(), static_cast<int>(history.count), color, ImDrawFlags_None, 1.f);
    }


    static void DrawPlottedSeriesSummary(const PlotSeries& series, bool isFrame, bool isGpu, float frameMs)
    {
        const eng::PassStats::History& history = *series.pHistory;

        ImGui::TextColored(series.color, "%s", series.pName);

        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 2.f);
        ImGui::Text("%.2f ms", history.avg);
        ImGui::PopFont();

        ImGui::TextDisabled("min");
        ImGui::SameLine();
        ImGui::Text("%.2f", history.min);

        ImGui::TextDisabled("max");
        ImGui::SameLine();
        ImGui::Text("%.2f", history.max);

        if (!isFrame) {
            ImGui::TextDisabled("frame");
            ImGui::SameLine();
            ImGui::Text("%.1f%%", GetFrameShare(history.avg, frameMs) * 100.f);
        } else if (!isGpu) {
            ImGui::TextDisabled("fps");
            ImGui::SameLine();
            ImGui::Text("%.1f", history.avg > 0.f ? 1000.f / history.avg : 0.f);
        }
    }


    // The frame's passes as one bar. Hovering a pass shows its timing, clicking plots it.
    static void DrawFrameShareBar(const eng::PassStats& stats, bool isGpu, float frameMs, PassStatsTabState& state)
    {
        const float width = glm::max(ImGui::GetContentRegionAvail().x, 1.f);
        const float height = ImGui::GetFontSize() * 0.9f;
        const ImVec2 pos = ImGui::GetCursorScreenPos();

        const bool isPressed = ImGui::InvisibleButton("##FrameShare", ImVec2(width, height));
        const bool isHovered = ImGui::IsItemHovered();

        ImDrawList* pDrawList = ImGui::GetWindowDrawList();
        pDrawList->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(ImGuiCol_FrameBg));

        if (frameMs <= 0.f) {
            return;
        }

        const float mouseX = ImGui::GetIO().MousePos.x;
        const float maxX = pos.x + width;

        uint64_t hoveredKey = 0;
        float x = pos.x;

        for (uint64_t key : GetFrameLevelKeys(stats)) {
            const eng::PassStats::Node* pNode = stats.FindNode(key);
            CORE_ASSERT(pNode != nullptr);

            const float segmentWidth = width * GetFrameShare(GetPassHistory(*pNode, isGpu).avg, frameMs);

            if (segmentWidth <= 0.f || x >= maxX) {
                continue;
            }

            const float segmentEndX = glm::min(x + segmentWidth, maxX);
            // A 1 pixel gap keeps neighbouring passes apart
            const float fillEndX = segmentEndX - x > 3.f ? segmentEndX - 1.f : segmentEndX;

            const ImVec2 segmentMin(x, pos.y);
            const ImVec2 segmentMax(fillEndX, pos.y + height);

            pDrawList->AddRectFilled(segmentMin, segmentMax, MarkerColorToU32(pNode->color));

            const bool isSegmentHovered = isHovered && mouseX >= x && mouseX < segmentEndX;

            if (isSegmentHovered) {
                hoveredKey = key;
            }

            if (isSegmentHovered || key == state.selectedKey) {
                pDrawList->AddRect(segmentMin, segmentMax, ImGui::GetColorU32(ImGuiCol_Text));
            }

            x = segmentEndX;
        }

        if (hoveredKey == 0) {
            return;
        }

        const eng::PassStats::Node* pHoveredNode = stats.FindNode(hoveredKey);
        const float hoveredMs = GetPassHistory(*pHoveredNode, isGpu).avg;

        ImGui::SetTooltip("%s\n%.2f ms | %.1f%% of frame\nClick to plot it", pHoveredNode->name.c_str(), hoveredMs,
            GetFrameShare(hoveredMs, frameMs) * 100.f);

        if (isPressed) {
            state.Select(hoveredKey);
        }
    }


    static void DrawFrameTotals(const eng::PipelineStats& stats, double renderPixelCount)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float rightX = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const float valueSpacing = style.ItemSpacing.x * 2.f;

        ImGui::TextDisabled("FRAME TOTALS");

        // Wraps to the next line if the value doesn't fit
        const auto DrawValue = [&](const char* pLabel, const char* pValue) {
            const float width = ImGui::CalcTextSize(pLabel).x + style.ItemInnerSpacing.x + ImGui::CalcTextSize(pValue).x;

            if (ImGui::GetItemRectMax().x + valueSpacing + width <= rightX) {
                ImGui::SameLine(0.f, valueSpacing);
            }

            ImGui::TextDisabled("%s", pLabel);
            ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
            ImGui::TextUnformatted(pValue);
        };

        const auto FormatTotal = [](uint64_t count) {
            std::array<char, 16> text = FormatCount(count);

            if (count == 0) {
                snprintf(text.data(), text.size(), "-");
            }

            return text;
        };

        const uint64_t fsInvocations = stats[eng::PIPELINE_STAT_FS_INVOCATIONS];

        std::array<char, 16> psPerPixel = {};
        snprintf(psPerPixel.data(), psPerPixel.size(), "%.2f", renderPixelCount > 0.0 ? static_cast<double>(fsInvocations) / renderPixelCount : 0.0);

        DrawValue("prims",      FormatTotal(stats[eng::PIPELINE_STAT_IA_PRIMITIVES]).data());
        DrawValue("clip prims", FormatTotal(stats[eng::PIPELINE_STAT_CLIPPING_PRIMITIVES]).data());
        DrawValue("vs inv",     FormatTotal(stats[eng::PIPELINE_STAT_VS_INVOCATIONS]).data());
        DrawValue("ps inv",     FormatTotal(fsInvocations).data());
        DrawValue("ps/px",      fsInvocations != 0 ? psPerPixel.data() : "-");
        DrawValue("cs inv",     FormatTotal(stats[eng::PIPELINE_STAT_CS_INVOCATIONS]).data());
    }


    static void DrawPassPipelineStatsCells(const eng::PassStats::Node& node, double renderPixelCount)
    {
        for (int32_t column = PASS_STATS_COLUMN_FIRST_PIPELINE_STAT; column < PASS_STATS_COLUMN_COUNT; ++column) {
            if (!ImGui::TableNextColumn()) {
                continue;
            }

            if (!node.isPipelineStatsValid) {
                ImGui::TextDisabled("n/a");
                ImGui::SetItemTooltip("A boundary of the pass is inside a render pass, where pipeline statistics queries can't be split.\n"
                    "Its statistics are counted in its parent's.");
                continue;
            }

            const uint64_t count = node.pipelineStats[GetColumnPipelineStat(column)];

            if (column == PASS_STATS_COLUMN_PS_PER_PIXEL) {
                DrawPerPixelText(count, renderPixelCount);
            } else {
                DrawCountText(count);
            }
        }
    }


    static void DrawPassStatsRows(const PassRowsContext& ctx, std::span<const uint64_t> keys, uint32_t depth)
    {
        struct Row
        {
            uint64_t key;
            const eng::PassStats::Node* pNode;
        };

        PassStatsTabState& state = *ctx.pState;
        const SortSpec& sortSpec = state.sortSpec;

        std::vector<Row> rows;
        rows.reserve(keys.size());

        for (uint64_t key : keys) {
            if (ctx.pFilterResult != nullptr && !ctx.pFilterResult->visibleKeys.contains(key)) {
                continue;
            }

            const eng::PassStats::Node* pNode = ctx.pStats->FindNode(key);
            CORE_ASSERT(pNode != nullptr);

            rows.push_back(Row{ key, pNode });
        }

        if (sortSpec.key != PASS_STATS_SORT_KEY_EXECUTION_ORDER) {
            std::stable_sort(rows.begin(), rows.end(), [&](const Row& lhs, const Row& rhs) {
                return sortSpec.isDescending
                    ? PassStatsLess(*rhs.pNode, *lhs.pNode, ctx.isGpu, sortSpec.key)
                    : PassStatsLess(*lhs.pNode, *rhs.pNode, ctx.isGpu, sortSpec.key);
            });
        }

        for (const Row& row : rows) {
            const uint64_t key = row.key;
            const eng::PassStats::Node& node = *row.pNode;
            const eng::PassStats::History& history = GetPassHistory(node, ctx.isGpu);

            const ImU32 color = MarkerColorToU32(node.color);
            const float share = GetFrameShare(history.avg, ctx.frameMs);

            const bool isLeaf = node.children.empty();
            // Root passes wrap the frame: they would always be hot
            const bool isHot = depth > 0 && share >= PERF_HOT_PASS_SHARE;

            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick;
            flags |= depth == 0 ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
            flags |= isLeaf ? (ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen) : ImGuiTreeNodeFlags_None;
            flags |= key == state.selectedKey ? ImGuiTreeNodeFlags_Selected : ImGuiTreeNodeFlags_None;

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(PASS_STATS_COLUMN_NAME);

            if (ctx.pFilterResult != nullptr && ctx.pFilterResult->openKeys.contains(key)) {
                ImGui::SetNextItemOpen(true);
            }

            // The label is drawn after the node to put the pass marker before it
            const bool isOpen = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(key)), flags, "%s", "");

            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
                state.Select(key);
            }

            ImGui::SameLine(0.f, 0.f);
            DrawMarkedText(node.name.c_str(), color, !isLeaf);

            if (!isLeaf) {
                ImGui::SameLine();
                ImGui::TextDisabled("%zu", node.children.size());
            }

            if (ImGui::TableNextColumn()) {
                DrawShareBar(share, color);
            }

            if (ImGui::TableNextColumn()) {
                if (isHot) {
                    ImGui::TextColored(PERF_HOT_PASS_COLOR, "%.2f", history.avg);
                } else {
                    ImGui::Text("%.2f", history.avg);
                }
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%.2f", history.max);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%.1f%%", share * 100.f);
            }

            if (ImGui::TableNextColumn()) {
                DrawSparkline(history, color);
            }

            if (ctx.hasPipelineStats) {
                DrawPassPipelineStatsCells(node, ctx.renderPixelCount);
            }

            if (isOpen && !isLeaf) {
                DrawPassStatsRows(ctx, node.children, depth + 1);
                ImGui::TreePop();
            }
        }
    }


    static void DrawPassStatsTable(const PassRowsContext& ctx)
    {
        static constexpr float TABLE_ROW_COUNT = 18.f;
        // No horizontal scrolling: columns shrink to stay visible when the window is narrow
        static constexpr ImGuiTableFlags TABLE_FLAGS = ImGuiTableFlags_Resizable | ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersV | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_ScrollY;

        const int32_t columnCount = ctx.hasPipelineStats ? PASS_STATS_COLUMN_COUNT : PASS_STATS_COLUMN_FIRST_PIPELINE_STAT;
        const ImVec2 tableSize(0.f, ImGui::GetTextLineHeightWithSpacing() * TABLE_ROW_COUNT);

        if (!ImGui::BeginTable(ctx.isGpu ? "##GpuPasses" : "##CpuPasses", columnCount, TABLE_FLAGS, tableSize)) {
            return;
        }

        const std::span<const StatsColumnDesc> columns = std::span<const StatsColumnDesc>(PASS_STATS_COLUMNS).first(static_cast<size_t>(columnCount));

        SetupStatsTableColumns(columns);
        ImGui::TableSetupScrollFreeze(0, 1);

        SortSpec& sortSpec = ctx.pState->sortSpec;
        DrawStatsHeaderRow(columns, GetPassStatsSortColumn(sortSpec.key), sortSpec.isDescending);
        DrawPassStatsRows(ctx, ctx.pStats->GetRootKeys(), 0);

        ImGui::EndTable();
    }


    static void DrawPassStats(bool isGpu, PassStatsTabState& state, double renderPixelCount)
    {
        static constexpr float PLOT_LINE_COUNT = 7.f;

        const eng::PassStats& stats = TM_PROFILER.GetPassStats();

        const eng::PassStats::History& frameHistory = isGpu ? stats.GetGpuFrameTimeHistory() : stats.GetCpuFrameTimeHistory();
        const float frameMs = frameHistory.avg;

        // Pipeline statistics are GPU work counts of the passes, so both tabs show them
        const bool hasPipelineStats = TM_PROFILER.IsPipelineStatsSupported();

        const eng::PassStats::Node* pSelectedNode = state.selectedKey != 0 ? stats.FindNode(state.selectedKey) : nullptr;

        if (pSelectedNode == nullptr) {
            state.selectedKey = 0;
        }

        PlotSeries series = {};

        if (pSelectedNode != nullptr) {
            series.pName = pSelectedNode->name.c_str();
            series.pHistory = &GetPassHistory(*pSelectedNode, isGpu);
            series.color = MarkerColorToImGui(pSelectedNode->color);
        } else {
            series.pName = isGpu ? "GPU frame" : "CPU frame";
            series.pHistory = &frameHistory;
            series.color = isGpu ? PERF_GPU_FRAME_COLOR : PERF_CPU_FRAME_COLOR;
        }

        if (ImGui::BeginTable("##Summary", 2, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("##Numbers", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.f);
            ImGui::TableSetupColumn("##Plot", ImGuiTableColumnFlags_WidthStretch);

            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            DrawPlottedSeriesSummary(series, pSelectedNode == nullptr, isGpu, frameMs);

            ImGui::TableNextColumn();
            DrawHistoryPlot(series, PASS_HISTORY_PLOT_DESC, state.plotFit, ImGui::GetTextLineHeightWithSpacing() * PLOT_LINE_COUNT);

            ImGui::EndTable();
        }

        DrawFrameShareBar(stats, isGpu, frameMs, state);

        if (hasPipelineStats && stats.IsFramePipelineStatsValid()) {
            DrawFrameTotals(stats.GetFramePipelineStats(), renderPixelCount);
        }

        ImGui::Spacing();

        DrawListControls("PASSES", PASS_STATS_SORT_KEYS, state.sortSpec, state.filter, "Filter passes...",
            "Comma separated names, '-' excludes: \"csm,-depth\"");

        PassFilterResult filterResult;

        if (state.filter.IsActive()) {
            for (uint64_t key : stats.GetRootKeys()) {
                CollectFilteredPasses(stats, key, state.filter, false, filterResult);
            }
        }

        PassRowsContext ctx = {};
        ctx.pStats = &stats;
        ctx.pState = &state;
        ctx.pFilterResult = state.filter.IsActive() ? &filterResult : nullptr;
        ctx.renderPixelCount = renderPixelCount;
        ctx.frameMs = frameMs;
        ctx.isGpu = isGpu;
        ctx.hasPipelineStats = hasPipelineStats;

        DrawPassStatsTable(ctx);
    }


    void DrawPerfStats(const PerfStatsDrawInfo& info)
    {
        static PassStatsTabState s_cpuTabState;
        static PassStatsTabState s_gpuTabState;

        const eng::PassStats& stats = TM_PROFILER.GetPassStats();
        const double renderPixelCount = static_cast<double>(info.renderWidth) * static_cast<double>(info.renderHeight);

        if (stats.GetDroppedScopeCount() > 0) {
            ImGui::TextColored(ImVec4(1.f, 0.f, 0.f, 1.f), "%u scopes are not profiled: the limit is %u per frame",
                stats.GetDroppedScopeCount(), eng::Profiler::MAX_SCOPES_PER_FRAME);
        }

        if (!ImGui::BeginTabBar("##PerformanceTabs")) {
            return;
        }

        if (ImGui::BeginTabItem("CPU")) {
            DrawPassStats(false, s_cpuTabState, renderPixelCount);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("GPU")) {
            if (TM_PROFILER.IsGpuTimingSupported()) {
                DrawPassStats(true, s_gpuTabState, renderPixelCount);
            } else {
                ImGui::TextDisabled("GPU timestamps are not supported by the graphics queue");
            }

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("MEMORY")) {
            DrawMemoryStatsTab(info.isMemoryBudgetExtEnabled);
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
}
#endif
