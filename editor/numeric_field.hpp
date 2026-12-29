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
    /// Text in the box, and the committed text it started from.
    std::string value, original;
    /// Why the typed text was not applied; empty when it is valid.
    std::string error;
    /// False until the first refresh() adopts a value.
    bool initialized = false;

    /// @brief Reports whether the box holds an edit that has not been applied.
    /// @return True when the text differs from the committed value or carries an error.
    bool pending() const { return initialized && (value != original || !error.empty()); }
    /// @brief Adopts the authoritative value unless the user has an unapplied edit.
    /// @param current Formatted committed value, refreshed every frame.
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
  /// @param value Text in the box, edited in place.
  /// @param original Committed text; Enter on unchanged text is not a commit.
  /// @param error Set when the text does not evaluate; cleared on the next keystroke.
  /// @param type Field type the expression must produce.
  /// @param normalized Receives the formatted value on commit.
  /// @param width Box width in pixels; negative fills the row.
  /// @param centered Centre the text in the box, as numeric_box() does.
  /// @param finished Optional; set to true on the frame editing ends.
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
  /// Drag horizontally to scrub: a drag is one Undo step on release. A plain click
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
  /// @return True on the frame a new value should be applied.
  inline bool numeric_box(const char *id, std::string &value, std::string &original, std::string &error,
                          sdk::FieldType type, std::string &normalized, float width = -1.0f, float speed = 1.0f,
                          double minimum = -std::numeric_limits<double>::infinity(),
                          double maximum = std::numeric_limits<double>::infinity()) {
    width = width < 0.0f ? ImGui::GetContentRegionAvail().x : std::max(0.0f, width);
    auto &state = *ImGui::GetStateStorage();
    const ImGuiID base = ImGui::GetID(id);
    // The box's extra flags live in the window's state storage under keys derived from its ID. XOR with small
    // constants keeps them distinct from the box's own key without hashing again; the cost is a (very unlikely)
    // collision with another widget whose ID differs from this one only in the two lowest bits.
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
    // The origin is a double: a float would move a UInt32 above 2^24 on the first pixel of a drag.
    static std::unordered_map<ImGuiID, double> drag_origins;
    double &drag_origin = drag_origins[base];
    if(ImGui::IsItemActivated() && !evaluate_numeric_expression(original, drag_origin)) drag_origin = 0.0;
    if(active && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
      const double next = drag_value(drag_origin, ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x, speed, minimum, maximum, type != sdk::FieldType::Float);
      if(format_numeric_value(type, next, value)) dragged = true;
    }
    if(hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

    const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    auto &draw = *ImGui::GetWindowDrawList();
    const ImU32 fill = ImGui::GetColorU32(active ? ImGuiCol_FrameBgActive : hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    draw.AddRectFilled(min, max, fill, ImGui::GetStyle().FrameRounding);
    const char *text_begin = value.data(), *text_end = value.data() + value.size();
    const ImVec2 text = ImGui::CalcTextSize(text_begin, text_end);
    draw.AddText({min.x + (max.x - min.x - text.x) * 0.5f, min.y + (max.y - min.y - text.y) * 0.5f},
                 ImGui::GetColorU32(ImGuiCol_Text), text_begin, text_end);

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

  /// @brief Unapplied typed text of every numeric box, keyed by the box's window-scoped ImGui ID.
  /// @return The shared draft table.
  inline std::unordered_map<ImGuiID, NumericTextDraft> &numeric_drafts() {
    static std::unordered_map<ImGuiID, NumericTextDraft> drafts;
    return drafts;
  }

  /// @brief Typed text for one numeric box, keyed by its window-scoped ImGui ID.
  ///
  /// Holds only unapplied text; otherwise the box shows the authoritative value on every frame.
  /// @param id ImGui ID of the box, in the current ID scope.
  /// @return The box's draft.
  inline NumericTextDraft &numeric_draft(const char *id) { return numeric_drafts()[ImGui::GetID(id)]; }

  /// @brief Reports whether a box holds typed text that has not been committed.
  /// @param id ImGui ID of the box, as returned by ImGui::GetID() where the box is drawn.
  /// @return True while the box keeps unapplied or invalid text.
  inline bool numeric_pending(ImGuiID id) {
    const auto &drafts = numeric_drafts();
    const auto found = drafts.find(id);
    return found != drafts.end() && found->second.pending();
  }

  /// @brief Reports whether a box in the current ID scope holds uncommitted typed text.
  /// @param id ImGui ID of the box.
  /// @return True while the box keeps unapplied or invalid text.
  inline bool numeric_pending(const char *id) { return numeric_pending(ImGui::GetID(id)); }

  /// @brief Discards a box's uncommitted typed text, so it shows the authoritative value again.
  /// @param id ImGui ID of the box, as returned by ImGui::GetID() where the box is drawn.
  inline void numeric_discard(ImGuiID id) { numeric_drafts().erase(id); }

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
  /// @return True when `next` holds a committed value.
  template <typename T>
  inline bool numeric_edit(const char *id, sdk::FieldType type, T current, T &next, float width = -1.0f,
                           float speed = 1.0f, double minimum = -std::numeric_limits<double>::infinity(),
                           double maximum = std::numeric_limits<double>::infinity()) {
    auto &draft = numeric_draft(id);
    char text[sdk::max_value_text];
    sdk::format_value(type, &current, text, sizeof(text));
    draft.refresh(text);
    std::string normalized;
    const bool entered = numeric_box(id, draft.value, draft.original, draft.error, type, normalized, width, speed, minimum, maximum);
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
  /// @param box_width Width of each box; 0 splits the available width between them. Use a fixed width in
  ///   auto-sizing popups, where the available width grows with the boxes themselves.
  /// @return True when either axis committed.
  template <typename T>
  inline bool numeric_pair(const char *x_id, const char *y_id, sdk::FieldType type, T (&values)[2], float speed = 1.0f,
                           double minimum = -std::numeric_limits<double>::infinity(),
                           double maximum = std::numeric_limits<double>::infinity(), float box_width = 0.0f) {
    const float width = box_width > 0.0f ? box_width
      : std::max(0.0f, (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f);
    const bool x = numeric_edit<T>(x_id, type, values[0], values[0], width, speed, minimum, maximum);
    ImGui::SameLine();
    const bool y = numeric_edit<T>(y_id, type, values[1], values[1], width, speed, minimum, maximum);
    return x || y;
  }
}
