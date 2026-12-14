#pragma once

#include "layout_math.hpp"
#include "toolbar.hpp"

#include <algorithm>
#include <imgui.h>

/// @file atlas_zoom.hpp
/// Zoom control shared by the image atlases (tileset tiles, sprite cells): an integer zoom slider in the panel's
/// toolbar row and Ctrl+wheel over the atlas. A stored zoom of 0 means "fit the panel width".

namespace editor {
  /// Largest atlas zoom step.
  constexpr int max_atlas_zoom = 8;

  /// @brief Toolbar slider for an atlas zoom.
  /// @param stored Zoom kept in the panel state; 0 until the user picks one (then the fitted zoom shows).
  /// @param current Zoom drawn this frame: `stored`, or the fitted zoom while `stored` is 0.
  inline void atlas_zoom_slider(int &stored, int current) {
    toolbar_next("Zoom 8x");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    if(slider_field("##atlas zoom", current, 1, max_atlas_zoom, "Zoom %dx")) stored = current;
    ImGui::SetItemTooltip("Atlas zoom. Ctrl+wheel over the atlas also zooms.");
  }

  /// @brief Ctrl+wheel zoom over the atlas item drawn just before this call; a plain wheel keeps scrolling.
  /// @param stored Zoom kept in the panel state, stepped by one per wheel notch.
  /// @param current Zoom drawn this frame.
  inline void atlas_zoom_wheel(int &stored, int current) {
    const auto &io = ImGui::GetIO();
    if(!io.KeyCtrl) return;
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    if(ImGui::IsItemHovered() && io.MouseWheel != 0.0f)
      stored = std::clamp(current + (io.MouseWheel > 0 ? 1 : -1), 1, max_atlas_zoom);
  }
}
