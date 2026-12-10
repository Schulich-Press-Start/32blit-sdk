#pragma once

#include "numeric_expression.hpp"
#include "toolbar.hpp"
#include "layout_math.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <string>
#include <string_view>

namespace editor {
  /// @brief Draft text for one numeric box.
  ///
  /// Edits stay unapplied until Enter or focus loss.
  struct NumericTextDraft {
    std::string value, original, error;
    bool initialized = false;

    bool pending() const { return initialized && (value != original || !error.empty()); }
    /// @brief Adopts the authoritative value unless the user has an unapplied edit.
    void refresh(std::string_view current) {
      if(!initialized || (!pending() && current != original)) {
        value.assign(current.data(), current.size());
        original = value;
        error.clear();
        initialized = true;
      }
    }
  };

  /// @brief Typed entry with expression support.
  ///
  /// Enter or focus loss ends editing (`finished`). Returns true when `normalized` holds a new valid value for the caller
  /// to apply; the caller must then set value and original to it. Invalid input stays in `value` with `error` set; it is
  /// never clamped or silently discarded.
  /// @param label ImGui label of the input.
  /// @param type Field type the expression must produce.
  /// @param normalized Receives the formatted value on commit.
  /// @return True when a new valid value was entered.
  inline bool numeric_text_input(const char *label, std::string &value, std::string &original, std::string &error,
                                 sdk::FieldType type, std::string &normalized, float width = -1.0f,
                                 bool centered = false, bool *finished = nullptr) {
    width = width < 0.0f ? ImGui::GetContentRegionAvail().x : std::max(0.0f, width);
    ImGui::SetNextItemWidth(width);
    if(centered) {
      const float padding = centered_input_padding(width, value);
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padding, ImGui::GetStyle().FramePadding.y));
    }
    const bool enter = ImGui::InputText(label, &value, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if(centered) ImGui::PopStyleVar();
    if(ImGui::IsItemEdited()) error.clear();
    const bool leave = enter || ImGui::IsItemDeactivated();
    if(finished) *finished = leave;
    if(!leave || (value == original && error.empty())) return false;
    if(!normalize_numeric_expression(type, value, normalized)) {
      error = "Invalid numeric value or expression for this field.";
      return false;
    }
    error.clear();
    if(normalized == original) {
      value = original;
      return false;
    }
    return true;
  }

  /// @brief One box for every numeric value.
  ///
  /// Drag horizontally to scrub: a drag is one Undo step on release, unless `live` reports each step. A plain click
  /// switches to typed entry, which accepts expressions. The value is shown centered, the same as component fields.
  /// @param id ImGui ID; also keys the draft text.
  /// @param value Text shown in the box, updated while dragging or typing.
  /// @param original Last committed text.
  /// @param error Error text shown under the box.
  /// @param type Field type used to format and parse values.
  /// @param normalized Receives the formatted value on commit.
  /// @param width Box width in pixels; negative fills the row.
  /// @param speed Value change per pixel while dragging.
  /// @param minimum Smallest allowed value.
  /// @param maximum Largest allowed value.
  /// @param bar Draw the value's position within [minimum, maximum] as a fill behind the number.
  /// @param live Report each drag step while the mouse is still down, instead of only on release.
  /// @return True on the frame a new value should be applied.
  inline bool numeric_box(const char *id, std::string &value, std::string &original, std::string &error,
                          sdk::FieldType type, std::string &normalized, float width = -1.0f, float speed = 1.0f,
                          double minimum = -std::numeric_limits<double>::infinity(),
                          double maximum = std::numeric_limits<double>::infinity(), bool bar = false, bool live = false) {
    width = width < 0.0f ? ImGui::GetContentRegionAvail().x : std::max(0.0f, width);
    auto &state = *ImGui::GetStateStorage();
    const ImGuiID base = ImGui::GetID(id);
    bool &editing = *state.GetBoolRef(base, false);
    bool &dragged = *state.GetBoolRef(base ^ 1u, false);
    bool &focus = *state.GetBoolRef(base ^ 2u, false);
    if(editing) {
      if(focus) {
        ImGui::SetKeyboardFocusHere();
        focus = false;
      }
      bool done = false;
      const bool committed = numeric_text_input(id, value, original, error, type, normalized, width, true, &done);
      if(done) editing = false;
      return committed;
    }

    const float height = ImGui::GetFrameHeight();
    ImGui::InvisibleButton(id, {width, height});
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    // Drag offsets start from the value at the start of the drag, so live updates never accumulate per-frame error.
    float &drag_origin = *state.GetFloatRef(base ^ 3u, 0.0f);
    if(ImGui::IsItemActivated()) {
      double at_start = 0.0;
      if(!evaluate_numeric_expression(original, at_start)) at_start = 0.0;
      drag_origin = float(at_start);
    }
    if(active && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
      const double next = drag_value(drag_origin, ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x, speed, minimum, maximum, type != sdk::FieldType::Float);
      if(format_numeric_value(type, next, value)) dragged = true;
    }
    if(hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    auto &draw = *ImGui::GetWindowDrawList();
    const ImU32 fill = ImGui::GetColorU32(active ? ImGuiCol_FrameBgActive : hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    draw.AddRectFilled(min, max, fill, ImGui::GetStyle().FrameRounding);
    if(bar && std::isfinite(minimum) && std::isfinite(maximum) && maximum > minimum) {
      // A bounded value shows its position as a fill behind the number, so it reads like a slider.
      double current = minimum;
      if(!evaluate_numeric_expression(value, current)) current = minimum;
      const float t = std::clamp(float((current - minimum) / (maximum - minimum)), 0.0f, 1.0f);
      draw.AddRectFilled(min, {min.x + (max.x - min.x) * t, max.y}, ImGui::GetColorU32(ImGuiCol_SliderGrab, 0.35f), ImGui::GetStyle().FrameRounding);
    }
    const char *text_begin = value.data(), *text_end = value.data() + value.size();
    const ImVec2 text = ImGui::CalcTextSize(text_begin, text_end);
    draw.AddText({min.x + (max.x - min.x - text.x) * 0.5f, min.y + (max.y - min.y - text.y) * 0.5f},
                 ImGui::GetColorU32(ImGuiCol_Text), text_begin, text_end);

    if(live && dragged && !ImGui::IsItemDeactivated() && value != original) {
      // Live boxes report each drag step, so the caller can apply it while the mouse is still down.
      normalized = value;
      return true;
    }
    if(!ImGui::IsItemDeactivated()) return false;
    if(dragged) {
      dragged = false;
      if(value != original) {
        normalized = value;
        return true;
      }
      value = original;
      return false;
    }
    // A plain click starts typed entry on the next frame, with the text focused.
    editing = true;
    focus = true;
    return false;
  }

  /// @brief Typed text for one numeric box, keyed by its window-scoped ImGui ID.
  ///
  /// Holds only unapplied text; otherwise the box shows the authoritative value on every frame.
  inline NumericTextDraft &numeric_draft(const char *id) {
    static std::unordered_map<ImGuiID, NumericTextDraft> drafts;
    return drafts[ImGui::GetID(id)];
  }

  /// @brief True while a box holds typed text that has not been committed.
  inline bool numeric_pending(const char *id) { return numeric_draft(id).pending(); }

  /// @brief Shared entry for one typed number.
  ///
  /// Formats `current`, runs numeric_box, and returns true with `next` set only for a committed, in-range value. The
  /// caller records one Undo step and writes `next`. Invalid or out-of-range input stays in the box with its error
  /// shown; it is never clamped.
  /// @tparam T Field value type, matching `type`.
  /// @param id ImGui ID of the box.
  /// @param type Field type of the value.
  /// @param current Committed value shown in the box.
  /// @param next Receives the new value on commit.
  /// @param width Box width in pixels; negative fills the row.
  /// @param speed Value change per pixel while dragging.
  /// @param minimum Smallest allowed value.
  /// @param maximum Largest allowed value.
  /// @param bar Show the value as a bounded fill, like a slider.
  /// @param live Commit each drag step as it happens.
  /// @return True when `next` holds a committed value.
  template <typename T>
  inline bool numeric_edit(const char *id, sdk::FieldType type, T current, T &next, float width = -1.0f,
                           float speed = 1.0f, double minimum = -std::numeric_limits<double>::infinity(),
                           double maximum = std::numeric_limits<double>::infinity(), bool bar = false, bool live = false) {
    auto &draft = numeric_draft(id);
    char text[sdk::max_value_text];
    sdk::format_value(type, &current, text, sizeof(text));
    draft.refresh(text);
    std::string normalized;
    const bool entered = numeric_box(id, draft.value, draft.original, draft.error, type, normalized, width, speed, minimum, maximum, bar, live);
    bool committed = false;
    if(entered) {
      T parsed{};
      if(!sdk::parse_value(type, normalized.c_str(), &parsed)) draft.error = "Invalid numeric value or expression for this field.";
      else if(double(parsed) < minimum || double(parsed) > maximum) draft.error = "Enter a value in range. Input is retained, not clamped.";
      else {
        draft.value = draft.original = normalized;
        draft.error.clear();
        next = parsed;
        committed = true;
      }
    }
    if(!draft.error.empty()) ImGui::TextWrapped("%s", draft.error.c_str());
    return committed;
  }

  /// @brief Two numeric boxes on one row, for X/Y or W/H values.
  ///
  /// Each axis commits on its own, so each is one Undo step. Returns true when either committed; `values` then holds the
  /// committed axis.
  /// @tparam T Field value type, matching `type`.
  /// @param x_id ImGui ID of the first box.
  /// @param y_id ImGui ID of the second box.
  /// @param type Field type of both values.
  /// @param values Current pair; the committed axis is updated in place.
  /// @param speed Value change per pixel while dragging.
  /// @param minimum Smallest allowed value for each axis.
  /// @param maximum Largest allowed value for each axis.
  /// @return True when either axis committed.
  template <typename T>
  inline bool numeric_pair(const char *x_id, const char *y_id, sdk::FieldType type, T (&values)[2], float speed = 1.0f,
                           double minimum = -std::numeric_limits<double>::infinity(),
                           double maximum = std::numeric_limits<double>::infinity()) {
    const float width = std::max(0.0f, (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f);
    const bool x = numeric_edit<T>(x_id, type, values[0], values[0], width, speed, minimum, maximum);
    ImGui::SameLine();
    const bool y = numeric_edit<T>(y_id, type, values[1], values[1], width, speed, minimum, maximum);
    return x || y;
  }
}
