#pragma once

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include "layout_math.hpp"

namespace editor {
/// @brief Orientation of a two-pane split.
///
/// Chosen by choose_split_axis() from the space the host offers, never by the caller, so every split in the editor
/// reflows the same way when its panel moves.
  enum class SplitAxis { Columns, Rows };

/// @brief Divider position for each orientation, and whether the user has dragged it there.
///
/// Both orientations are kept, so a pane that changes orientation returns to the position last used in that orientation.
  struct SplitState {
    /// @param columns Initial first-pane share when side by side.
    /// @param rows Initial first-pane share when stacked.
    SplitState(float columns = 0.5f, float rows = 0.5f) : ratio{columns, rows} {}
    /// First pane's share of the space, indexed by SplitAxis (Columns, then Rows).
    float ratio[2];
    /// Set once the user drags the divider; until then a preferred_first size wins over the ratio.
    bool user_moved[2]{};
  };

/// @brief Divider ID, child windows and size rules for one split_pane() call.
  struct SplitOptions {
    /// Divider ID.
    const char *id;
    /// Child window names; they also keep each pane's scroll position.
    const char *first_name, *second_name;
    /// Pixel minimums along the split axis.
    float min_first = 0.0f, min_second = 0.0f;
    /// Content-fit size for the first pane until the user drags the divider.
    float preferred_first = -1.0f;
    /// Every editor split is boxed; a call site may pass None to opt out.
    ImGuiChildFlags child_flags = ImGuiChildFlags_Borders;
    /// Window flags of the first pane, such as a horizontal scrollbar for wide content.
    ImGuiWindowFlags first_window_flags = 0;
  };

/// @brief Picks the split orientation for a region.
/// @param available Region size in pixels.
/// @return Columns when both panes keep a usable width and the region is clearly wider than tall; Rows otherwise.
  inline SplitAxis choose_split_axis(ImVec2 available) {
    const float minimum_width = ImGui::GetFrameHeight() * 24.0f;
    return available.x >= minimum_width && available.x >= available.y * 1.15f ? SplitAxis::Columns : SplitAxis::Rows;
  }

  namespace detail {
    inline void draw_divider(const char *id, bool columns, ImVec2 size, float &ratio, bool &moved, float first,
                             float total, float min_first, float min_second) {
      ImGui::InvisibleButton(id, size);
      const bool hovered = ImGui::IsItemHovered();
      const bool active = ImGui::IsItemActive();
      if(hovered || active) ImGui::SetMouseCursor(columns ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
      if(active && total > 1.0f) {
        const auto &io = ImGui::GetIO();
        const float delta = columns ? io.MouseDelta.x : io.MouseDelta.y;
        // Dragging is clamped exactly like the layout, so the divider can never move past a pane's minimum.
        const float dragged = split_first_extent(total, (first + delta) / total, min_first, min_second);
        ratio = dragged / total;
        moved = true;
      }
      const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
      const ImU32 color = ImGui::GetColorU32(active ? ImGuiCol_SeparatorActive : hovered ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator);
      const float thickness = hovered || active ? 2.0f : 1.0f;
      auto &draw = *ImGui::GetWindowDrawList();
      if(columns) {
        const float mid_x = std::floor((p0.x + p1.x) * 0.5f);
        draw.AddLine({mid_x, p0.y}, {mid_x, p1.y}, color, thickness);
        const float grip = std::min(36.0f, (p1.y - p0.y) * 0.25f);
        const float mid_y = (p0.y + p1.y) * 0.5f;
        draw.AddRectFilled({mid_x - 1.5f, mid_y - grip * 0.5f}, {mid_x + 1.5f, mid_y + grip * 0.5f}, color, 1.5f);
      } else {
        const float mid_y = std::floor((p0.y + p1.y) * 0.5f);
        draw.AddLine({p0.x, mid_y}, {p1.x, mid_y}, color, thickness);
        const float grip = std::min(36.0f, (p1.x - p0.x) * 0.25f);
        const float mid_x = (p0.x + p1.x) * 0.5f;
        draw.AddRectFilled({mid_x - grip * 0.5f, mid_y - 1.5f}, {mid_x + grip * 0.5f, mid_y + 1.5f}, color, 1.5f);
      }
    }
  }

/// @brief Draws two panes separated by a draggable divider, filling the current content region.
///
/// `first` and `second` draw into child windows. Every split in the editor goes through here, so changing the
/// orientation policy, the divider, or the minimum-size rules changes all of them.
/// @tparam First Callable that draws the first pane's contents.
/// @tparam Second Callable that draws the second pane's contents.
/// @param state Persistent divider position and user-moved flags for this split.
/// @param options Divider ID, child window names, minimum sizes, and content-fit size.
  template <class First, class Second>
  inline void split_pane(SplitState &state, const SplitOptions &options, First &&first, Second &&second) {
    const auto &style = ImGui::GetStyle();
    const ImVec2 region = ImGui::GetContentRegionAvail();
    const SplitAxis axis = choose_split_axis(region);
    const bool columns = axis == SplitAxis::Columns;
    const size_t slot = columns ? 0 : 1;
    const float gap = std::max(6.0f, ImGui::GetFrameHeight() * 0.28f);
    // Item spacing on both sides of the divider is spent here, so the panes and divider fill the region exactly.
    const ImVec2 inner{std::max(0.0f, region.x - (columns ? 2.0f * style.ItemSpacing.x : 0.0f)),
                       std::max(0.0f, region.y - (columns ? 0.0f : 2.0f * style.ItemSpacing.y))};
    const float total = std::max(0.0f, (columns ? inner.x : inner.y) - gap);
    // Minimums and the ratio clamp are applied by split_first_extent, the unit-tested split arithmetic.
    float &ratio = state.ratio[slot];
    bool &moved = state.user_moved[slot];
    if(!moved && options.preferred_first >= 0.0f && total > 0.0f) ratio = options.preferred_first / total;
    const float first_extent = split_first_extent(total, ratio, options.min_first, options.min_second);
    const float second_extent = total - first_extent;

    const ImVec2 first_size = columns ? ImVec2(first_extent, inner.y) : ImVec2(inner.x, first_extent);
    const ImVec2 second_size = columns ? ImVec2(second_extent, inner.y) : ImVec2(inner.x, second_extent);
    const ImVec2 divider_size = columns ? ImVec2(gap, inner.y) : ImVec2(inner.x, gap);

    if(ImGui::BeginChild(options.first_name, first_size, options.child_flags, options.first_window_flags)) first();
    ImGui::EndChild();
    if(columns) ImGui::SameLine();
    detail::draw_divider(options.id, columns, divider_size, ratio, moved, first_extent, total, options.min_first, options.min_second);
    if(columns) ImGui::SameLine();
    if(ImGui::BeginChild(options.second_name, second_size, options.child_flags)) second();
    ImGui::EndChild();
  }
}
