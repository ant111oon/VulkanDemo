#include "pch.h"

#include "dbg_ui_widgets.h"

#include "core/math/math.h"


#if defined(ENG_ENABLE_DBG_DRAW) && defined(ENG_PROFILING_ENABLED)
namespace eng::dbg
{
    void DrawMarkedText(const char* pText, ImU32 markerColor, bool isSquareMarker)
    {
        const float markerSize = ImGui::GetFontSize() * 0.55f;
        const float halfMarkerSize = markerSize * 0.5f;
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;

        ImGui::Dummy(ImVec2(markerSize, 0.f));
        ImGui::SameLine(0.f, spacing);

        ImGui::TextUnformatted(pText);

        const ImVec2 textMin = ImGui::GetItemRectMin();
        const ImVec2 textMax = ImGui::GetItemRectMax();
        const ImVec2 center(textMin.x - spacing - halfMarkerSize, (textMin.y + textMax.y) * 0.5f);

        ImDrawList* pDrawList = ImGui::GetWindowDrawList();

        if (isSquareMarker) {
            pDrawList->AddRectFilled(ImVec2(center.x - halfMarkerSize, center.y - halfMarkerSize),
                ImVec2(center.x + halfMarkerSize, center.y + halfMarkerSize), markerColor, markerSize * 0.15f);
        } else {
            pDrawList->AddCircleFilled(center, halfMarkerSize, markerColor);
        }
    }


    bool DrawToggleButton(const char* pLabel, bool isActive)
    {
        if (isActive) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }

        const bool isPressed = ImGui::Button(pLabel);

        if (isActive) {
            ImGui::PopStyleColor();
        }

