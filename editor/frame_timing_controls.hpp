#pragma once

#include <imgui.h>
#include <cstdint>
#include <string>
#include <utility>
#include <cstddef>
#include <cstdio>
namespace editor {
  /// @brief Lists animation frames as "N. <cell> <id> - <ms> ms" rows and lets the user select one.
  /// @tparam Frames Indexable container whose items have `cell` and `duration_ms`.
  /// @param id ImGui ID of the list box.
  /// @param cell_label Word shown before each frame's cell ID, such as "Tile".
  /// @param frames Frames to list; only visible rows are formatted.
  /// @param selection Index of the selected frame, updated on click.
  /// @param size List box size, as for ImGui::BeginListBox().
  template<class Frames>
  void draw_frame_timing_list(const char *id, const char *cell_label, const Frames &frames,
                              std::size_t &selection, ImVec2 size) {
    if(!ImGui::BeginListBox(id, size)) return;
    ImGuiListClipper rows;
    rows.Begin(static_cast<int>(frames.size()));
    while(rows.Step()) for(int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
      const auto &frame = frames[i];
      char label[80];
      std::snprintf(label, sizeof(label), "%d. %s %u - %u ms###frame%d", i + 1, cell_label,
                    unsigned(frame.cell), unsigned(frame.duration_ms), i);
      if(ImGui::Selectable(label, selection == static_cast<std::size_t>(i))) selection = i;
    }
    ImGui::EndListBox();
  }

  /// @brief One Undo step for a frame duration edit. The same entry serves Undo and Redo by swapping values.
  struct FrameDurationChange {
    /// Name of the animation or clip that owns the frame.
    std::string animation;
    /// Frame index within the animation.
    size_t frame=0;
    /// Cell the frame shows, selected again when the step is applied; and the other duration in milliseconds.
    uint32_t cell=0,previous=0;
    /// @brief Swaps the stored duration with the live one, turning an Undo step into its Redo step.
    /// @param value The frame's current duration in milliseconds.
    void exchange(uint32_t &value) {std::swap(value,previous);}
  };
}
