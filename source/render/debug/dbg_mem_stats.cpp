#include "pch.h"

#include "dbg_mem_stats.h"
#include "dbg_ui_widgets.h"

#include "render/core/vulkan/vk_buffer.h"
#include "render/core/vulkan/vk_memory.h"
#include "render/core/vulkan/vk_phys_device.h"
#include "render/core/vulkan/vk_texture.h"

#include "core/math/math.h"

#include <chrono>


#if defined(ENG_ENABLE_DBG_DRAW) && defined(ENG_PROFILING_ENABLED)
namespace eng::dbg
{
    enum GpuResourceKind : uint32_t
    {
        GPU_RESOURCE_KIND_TEXTURE,
        GPU_RESOURCE_KIND_BUFFER,

        GPU_RESOURCE_KIND_COUNT,
    };

    enum GpuResourceColumn : int32_t
    {
        GPU_RESOURCE_COLUMN_NAME,
        GPU_RESOURCE_COLUMN_SHARE,
        GPU_RESOURCE_COLUMN_SIZE,
        GPU_RESOURCE_COLUMN_PERCENT,
        GPU_RESOURCE_COLUMN_MEMORY,
        GPU_RESOURCE_COLUMN_DETAILS,

        GPU_RESOURCE_COLUMN_COUNT,
    };

    enum GpuResourceSortKey : uint32_t
    {
        GPU_RESOURCE_SORT_KEY_SIZE,
        GPU_RESOURCE_SORT_KEY_NAME,

        GPU_RESOURCE_SORT_KEY_COUNT,
    };

    enum MemoryHeapColumn : int32_t
    {
        MEMORY_HEAP_COLUMN_NAME,
        MEMORY_HEAP_COLUMN_USAGE_BAR,
        MEMORY_HEAP_COLUMN_USAGE,
        MEMORY_HEAP_COLUMN_BUDGET,
        MEMORY_HEAP_COLUMN_PERCENT,
        MEMORY_HEAP_COLUMN_BLOCKS,
        MEMORY_HEAP_COLUMN_ALLOCATIONS,
        MEMORY_HEAP_COLUMN_ALLOCATED,
        MEMORY_HEAP_COLUMN_FREE_IN_BLOCKS,
        MEMORY_HEAP_COLUMN_OUTSIDE_ALLOCATOR,

        MEMORY_HEAP_COLUMN_COUNT,
    };


    static constexpr StatsColumnDesc GPU_RESOURCE_COLUMNS[] = {
        { "Resource", "Right-click a header to show or hide columns",             nullptr,           0.f, ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide, true },
        { "Share",    "Size relative to all the listed resources",                nullptr,           5.f, ImGuiTableColumnFlags_WidthFixed,   false },
        { "Size",     "Allocated memory",                                         "000.0 MB",        0.f, ImGuiTableColumnFlags_WidthFixed,   true },
        { "%",        "Size relative to all the listed resources",                "100.0%",          0.f, ImGuiTableColumnFlags_WidthFixed,   false },
        { "Memory",   "Memory type of the allocation",                            "System (cached)", 0.f, ImGuiTableColumnFlags_WidthFixed,   false },
        { "Details",  "Texture extent, format, mips and layers or buffer usage",  nullptr,           0.f, ImGuiTableColumnFlags_WidthStretch, false },
    };
    static_assert(_countof(GPU_RESOURCE_COLUMNS) == GPU_RESOURCE_COLUMN_COUNT);


