#pragma once

#include <imgui.h>
#include <cstdint>
#include <string>
#include <utility>
#include <cstddef>
#include <cstdio>
namespace editor {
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

  struct FrameDurationChange {
    std::string animation;
    size_t frame=0;
    uint32_t cell=0,previous=0;
    void exchange(uint32_t &value) {std::swap(value,previous);}
  };
}
