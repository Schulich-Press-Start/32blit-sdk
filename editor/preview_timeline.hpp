#pragma once

#include "numeric_field.hpp"
#include "toolbar.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace editor {
  /// @brief What draw_preview_timeline() shows and changes. All times are in seconds.
  struct PreviewTimeline {
    /// Shown moment and the last one. A length of 0 greys out everything but Loop and Speed.
    float time = 0, length = 0;
    /// Playback rate; 1 is the speed in the game.
    float speed = 1;
    bool playing = false, loop = true;
    /// Part of the track to mark, such as a fade; nothing is marked while the end is not after the start.
    float mark_start = 0, mark_end = 0;
    /// Label the slider in milliseconds.
    bool milliseconds = false;
  };

  /// @brief What the user did in a timeline, and where its track is.
  struct PreviewTimelineResult {
    /// The user moved the slider: `time` holds the new moment.
    bool moved = false;
    /// The user pressed a step button: -1 back, 1 forward. Playing has been turned off.
    int step = 0;
    /// Screen x of time 0 and the width up to the full length, so other rows can line up with the slider.
    float track_x = 0, track_width = 0;
  };

  /// @brief One row with Play, single steps, Loop, Speed and a time slider.
  ///
  /// It only edits `timeline`; the caller moves the time while it plays and asks for the frames.
  /// @param id ImGui ID of the row.
  /// @param timeline State to show; updated in place.
  /// @param trailing Width in pixels to leave free after the slider.
  /// @return What the user did.
  inline PreviewTimelineResult draw_preview_timeline(const char *id, PreviewTimeline &timeline, float trailing = 0) {
    PreviewTimelineResult result;
    const auto &style = ImGui::GetStyle();
    const float font = ImGui::GetFontSize();
    ImGui::PushID(id);
    ImGui::BeginDisabled(!(timeline.length > 0));
    // One width for both labels, so the row does not move.
    const float play_width = std::max(ImGui::CalcTextSize("Play").x, ImGui::CalcTextSize("Pause").x) + style.FramePadding.x * 2;
    if(ImGui::Button(timeline.playing ? "Pause###play" : "Play###play", {play_width, 0})) timeline.playing = !timeline.playing;
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    ImGui::SameLine();
    if(ImGui::Button("<")) result.step = -1;
    item_tooltip("One frame back");
    ImGui::SameLine(0, style.ItemInnerSpacing.x);
    if(ImGui::Button(">")) result.step = 1;
    item_tooltip("One frame forward");
    ImGui::PopItemFlag();
    if(result.step) timeline.playing = false;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Checkbox("Loop", &timeline.loop);
    ImGui::SameLine();
    ImGui::TextUnformatted("Speed");
    ImGui::SameLine(0, style.ItemInnerSpacing.x);
    numeric_edit<float>("##speed", sdk::FieldType::Float, timeline.speed, timeline.speed, font * 3.5f, .01f, .01, 10);
    item_tooltip("Speed of this preview. 1 is the speed in the game.");
    ImGui::SameLine();

    ImGui::BeginDisabled(!(timeline.length > 0));
    const float unit = timeline.milliseconds ? 1000.0f : 1.0f;
    char format[48];
    std::snprintf(format, sizeof(format), timeline.milliseconds ? "%%.0f / %.0f ms" : "%%.2f / %.2f s", timeline.length * unit);
    float shown = std::clamp(timeline.time, 0.0f, std::max(timeline.length, 0.0f)) * unit;
    ImGui::SetNextItemWidth(std::max(font * 6, ImGui::GetContentRegionAvail().x - trailing));
    if(slider_field("##time", shown, 0, std::max(timeline.length * unit, .001f), format)) {
      timeline.time = shown / unit;
      result.moved = true;
    }
    ImGui::EndDisabled();
    // The same inset as the slider's grab: two pixels and half its width on each side.
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    const float inset = 2 + style.GrabMinSize * .5f;
    result.track_x = low.x + inset;
    result.track_width = std::max(0.0f, high.x - low.x - inset * 2);
    if(timeline.length > 0 && timeline.mark_end > timeline.mark_start) {
      const auto at = [&](float time) {
        return result.track_x + result.track_width * std::clamp(time / timeline.length, 0.0f, 1.0f);
      };
      ImGui::GetWindowDrawList()->AddRectFilled({at(timeline.mark_start), high.y - font * .2f}, {at(timeline.mark_end), high.y},
                                                warning_text_color());
    }
    ImGui::PopID();
    return result;
  }
}