    static constexpr StatsColumnDesc MEMORY_HEAP_COLUMNS[] = {
        { "Heap",              "Memory heap of the device, hover it for its size",                         "Heap 0: System", 0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Usage",             "Used memory relative to the budget",                                       nullptr,          0.f, ImGuiTableColumnFlags_WidthStretch, false },
        { "Used",              "Memory the process uses in the heap",                                      "000.0 MB",       0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Budget",            "Memory the process can use in the heap without hurting performance or stability", "000.00 GB", 0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "%",                 "Used memory relative to the budget",                                       "100.0%",         0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Blocks",            "Device memory blocks of the allocator, dedicated allocations included",    "0000",           0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Allocations",       "Allocations made by the allocator",                                        "0000",           0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Allocated",         "Memory of the allocator's allocations",                                    "000.0 MB",       0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Free in blocks",    "Memory of the allocator's blocks not taken by allocations",                "000.0 MB",       0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Outside allocator", "Used memory not allocated by the allocator: swapchain images, ImGui and Tracy resources, driver internals",
                               "000.0 MB", 0.f, ImGuiTableColumnFlags_WidthFixed, false },
    };
    static_assert(_countof(MEMORY_HEAP_COLUMNS) == MEMORY_HEAP_COLUMN_COUNT);


    static constexpr SortKeyDesc GPU_RESOURCE_SORT_KEYS[] = {
        { "By size", true, true },
        { "Name",    false, true },
    };
    static_assert(_countof(GPU_RESOURCE_SORT_KEYS) == GPU_RESOURCE_SORT_KEY_COUNT);


    static constexpr const char* GPU_RESOURCE_KIND_NAMES[] = {
        "Textures",
        "Buffers",
    };
    static_assert(_countof(GPU_RESOURCE_KIND_NAMES) == GPU_RESOURCE_KIND_COUNT);


    static constexpr ImVec4 MEMORY_VRAM_USAGE_COLOR(0.75f, 0.55f, 1.f, 1.f);
    static constexpr ImVec4 MEMORY_TEXTURES_COLOR(0.95f, 0.6f, 0.3f, 1.f);
    static constexpr ImVec4 MEMORY_BUFFERS_COLOR(0.4f, 0.7f, 1.f, 1.f);
    static constexpr ImVec4 MEMORY_OTHER_ALLOCATIONS_COLOR(0.45f, 0.8f, 0.75f, 1.f);
    static constexpr ImVec4 MEMORY_FREE_IN_BLOCKS_COLOR(0.5f, 0.5f, 0.55f, 1.f);
    static constexpr ImVec4 MEMORY_OUTSIDE_ALLOCATOR_COLOR(0.85f, 0.4f, 0.6f, 1.f);
    static constexpr ImVec4 MEMORY_LOW_USAGE_COLOR(0.35f, 0.8f, 0.45f, 1.f);
    static constexpr ImVec4 MEMORY_HIGH_USAGE_COLOR(0.95f, 0.3f, 0.3f, 1.f);

    static constexpr ImVec4 GPU_RESOURCE_KIND_COLORS[] = {
        MEMORY_TEXTURES_COLOR,
        MEMORY_BUFFERS_COLOR,
    };
    static_assert(_countof(GPU_RESOURCE_KIND_COLORS) == GPU_RESOURCE_KIND_COUNT);

    // The VRAM usage is sampled at this period rather than every frame, so its plot covers a longer time
    static constexpr float MEMORY_SAMPLE_PERIOD_SEC = 0.25f;

    static constexpr HistoryPlotDesc MEMORY_HISTORY_PLOT_DESC = {
        "dashed = avg | double-click to re-fit", "%.0f", "%.1f MB", "s", MEMORY_SAMPLE_PERIOD_SEC, 1024.0 * 1024.0, 16.0 };

    static constexpr double BYTES_PER_KB = 1024.0;
    static constexpr double BYTES_PER_MB = 1024.0 * BYTES_PER_KB;
    static constexpr double BYTES_PER_GB = 1024.0 * BYTES_PER_MB;


    struct GpuResourceRow
    {
        std::string name;

        VkDeviceSize size;
        uint32_t memoryTypeIndex;

        // Textures only
        VkExtent3D extent;
        VkFormat format;
        uint32_t mipCount;
        uint32_t layerCount;

        // Buffers only
        bool isConstantBuffer;
        bool isStorageBuffer;
        bool isIndexBuffer;
        bool isDescriptorBuffer;
        bool isPersistentlyMapped;
    };


    struct MemoryTabState
    {
        ImGuiTextFilter filter;

        SortSpec sortSpec = { GPU_RESOURCE_SORT_KEY_SIZE, true };
        PlotFitState plotFit;

        // Rebuilt every frame the tab is drawn. Kept between frames to reuse their memory.
        std::array<std::vector<GpuResourceRow>, GPU_RESOURCE_KIND_COUNT> resources;
        std::array<std::vector<uint32_t>, GPU_RESOURCE_KIND_COUNT> visibleResourceIndices;
        std::array<VkDeviceSize, GPU_RESOURCE_KIND_COUNT> resourceBytes = {};
    };


    // Sampled all the time, so the history is there when the tab is opened
    struct MemoryHistory
    {
        eng::PassStats::History vramUsageMb;
        std::chrono::steady_clock::time_point lastSampleTime = {};
        float peakVramUsageMb = 0.f;
    };

    static MemoryHistory s_memoryHistory;


    struct MemoryBarSegment
    {
        const char* pName;
        VkDeviceSize bytes;
        ImVec4 color;
    };


    static float GetRatio(VkDeviceSize value, VkDeviceSize total)
    {
        return total > 0 ? static_cast<float>(static_cast<double>(value) / static_cast<double>(total)) : 0.f;
    }


    static VkDeviceSize GetPositiveDiff(VkDeviceSize lhs, VkDeviceSize rhs)
    {
        return lhs > rhs ? lhs - rhs : 0;
    }


    // 1234567 -> "1.2 MB"
    static std::array<char, 16> FormatBytes(VkDeviceSize bytes)
    {
        std::array<char, 16> text = {};
        const double value = static_cast<double>(bytes);

        if (value >= BYTES_PER_GB) {
            snprintf(text.data(), text.size(), "%.2f GB", value / BYTES_PER_GB);
        } else if (value >= BYTES_PER_MB) {
            snprintf(text.data(), text.size(), "%.1f MB", value / BYTES_PER_MB);
        } else if (value >= BYTES_PER_KB) {
            snprintf(text.data(), text.size(), "%.1f KB", value / BYTES_PER_KB);
        } else {
            snprintf(text.data(), text.size(), "%llu B", static_cast<unsigned long long>(bytes));
        }

        return text;
    }


    // Zero sizes are shown as a dimmed dash
    static void DrawBytesText(VkDeviceSize bytes)
    {
        if (bytes == 0) {
            ImGui::TextDisabled("-");
        } else {
            ImGui::TextUnformatted(FormatBytes(bytes).data());
        }
    }


    // The largest device local heap
    static uint32_t GetVramHeapIndex(const VkPhysicalDeviceMemoryProperties& memProps)
    {
        uint32_t vramHeapIdx = 0;
        VkDeviceSize vramHeapSize = 0;

        for (uint32_t i = 0; i < memProps.memoryHeapCount; ++i) {
            const VkMemoryHeap& heap = memProps.memoryHeaps[i];

            if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 && heap.size > vramHeapSize) {
                vramHeapIdx = i;
                vramHeapSize = heap.size;
            }
        }

        return vramHeapIdx;
    }


