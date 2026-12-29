#pragma once

#include <imgui_internal.h>
#include <string>

namespace editor {
  /// @brief ImGui::BeginTabItem() whose hovered close button is painted over the tab's text.
  ///
  /// The cross is redrawn with ImGui's own close-button geometry, so ImGui's hit testing is unchanged. Every editor tab
  /// bar uses this.
  /// @param label Tab label; may carry a `###id` suffix.
  /// @param open Tab open flag, cleared when the user closes the tab; null for a tab without a close button.
  /// @param flags ImGui tab item flags.
  /// @return True when the tab is selected; then call ImGui::EndTabItem().
  inline bool begin_tab(const char *label, bool *open, ImGuiTabItemFlags flags = 0) {
    const bool selected = ImGui::BeginTabItem(label, open, flags);
    if(!selected || !open || !*open) return selected;
    const auto id = ImGui::GetItemID();
    if(GImGui->HoveredId != ImGui::GetIDWithSeed("#CLOSE", nullptr, id)) return selected;

    // Match the pinned ImGui tab close geometry without replacing its hit testing.
    const auto *bar = GImGui->CurrentTabBar;
    const float size = ImGui::GetFontSize();
    const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const ImVec2 a(ImMax(min.x, max.x - bar->FramePadding.x - size), min.y + bar->FramePadding.y);
    const ImVec2 b(a.x + size, a.y + size);
    auto *draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({bar->ScrollingRectMinX, min.y}, {bar->ScrollingRectMaxX, max.y}, true);
    draw->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_Tab));
    const float x = a.x + size * .5f - .5f, y = a.y + size * .5f - .5f;
    const float d = size * .35355f - 1;
    const auto foreground = ImGui::GetColorU32(ImGuiCol_Text);
    draw->AddLine({x-d, y-d}, {x+d, y+d}, foreground);
    draw->AddLine({x-d, y+d}, {x+d, y-d}, foreground);
    draw->PopClipRect();
    return selected;
  }

  /// @brief What the user chose in an unsaved_close_prompt().
  enum class CloseChoice {
    /// The prompt is still open.
    Waiting,
    /// Saved or discarded: close the tab now.
    Close,
    /// Cancelled: keep the tab open.
    Keep,
  };

  /// @brief Draws the "Close unsaved file?" prompt for a tab whose close button was clicked while it had unsaved edits.
  ///
  /// Call it every frame until it returns something other than CloseChoice::Waiting. "Save and Close" closes only when
  /// `save` succeeds; otherwise the prompt stays open and shows `error`.
  /// @tparam Save Callable `bool()` that saves the tab and reports success.
  /// @param path Project-relative path of the tab, shown in the prompt.
  /// @param error The tab's save error, shown while the prompt stays open; empty when none.
  /// @param save Saves the tab.
  /// @return The user's choice this frame.
  template<class Save> CloseChoice unsaved_close_prompt(const std::string &path, const std::string &error, Save &&save) {
    constexpr auto title = "Close unsaved file?";
    if(!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
    auto choice = CloseChoice::Waiting;
    if(ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextWrapped("Save changes to %s before closing?", path.c_str());
      if(ImGui::Button("Save and Close") && save()) choice = CloseChoice::Close;
      ImGui::SameLine();
      if(ImGui::Button("Discard and Close")) choice = CloseChoice::Close;
      ImGui::SameLine();
      if(ImGui::Button("Cancel")) choice = CloseChoice::Keep;
      if(choice != CloseChoice::Waiting) ImGui::CloseCurrentPopup();
      else if(!error.empty()) ImGui::TextWrapped("%s", error.c_str());
      ImGui::EndPopup();
    }
    return choice;
  }
}
