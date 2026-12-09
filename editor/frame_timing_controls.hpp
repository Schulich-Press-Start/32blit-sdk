#pragma once

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include "toolbar.hpp"
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <algorithm>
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

  struct FrameDurationDraft {
    std::string text,source_text;
    uint32_t source=0;
    bool initialized=false;
    bool pending() const {return initialized && text!=source_text;}
    void reset(uint32_t value) {source=value;text=source_text=std::to_string(value);initialized=true;}
    void refresh(uint32_t value) {if(!initialized || (!pending() && source!=value)) reset(value);}
    bool parse(uint32_t maximum,uint32_t &value) const {
      if(text.empty()) return false;
      const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
      return result.ec==std::errc{} && result.ptr==text.data()+text.size() && value>=1 && value<=maximum;
    }
    bool apply(uint32_t &value,uint32_t maximum) {
      uint32_t parsed;if(value!=source || !parse(maximum,parsed)) return false;
      const bool changed=value!=parsed;value=parsed;reset(value);return changed;
    }
  };
  template<class Drafts> bool pending_frame_durations(const Drafts &drafts) {
    for(const auto &[key,draft]:drafts) if(draft.pending()) return true;
    return false;
  }
  struct FrameDurationChange {
    std::string animation;
    size_t frame=0;
    uint32_t cell=0,previous=0;
    void exchange(uint32_t &value) {std::swap(value,previous);}
  };

  inline bool input_frame_duration(FrameDurationDraft &draft,uint32_t &duration,uint32_t maximum,int step=1) {
    draft.refresh(duration);
    ImGui::TextUnformatted("Duration (ms)");ImGui::SetNextItemWidth(-1);
    const bool enter=ImGui::InputText("##duration",&draft.text,ImGuiInputTextFlags_EnterReturnsTrue);
    uint32_t parsed=0;const bool valid=draft.parse(maximum,parsed) && draft.source==duration;
    bool changed=false;
    if(draft.pending()) {
      if(draft.source!=duration) ImGui::TextWrapped("This frame changed while input was pending. Discard input before editing its current duration.");
      else if(!valid) ImGui::TextWrapped("Enter a whole number from 1 to %u ms. Input is retained, not clamped or saved.",maximum);
      else ImGui::TextDisabled("Unapplied duration · Enter or Set duration");
      ImGui::BeginDisabled(!valid);
      if((ImGui::SmallButton("Set duration") || enter) && valid) changed=draft.apply(duration,maximum);
      ImGui::EndDisabled();toolbar_next("Discard input");
      if(ImGui::SmallButton("Discard input")) draft.reset(duration);
    }
    if(step>0) {
      const uint32_t amount=uint32_t(step);
      ImGui::BeginDisabled(!valid || parsed<=amount);
      if(ImGui::SmallButton("-1 ms")) {draft.text=std::to_string(parsed-amount);changed=draft.apply(duration,maximum);}
      ImGui::EndDisabled();toolbar_next("+1 ms");
      ImGui::BeginDisabled(!valid || uint64_t(parsed)+amount>maximum);
      if(ImGui::SmallButton("+1 ms")) {draft.text=std::to_string(uint64_t(parsed)+amount);changed=draft.apply(duration,maximum);}
      ImGui::EndDisabled();
    }
    return changed;
  }
}