    static const char* GetMemoryHeapName(VkMemoryHeapFlags flags)
    {
        return (flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 ? "VRAM" : "System";
    }


    static const char* GetMemoryTypeName(VkMemoryPropertyFlags flags)
    {
        const bool isDeviceLocal = (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0;
        const bool isHostVisible = (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;

        if (isDeviceLocal) {
            return isHostVisible ? "VRAM (mappable)" : "VRAM";
        }

        if (isHostVisible) {
            return (flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0 ? "System (cached)" : "System";
        }

        return "Other";
    }


    static ImU32 GetBudgetUsageColor(float usage)
    {
        if (usage < 0.75f) {
            return ImGui::ColorConvertFloat4ToU32(MEMORY_LOW_USAGE_COLOR);
        }

        return ImGui::ColorConvertFloat4ToU32(usage < 0.9f ? PERF_HOT_PASS_COLOR : MEMORY_HIGH_USAGE_COLOR);
    }


    void UpdateMemoryStats(size_t frameNumber)
    {
        using Clock = std::chrono::steady_clock;

        const Clock::time_point now = Clock::now();
        const float secondsSinceSample = std::chrono::duration<float>(now - s_memoryHistory.lastSampleTime).count();

        if (s_memoryHistory.vramUsageMb.count > 0 && secondsSinceSample < MEMORY_SAMPLE_PERIOD_SEC) {
            return;
        }

        s_memoryHistory.lastSampleTime = now;

        const VmaAllocator allocator = vkn::Allocator::Inst().Get();

        // Makes the allocator refetch the heap budgets from VK_EXT_memory_budget
        vmaSetCurrentFrameIndex(allocator, static_cast<uint32_t>(frameNumber));

        std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets = {};
        vmaGetHeapBudgets(allocator, budgets.data());

        const VkDeviceSize vramUsage = budgets[GetVramHeapIndex(vkn::PhysicalDevice::Inst().GetMemoryProperties())].usage;
        const float vramUsageMb = static_cast<float>(static_cast<double>(vramUsage) / BYTES_PER_MB);

        s_memoryHistory.vramUsageMb.Push(vramUsageMb);
        s_memoryHistory.peakVramUsageMb = glm::max(s_memoryHistory.peakVramUsageMb, vramUsageMb);
    }


    static void CollectGpuResources(MemoryTabState& state)
    {
        for (std::vector<GpuResourceRow>& rows : state.resources) {
            rows.clear();
        }

        // The allocator knows each allocation's owner only as a tagged pointer: resource details come from the owner itself
        vkn::Allocator::Inst().ForEachTrackedMemory([&state](VmaAllocation allocation, const vkn::MemoryOwner& owner) {
            switch (owner.type) {
                case vkn::MemoryOwner::Type::TEXTURE:
                {
                    const vkn::Texture& texture = *static_cast<const vkn::Texture*>(owner.pObject);
                    const vkn::Memory& memory = texture.GetMemory();

                    CORE_ASSERT_MSG(memory.Get() == allocation, "Tracked memory owner is stale: texture was moved without Memory::SetOwner()");

                    GpuResourceRow& row = state.resources[GPU_RESOURCE_KIND_TEXTURE].emplace_back();
                    row.name = texture.GetDebugName();
                    row.size = memory.GetSize();
                    row.memoryTypeIndex = memory.GetMemoryTypeIndex();
                    row.extent = texture.GetSize();
                    row.format = texture.GetFormat();
                    row.mipCount = texture.GetMipCount();
                    row.layerCount = texture.GetLayerCount();
                    break;
                }
                case vkn::MemoryOwner::Type::BUFFER:
                {
                    const vkn::Buffer& buffer = *static_cast<const vkn::Buffer*>(owner.pObject);
                    const vkn::Memory& memory = buffer.GetMemory();

                    CORE_ASSERT_MSG(memory.Get() == allocation, "Tracked memory owner is stale: buffer was moved without Memory::SetOwner()");

                    GpuResourceRow& row = state.resources[GPU_RESOURCE_KIND_BUFFER].emplace_back();
                    row.name = buffer.GetDebugName();
                    row.size = memory.GetSize();
                    row.memoryTypeIndex = memory.GetMemoryTypeIndex();
                    row.isConstantBuffer = buffer.IsConstantBuffer();
                    row.isStorageBuffer = buffer.IsStorageBuffer();
                    row.isIndexBuffer = buffer.IsIndexBuffer();
                    row.isDescriptorBuffer = buffer.IsDescriptorBuffer();
                    row.isPersistentlyMapped = buffer.IsPersistentlyMapped();
                    break;
                }
                default:
                    CORE_ASSERT_FAIL("Unknown memory owner kind: %u", static_cast<uint32_t>(owner.type));
                    break;
            }
        });

        for (uint32_t kind = 0; kind < GPU_RESOURCE_KIND_COUNT; ++kind) {
            state.resourceBytes[kind] = 0;

            for (const GpuResourceRow& row : state.resources[kind]) {
                state.resourceBytes[kind] += row.size;
            }
        }
    }


    static void UpdateVisibleGpuResources(MemoryTabState& state)
    {
        const SortSpec& sortSpec = state.sortSpec;

        for (uint32_t kind = 0; kind < GPU_RESOURCE_KIND_COUNT; ++kind) {
            const std::vector<GpuResourceRow>& rows = state.resources[kind];
            std::vector<uint32_t>& indices = state.visibleResourceIndices[kind];

            indices.clear();

            for (uint32_t i = 0; i < static_cast<uint32_t>(rows.size()); ++i) {
                if (state.filter.PassFilter(rows[i].name.c_str())) {
                    indices.push_back(i);
                }
            }

            std::sort(indices.begin(), indices.end(), [&](uint32_t lhsIdx, uint32_t rhsIdx) {
                const GpuResourceRow& lhs = rows[sortSpec.isDescending ? rhsIdx : lhsIdx];
                const GpuResourceRow& rhs = rows[sortSpec.isDescending ? lhsIdx : rhsIdx];

                // Names keep the order of equal sizes stable: the tracked resources come in no particular order
                if (sortSpec.key == GPU_RESOURCE_SORT_KEY_SIZE && lhs.size != rhs.size) {
                    return lhs.size < rhs.size;
                }

                return lhs.name < rhs.name;
            });
        }
    }


    // The column whose header shows and flips the sort direction
    static int32_t GetGpuResourceSortColumn(uint32_t sortKey)
    {
        switch (sortKey) {
            case GPU_RESOURCE_SORT_KEY_SIZE: return GPU_RESOURCE_COLUMN_SIZE;
            case GPU_RESOURCE_SORT_KEY_NAME: return GPU_RESOURCE_COLUMN_NAME;
            default: return -1;
        }
    }


    // "2048x2048 BC7_SRGB_BLOCK, 12 mips" for textures, "Storage, mapped" for buffers
    static void FormatGpuResourceDetails(const GpuResourceRow& row, GpuResourceKind kind, std::span<char> outText)
    {
        CORE_ASSERT(!outText.empty());

        size_t length = 0;

        const auto Advance = [&](int writtenCount) {
            if (writtenCount > 0) {
                length = std::min(length + static_cast<size_t>(writtenCount), outText.size() - 1);
            }
        };

        outText[0] = '\0';

        if (kind == GPU_RESOURCE_KIND_TEXTURE) {
            static constexpr std::string_view FORMAT_PREFIX = "VK_FORMAT_";

            std::string_view format = string_VkFormat(row.format);

            if (format.starts_with(FORMAT_PREFIX)) {
                format.remove_prefix(FORMAT_PREFIX.size());
            }

            Advance(snprintf(outText.data(), outText.size(), "%ux%u", row.extent.width, row.extent.height));

            if (row.extent.depth > 1) {
                Advance(snprintf(outText.data() + length, outText.size() - length, "x%u", row.extent.depth));
            }

            Advance(snprintf(outText.data() + length, outText.size() - length, " %s", format.data()));

            if (row.mipCount > 1) {
                Advance(snprintf(outText.data() + length, outText.size() - length, ", %u mips", row.mipCount));
            }

            if (row.layerCount > 1) {
                Advance(snprintf(outText.data() + length, outText.size() - length, ", %u layers", row.layerCount));
            }

            return;
        }

        const std::pair<bool, const char*> usages[] = {
            { row.isConstantBuffer,     "Uniform" },
            { row.isStorageBuffer,      "Storage" },
            { row.isIndexBuffer,        "Index" },
            { row.isDescriptorBuffer,   "Descriptor" },
            { row.isPersistentlyMapped, "mapped" },
        };

        for (const auto& [hasUsage, pName] : usages) {
            if (hasUsage) {
                Advance(snprintf(outText.data() + length, outText.size() - length, "%s%s", length > 0 ? ", " : "", pName));
            }
        }
    }


    static void DrawMemorySummary(const VmaBudget& vramBudget, bool isMemoryBudgetExtEnabled)
    {
        ImGui::TextColored(MEMORY_VRAM_USAGE_COLOR, "VRAM usage");

        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 2.f);
        ImGui::TextUnformatted(FormatBytes(vramBudget.usage).data());
        ImGui::PopFont();

        ImGui::TextDisabled("budget");
        ImGui::SameLine();
        ImGui::TextUnformatted(FormatBytes(vramBudget.budget).data());

        ImGui::TextDisabled("used");
        ImGui::SameLine();
        ImGui::Text("%.1f%%", GetRatio(vramBudget.usage, vramBudget.budget) * 100.f);

        ImGui::TextDisabled("peak");
        ImGui::SameLine();
        ImGui::TextUnformatted(FormatBytes(static_cast<VkDeviceSize>(static_cast<double>(s_memoryHistory.peakVramUsageMb) * BYTES_PER_MB)).data());
        ImGui::SetItemTooltip("Highest sampled usage since the start");

        if (!isMemoryBudgetExtEnabled) {
            ImGui::TextDisabled("(estimated)");
            ImGui::SetItemTooltip("VK_EXT_memory_budget isn't supported: the usage counts the allocator's blocks only "
                "and the budget is 80%% of the heap size");
        }
    }


    // The bar is the budget: segments fill it in order, the rest is the free budget. A legend with the sizes follows the bar.
    static void DrawMemoryBudgetBar(std::span<const MemoryBarSegment> segments, VkDeviceSize budgetBytes)
    {
        const ImGuiStyle& style = ImGui::GetStyle();

        const float width = glm::max(ImGui::GetContentRegionAvail().x, 1.f);
        const float height = ImGui::GetFontSize() * 0.9f;
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float rightX = pos.x + width;

        ImGui::InvisibleButton("##MemoryBudget", ImVec2(width, height));
        const bool isHovered = ImGui::IsItemHovered();

        ImDrawList* pDrawList = ImGui::GetWindowDrawList();
        pDrawList->AddRectFilled(pos, ImVec2(rightX, pos.y + height), ImGui::GetColorU32(ImGuiCol_FrameBg));

        const float mouseX = ImGui::GetIO().MousePos.x;

        VkDeviceSize usedBytes = 0;
        float x = pos.x;

        for (const MemoryBarSegment& segment : segments) {
            usedBytes += segment.bytes;

            const float segmentWidth = width * GetRatio(segment.bytes, budgetBytes);

            if (segmentWidth <= 0.f || x >= rightX) {
                continue;
            }

            const float segmentEndX = glm::min(x + segmentWidth, rightX);
            // A 1 pixel gap keeps neighbouring segments apart
            const float fillEndX = segmentEndX - x > 3.f ? segmentEndX - 1.f : segmentEndX;

            const ImVec2 segmentMin(x, pos.y);
            const ImVec2 segmentMax(fillEndX, pos.y + height);

            pDrawList->AddRectFilled(segmentMin, segmentMax, ImGui::ColorConvertFloat4ToU32(segment.color));

            if (isHovered && mouseX >= x && mouseX < segmentEndX) {
                pDrawList->AddRect(segmentMin, segmentMax, ImGui::GetColorU32(ImGuiCol_Text));

                ImGui::SetTooltip("%s\n%s | %.1f%% of budget", segment.pName, FormatBytes(segment.bytes).data(),
                    GetRatio(segment.bytes, budgetBytes) * 100.f);
            }

            x = segmentEndX;
        }

        const VkDeviceSize freeBytes = GetPositiveDiff(budgetBytes, usedBytes);

        if (isHovered && mouseX >= x) {
            ImGui::SetTooltip("Free budget\n%s", FormatBytes(freeBytes).data());
        }

        // Legend items wrap to the next line if they don't fit
        const float markerWidth = ImGui::GetFontSize() * 0.55f + style.ItemInnerSpacing.x;
        const float itemSpacing = style.ItemSpacing.x * 2.f;

        const auto DrawLegendItem = [&](const char* pName, VkDeviceSize bytes, const ImVec4& color, bool isFirst) {
            const std::array<char, 16> bytesText = FormatBytes(bytes);
            const float itemWidth = markerWidth + ImGui::CalcTextSize(pName).x + style.ItemInnerSpacing.x + ImGui::CalcTextSize(bytesText.data()).x;

            if (!isFirst && ImGui::GetItemRectMax().x + itemSpacing + itemWidth <= rightX) {
                ImGui::SameLine(0.f, itemSpacing);
            }

            DrawMarkedText(pName, ImGui::ColorConvertFloat4ToU32(color), true);
            ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
            ImGui::TextDisabled("%s", bytesText.data());
        };

        for (size_t i = 0; i < segments.size(); ++i) {
            DrawLegendItem(segments[i].pName, segments[i].bytes, segments[i].color, i == 0);
        }

        DrawLegendItem("Free budget", freeBytes, style.Colors[ImGuiCol_FrameBg], segments.empty());
    }


    static void DrawMemoryHeapsTable(const VkPhysicalDeviceMemoryProperties& memProps, std::span<const VmaBudget> budgets)
    {
        static constexpr ImGuiTableFlags TABLE_FLAGS = ImGuiTableFlags_Resizable | ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersV | ImGuiTableFlags_BordersOuterH;

        if (!ImGui::BeginTable("##MemoryHeaps", MEMORY_HEAP_COLUMN_COUNT, TABLE_FLAGS)) {
            return;
        }

        SetupStatsTableColumns(MEMORY_HEAP_COLUMNS);

        bool isDescending = false; // the heaps aren't sorted
        DrawStatsHeaderRow(MEMORY_HEAP_COLUMNS, -1, isDescending);

        for (uint32_t heapIdx = 0; heapIdx < memProps.memoryHeapCount; ++heapIdx) {
            const VkMemoryHeap& heap = memProps.memoryHeaps[heapIdx];
            const VmaBudget& budget = budgets[heapIdx];
            const VmaStatistics& stats = budget.statistics;

            const float usage = GetRatio(budget.usage, budget.budget);

            ImGui::TableNextRow();

            if (ImGui::TableNextColumn()) {
                ImGui::Text("Heap %u: %s", heapIdx, GetMemoryHeapName(heap.flags));
                ImGui::SetItemTooltip("Size: %s", FormatBytes(heap.size).data());
            }

            if (ImGui::TableNextColumn()) {
                DrawShareBar(usage, GetBudgetUsageColor(usage));
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(budget.usage);
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(budget.budget);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%.1f%%", usage * 100.f);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%u", stats.blockCount);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%u", stats.allocationCount);
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(stats.allocationBytes);
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(GetPositiveDiff(stats.blockBytes, stats.allocationBytes));
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(GetPositiveDiff(budget.usage, stats.blockBytes));
            }
        }

        ImGui::EndTable();
    }


    static void DrawGpuResourceRow(const GpuResourceRow& row, GpuResourceKind kind, ImU32 color, VkDeviceSize totalBytes,
        const VkPhysicalDeviceMemoryProperties& memProps)
    {
        static constexpr ImGuiTreeNodeFlags ROW_FLAGS = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAllColumns;

        const float share = GetRatio(row.size, totalBytes);

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(GPU_RESOURCE_COLUMN_NAME);

        // The label is drawn after the node to put the marker before it
        ImGui::TreeNodeEx("##Resource", ROW_FLAGS, "%s", "");
        ImGui::SameLine(0.f, 0.f);
        DrawMarkedText(row.name.c_str(), color, false);

        if (ImGui::TableNextColumn()) {
            DrawShareBar(share, color);
        }

        if (ImGui::TableNextColumn()) {
            ImGui::TextUnformatted(FormatBytes(row.size).data());
        }

        if (ImGui::TableNextColumn()) {
            ImGui::Text("%.1f%%", share * 100.f);
        }

        if (ImGui::TableNextColumn()) {
            ImGui::TextUnformatted(GetMemoryTypeName(memProps.memoryTypes[row.memoryTypeIndex].propertyFlags));
        }

        if (ImGui::TableNextColumn()) {
            std::array<char, 128> details = {};
            FormatGpuResourceDetails(row, kind, details);

            ImGui::TextUnformatted(details.data());
        }
    }


    static void DrawGpuResourcesTable(MemoryTabState& state, const VkPhysicalDeviceMemoryProperties& memProps)
    {
        static constexpr float TABLE_ROW_COUNT = 18.f;
        // No horizontal scrolling: columns shrink to stay visible when the window is narrow
        static constexpr ImGuiTableFlags TABLE_FLAGS = ImGuiTableFlags_Resizable | ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersV | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_ScrollY;
        static constexpr ImGuiTreeNodeFlags GROUP_FLAGS = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_DefaultOpen;

        const ImVec2 tableSize(0.f, ImGui::GetTextLineHeightWithSpacing() * TABLE_ROW_COUNT);

        if (!ImGui::BeginTable("##GpuResources", GPU_RESOURCE_COLUMN_COUNT, TABLE_FLAGS, tableSize)) {
            return;
        }

        SetupStatsTableColumns(GPU_RESOURCE_COLUMNS);
        ImGui::TableSetupScrollFreeze(0, 1);

        DrawStatsHeaderRow(GPU_RESOURCE_COLUMNS, GetGpuResourceSortColumn(state.sortSpec.key), state.sortSpec.isDescending);

        VkDeviceSize totalBytes = 0;

        for (VkDeviceSize bytes : state.resourceBytes) {
            totalBytes += bytes;
        }

        const bool isFilterActive = state.filter.IsActive();

        for (uint32_t kind = 0; kind < GPU_RESOURCE_KIND_COUNT; ++kind) {
            const std::vector<GpuResourceRow>& rows = state.resources[kind];
            const std::vector<uint32_t>& visibleIndices = state.visibleResourceIndices[kind];

            if (isFilterActive && visibleIndices.empty()) {
                continue;
            }

            const ImU32 color = ImGui::ColorConvertFloat4ToU32(GPU_RESOURCE_KIND_COLORS[kind]);
            const VkDeviceSize kindBytes = state.resourceBytes[kind];
            const float share = GetRatio(kindBytes, totalBytes);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(GPU_RESOURCE_COLUMN_NAME);

            if (isFilterActive) {
                ImGui::SetNextItemOpen(true);
            }

            const bool isOpen = ImGui::TreeNodeEx(GPU_RESOURCE_KIND_NAMES[kind], GROUP_FLAGS, "%s", "");

            ImGui::SameLine(0.f, 0.f);
            DrawMarkedText(GPU_RESOURCE_KIND_NAMES[kind], color, true);
            ImGui::SameLine();
            ImGui::TextDisabled("%zu", rows.size());

            if (ImGui::TableNextColumn()) {
                DrawShareBar(share, color);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::TextUnformatted(FormatBytes(kindBytes).data());
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%.1f%%", share * 100.f);
            }

            if (!isOpen) {
                continue;
            }

            // All the rows have the same height: only the visible ones are drawn
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(visibleIndices.size()));

            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const uint32_t rowIdx = visibleIndices[static_cast<size_t>(i)];

                    ImGui::PushID(static_cast<int>(rowIdx));
                    DrawGpuResourceRow(rows[rowIdx], static_cast<GpuResourceKind>(kind), color, totalBytes, memProps);
                    ImGui::PopID();
                }
            }

            ImGui::TreePop();
        }

