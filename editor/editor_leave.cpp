#include "editor_app.hpp"
#include "asset_path_ui.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <vector>

namespace editor {
  void Editor::request_leave() {
    if(leave_ != Leave::Ask) leave_ = has_unsaved_files() ? Leave::Ask : Leave::Now;
  }

  bool Editor::take_leave() {
    if(leave_ != Leave::Now) return false;
    leave_ = Leave::No;
    if(safety_copies_) safety_copies_->remove_on_close(true);
    return true;
  }

  bool Editor::draw_problem_list(const std::vector<SaveProblem> &problems) {
    bool shown = false;
    for(const auto &problem : problems) {
      ImGui::PushID(&problem);
      if(compact_button("Show")) {
        problem.show();
        shown = true;
      }
      ImGui::SameLine();
      ImGui::TextWrapped("%s", problem.path.c_str());
      ImGui::PushStyleColor(ImGuiCol_Text, warning_text_color());
      ImGui::TextWrapped("%s", problem.message.empty() ? "The file could not be saved." : problem.message.c_str());
      ImGui::PopStyleColor();
      ImGui::Spacing();
      ImGui::PopID();
    }
    return shown;
  }

  // The same question as for closing one unsaved tab, for everything that closes the project.
  void Editor::draw_leave_prompt() {
    constexpr const char *title = "Close unsaved files?";
    if(leave_ != Leave::Ask) return;
    if(!ImGui::IsPopupOpen(title)) {
      // Another question is open; this one follows its answer.
      if(ImGui::GetTopMostPopupModal()) return;
      leave_failed_ = false;
      ImGui::OpenPopup(title);
    }
    const auto max_size = center_creation_popup(38.0f, ImGuiCond_Always);
    if(!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    auto next = Leave::Ask;
    const auto files = commands_.save_problems();
    ImGui::TextWrapped("%s", leave_failed_ ? "These files could not be saved. Your edits are still open in the editor."
                                           : "Save changes to these files before closing?");
    begin_popup_list("files", max_size);
    if(!leave_failed_) for(const auto &file : files) ImGui::BulletText("%s", file.path.c_str());
    else if(draw_problem_list(files)) next = Leave::No;
    ImGui::EndChild();
    if(ImGui::Button("Save All and Close")) {
      save_all_files();
      if(has_unsaved_files()) leave_failed_ = true;
      else next = Leave::Now;
    }
    ImGui::SameLine();
    if(ImGui::Button("Close Without Saving")) next = Leave::Now;
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) next = Leave::No;
    if(next != Leave::Ask) {
      leave_ = next;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}