        return isPressed;
    }


    void DrawSortArrow(const ImVec2& cellMin, const ImVec2& cellMax, bool isDescending)
    {
        const float halfWidth = ImGui::GetFontSize() * 0.3f;
        const float halfHeight = halfWidth * 0.6f;

        const ImVec2 center(cellMax.x - ImGui::GetStyle().CellPadding.x - halfWidth, (cellMin.y + cellMax.y) * 0.5f);

        // The up arrow is the down one rotated by 180 degrees, which keeps the clockwise winding ImGui's anti-aliasing needs
        const float dir = isDescending ? 1.f : -1.f;

        ImGui::GetWindowDrawList()->AddTriangleFilled(
            ImVec2(center.x - halfWidth * dir, center.y - halfHeight * dir),
            ImVec2(center.x + halfWidth * dir, center.y - halfHeight * dir),
            ImVec2(center.x, center.y + halfHeight * dir),
            ImGui::GetColorU32(ImGuiCol_Text));
    }


    void DrawShareBar(float share, ImU32 color)
    {
        const float width = glm::max(ImGui::GetContentRegionAvail().x, 1.f);
        const float height = ImGui::GetTextLineHeight();
        const float barHeight = glm::max(height * 0.35f, 2.f);

        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float barY = pos.y + (height - barHeight) * 0.5f;

        ImDrawList* pDrawList = ImGui::GetWindowDrawList();
        pDrawList->AddRectFilled(ImVec2(pos.x, barY), ImVec2(pos.x + width, barY + barHeight), ImGui::GetColorU32(ImGuiCol_FrameBg));

        const float fillWidth = width * glm::clamp(share, 0.f, 1.f);

        if (fillWidth > 0.f) {
            pDrawList->AddRectFilled(ImVec2(pos.x, barY), ImVec2(pos.x + fillWidth, barY + barHeight), color);
        }

        ImGui::Dummy(ImVec2(width, height));
    }


    static void DrawPlotDashedHLine(double y, ImU32 color)
    {
        static constexpr float DASH_LENGTH = 6.f;
        static constexpr float GAP_LENGTH = 4.f;

        const ImPlotRect limits = ImPlot::GetPlotLimits();

        const ImVec2 begin = ImPlot::PlotToPixels(limits.X.Min, y);
        const ImVec2 end = ImPlot::PlotToPixels(limits.X.Max, y);

        ImDrawList* pDrawList = ImPlot::GetPlotDrawList();

        ImPlot::PushPlotClipRect();

        for (float x = begin.x; x < end.x; x += DASH_LENGTH + GAP_LENGTH) {
            pDrawList->AddLine(ImVec2(x, begin.y), ImVec2(glm::min(x + DASH_LENGTH, end.x), begin.y), color, 1.f);
        }

        ImPlot::PopPlotClipRect();
    }


    void DrawHistoryPlot(const PlotSeries& series, const HistoryPlotDesc& desc, PlotFitState& fit, float height)
    {
        static constexpr double X_MAX = static_cast<double>(eng::PassStats::HISTORY_SIZE - 1);
        static constexpr double FIT_PADDING = 0.1; // part of the fitted range added below and above it

        const eng::PassStats::History& history = *series.pHistory;

        // The fitted range only grows, so the plot isn't rescaled every frame
        if (fit.isAutoFit && history.count > 0) {
            if (fit.hasRange) {
                fit.minValue = glm::min(fit.minValue, history.min);
                fit.maxValue = glm::max(fit.maxValue, history.max);
            } else {
                fit.minValue = history.min;
                fit.maxValue = history.max;
                fit.hasRange = true;
            }
        }

        if (!ImPlot::BeginPlot("##History", ImVec2(-1.f, height), ImPlotFlags_NoMenus | ImPlotFlags_NoMouseText)) {
            return;
        }

        char oldestTickLabel[32] = {};
        snprintf(oldestTickLabel, sizeof(oldestTickLabel), "-%g %s",
            static_cast<double>(eng::PassStats::HISTORY_SIZE) * static_cast<double>(desc.sampleAge), desc.pAgeUnit);

        const double xTicks[] = { 0.0, X_MAX };
        const char* const xTickLabels[] = { oldestTickLabel, "now" };

        ImPlot::SetupAxis(ImAxis_X1, desc.pXAxisLabel);
        ImPlot::SetupAxisTicks(ImAxis_X1, xTicks, static_cast<int>(_countof(xTicks)), xTickLabels);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, 0.0, X_MAX);

        ImPlot::SetupAxis(ImAxis_Y1, nullptr);
        ImPlot::SetupAxisFormat(ImAxis_Y1, desc.pYAxisFormat);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_Y1, 0.0, desc.maxValue);

        ImPlot::SetupLegend(ImPlotLocation_NorthWest, ImPlotLegendFlags_NoButtons);

        if (fit.isAutoFit && fit.hasRange) {
            const double fitMin = static_cast<double>(fit.minValue);
            const double fitMax = static_cast<double>(fit.maxValue);
            const double padding = glm::max((fitMax - fitMin) * FIT_PADDING, desc.minFitPadding);

            ImPlot::SetupAxisLimits(ImAxis_X1, 0.0, X_MAX, ImPlotCond_Always);
            ImPlot::SetupAxisLimits(ImAxis_Y1, glm::max(fitMin - padding, 0.0), fitMax + padding, ImPlotCond_Always);
        } else {
            ImPlot::SetupAxisLimits(ImAxis_X1, 0.0, X_MAX, ImPlotCond_Once);
        }

        // The newest sample is at X_MAX
        const double xStart = static_cast<double>(eng::PassStats::HISTORY_SIZE - history.count);
        const int32_t offset = history.count == eng::PassStats::HISTORY_SIZE ? static_cast<int32_t>(history.head) : 0;

        ImPlotSpec fillSpec;
        fillSpec.FillColor = series.color;
        fillSpec.FillAlpha = 0.15f;
        fillSpec.Offset = offset;
        fillSpec.Flags = ImPlotItemFlags_NoLegend;
        ImPlot::PlotShaded("##Fill", history.samples.data(), static_cast<int>(history.count), 0.0, 1.0, xStart, fillSpec);

        ImPlotSpec lineSpec;
        lineSpec.LineColor = series.color;
        lineSpec.Offset = offset;
        ImPlot::PlotLine(series.pName, history.samples.data(), static_cast<int>(history.count), 1.0, xStart, lineSpec);

        const ImU32 seriesColor = ImGui::ColorConvertFloat4ToU32(series.color);

        if (history.count > 0) {
            DrawPlotDashedHLine(static_cast<double>(history.avg), seriesColor);
        }

        const bool isPlotHovered = ImPlot::IsPlotHovered();

        if (isPlotHovered && history.count > 0) {
            const int64_t sampleIdx = std::llround(ImPlot::GetPlotMousePos().x - xStart);

            if (sampleIdx >= 0 && sampleIdx < static_cast<int64_t>(history.count)) {
                const float sampleValue = history.GetSample(static_cast<uint32_t>(sampleIdx));
                const double sampleAge = static_cast<double>(history.count - 1 - sampleIdx) * static_cast<double>(desc.sampleAge);

                ImPlot::PushPlotClipRect();
                ImPlot::GetPlotDrawList()->AddCircleFilled(ImPlot::PlotToPixels(xStart + static_cast<double>(sampleIdx), sampleValue), 3.f, seriesColor);
                ImPlot::PopPlotClipRect();

                std::array<char, 32> valueText = {};
                snprintf(valueText.data(), valueText.size(), desc.pValueFormat, sampleValue);

                ImGui::SetTooltip("%g %s ago: %s", sampleAge, desc.pAgeUnit, valueText.data());
            }
        }

        if (isPlotHovered || ImPlot::IsAxisHovered(ImAxis_X1) || ImPlot::IsAxisHovered(ImAxis_Y1)) {
            const bool isZooming = ImGui::GetIO().MouseWheel != 0.f;
            const bool isDragging = ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Right);

            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                fit.Reset();
            } else if (isZooming || isDragging) {
                fit.isAutoFit = false;
            }
        }

        ImPlot::EndPlot();
    }


    void DrawListControls(const char* pTitle, std::span<const SortKeyDesc> sortKeys, SortSpec& sortSpec, ImGuiTextFilter& filter,
        const char* pFilterHint, const char* pFilterTooltip)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float groupSpacing = style.ItemSpacing.x * 3.f;

        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", pTitle);

        ImGui::SameLine(0.f, groupSpacing);
        ImGui::TextDisabled("Sort");

        for (uint32_t key = 0; key < static_cast<uint32_t>(sortKeys.size()); ++key) {
            const SortKeyDesc& keyDesc = sortKeys[key];

            ImGui::SameLine();

            if (DrawToggleButton(keyDesc.pName, key == sortSpec.key) && key != sortSpec.key) {
                sortSpec.key = key;
                sortSpec.isDescending = keyDesc.isDescendingByDefault;
            }

            if (keyDesc.hasColumn) {
                ImGui::SetItemTooltip("Click the sorted column's header to flip the sort direction");
            }
        }

        // The filter goes to the next line if it doesn't fit
        const float clearButtonWidth = ImGui::CalcTextSize("Clear").x + style.FramePadding.x * 2.f;
        const float minFilterWidth = ImGui::GetFontSize() * 10.f;
        const float maxFilterWidth = ImGui::GetFontSize() * 20.f;

        ImGui::SameLine(0.f, groupSpacing);

        if (ImGui::GetContentRegionAvail().x < minFilterWidth + style.ItemSpacing.x + clearButtonWidth) {
            ImGui::NewLine();
        }

        const float filterWidth = ImGui::GetContentRegionAvail().x - style.ItemSpacing.x - clearButtonWidth;
        ImGui::SetNextItemWidth(glm::clamp(filterWidth, minFilterWidth, maxFilterWidth));

        if (ImGui::InputTextWithHint("##Filter", pFilterHint, filter.InputBuf, IM_ARRAYSIZE(filter.InputBuf))) {
            filter.Build();
        }

        ImGui::SetItemTooltip("%s", pFilterTooltip);

        ImGui::SameLine();
        ImGui::BeginDisabled(!filter.IsActive());

        if (ImGui::Button("Clear")) {
            filter.Clear();
        }

        ImGui::EndDisabled();
    }


    void SetupStatsTableColumns(std::span<const StatsColumnDesc> columns)
    {
        const float fontSize = ImGui::GetFontSize();

        for (const StatsColumnDesc& desc : columns) {
            if (desc.flags & ImGuiTableColumnFlags_WidthStretch) {
                ImGui::TableSetupColumn(desc.pName, desc.flags);
                continue;
            }

            float width = glm::max(ImGui::CalcTextSize(desc.pName).x, desc.minWidthInFontSizes * fontSize);

            if (desc.pWidthSample != nullptr) {
                width = glm::max(width, ImGui::CalcTextSize(desc.pWidthSample).x);
            }

            // Room for the sort arrow
            if (desc.isSortable) {
                width += fontSize;
            }

            ImGui::TableSetupColumn(desc.pName, desc.flags, width);
        }
    }


    void DrawStatsHeaderRow(std::span<const StatsColumnDesc> columns, int32_t sortColumn, bool& isDescending)
    {
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);

        for (int32_t column = 0; column < static_cast<int32_t>(columns.size()); ++column) {
            if (!ImGui::TableSetColumnIndex(column)) {
                continue;
            }

            ImGui::PushID(column);
            ImGui::TableHeader(ImGui::TableGetColumnName(column));

            if (column == sortColumn) {
                if (ImGui::IsItemClicked()) {
                    isDescending = !isDescending;
                }

                ImGui::SetItemTooltip("%s\nClick to flip the sort direction", columns[column].pTooltip);

                DrawSortArrow(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), isDescending);
            } else {
                ImGui::SetItemTooltip("%s", columns[column].pTooltip);
            }

            ImGui::PopID();
        }
    }
}
#endif