        ImGui::EndTable();
    }


    static void DrawMemoryStats(MemoryTabState& state, bool isMemoryBudgetExtEnabled)
    {
        static constexpr float PLOT_LINE_COUNT = 7.f;

        const VkPhysicalDeviceMemoryProperties& memProps = vkn::PhysicalDevice::Inst().GetMemoryProperties();
        const uint32_t vramHeapIdx = GetVramHeapIndex(memProps);

        std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets = {};
        vmaGetHeapBudgets(vkn::Allocator::Inst().Get(), budgets.data());

        const VmaBudget& vramBudget = budgets[vramHeapIdx];

        CollectGpuResources(state);

        const PlotSeries series = { "VRAM usage", &s_memoryHistory.vramUsageMb, MEMORY_VRAM_USAGE_COLOR };

        if (ImGui::BeginTable("##MemorySummary", 2, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("##Numbers", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.f);
            ImGui::TableSetupColumn("##Plot", ImGuiTableColumnFlags_WidthStretch);

            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            DrawMemorySummary(vramBudget, isMemoryBudgetExtEnabled);

            ImGui::TableNextColumn();
            DrawHistoryPlot(series, MEMORY_HISTORY_PLOT_DESC, state.plotFit, ImGui::GetTextLineHeightWithSpacing() * PLOT_LINE_COUNT);

            ImGui::EndTable();
        }

        // What the VRAM budget is taken by
        std::array<VkDeviceSize, GPU_RESOURCE_KIND_COUNT> vramResourceBytes = {};

        for (uint32_t kind = 0; kind < GPU_RESOURCE_KIND_COUNT; ++kind) {
            for (const GpuResourceRow& row : state.resources[kind]) {
                if (memProps.memoryTypes[row.memoryTypeIndex].heapIndex == vramHeapIdx) {
                    vramResourceBytes[kind] += row.size;
                }
            }
        }

        const VmaStatistics& vramStats = vramBudget.statistics;
        const VkDeviceSize vramTrackedBytes = vramResourceBytes[GPU_RESOURCE_KIND_TEXTURE] + vramResourceBytes[GPU_RESOURCE_KIND_BUFFER];
        const VkDeviceSize vramOtherAllocationBytes = GetPositiveDiff(vramStats.allocationBytes, vramTrackedBytes);

        std::array<MemoryBarSegment, 5> vramSegments = {};
        size_t vramSegmentCount = 0;

        vramSegments[vramSegmentCount++] = { "Textures", vramResourceBytes[GPU_RESOURCE_KIND_TEXTURE], MEMORY_TEXTURES_COLOR };
        vramSegments[vramSegmentCount++] = { "Buffers",  vramResourceBytes[GPU_RESOURCE_KIND_BUFFER],  MEMORY_BUFFERS_COLOR };

        // Allocator memory not owned by a vkn::Buffer or vkn::Texture
        if (vramOtherAllocationBytes > 0) {
            vramSegments[vramSegmentCount++] = { "Other allocations", vramOtherAllocationBytes, MEMORY_OTHER_ALLOCATIONS_COLOR };
        }

        vramSegments[vramSegmentCount++] = { "Free in blocks",    GetPositiveDiff(vramStats.blockBytes, vramStats.allocationBytes), MEMORY_FREE_IN_BLOCKS_COLOR };
        vramSegments[vramSegmentCount++] = { "Outside allocator", GetPositiveDiff(vramBudget.usage, vramStats.blockBytes),          MEMORY_OUTSIDE_ALLOCATOR_COLOR };

        DrawMemoryBudgetBar(std::span<const MemoryBarSegment>(vramSegments.data(), vramSegmentCount), vramBudget.budget);

        ImGui::Spacing();

        ImGui::TextDisabled("HEAPS");
        DrawMemoryHeapsTable(memProps, std::span<const VmaBudget>(budgets.data(), memProps.memoryHeapCount));

        ImGui::Spacing();

        DrawListControls("RESOURCES", GPU_RESOURCE_SORT_KEYS, state.sortSpec, state.filter, "Filter resources...",
            "Comma separated names, '-' excludes: \"rt,-staging\"");

        UpdateVisibleGpuResources(state);
        DrawGpuResourcesTable(state, memProps);
    }


    void DrawMemoryStatsTab(bool isMemoryBudgetExtEnabled)
    {
        static MemoryTabState s_state;
        DrawMemoryStats(s_state, isMemoryBudgetExtEnabled);
    }
}
#endif
