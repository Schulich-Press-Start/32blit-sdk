#include "editor_app.hpp"
#include "asset_path_ui.hpp"
#include "frame_pacing.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#include "toolbar.hpp"
#include "user_folder.hpp"

#include <imgui.h>
#include <ctime>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    constexpr const char *preference_file = "safety-copies.txt";

    // "14:32" today, otherwise "3 Mar 14:32".
    std::string clock_text(std::time_t time) {
      const auto local = [](std::time_t value) {
        std::tm result{};
#ifdef _WIN32
        localtime_s(&result, &value);
#else
        localtime_r(&value, &result);
#endif
        return result;
      };
      const auto then = local(time), now = local(std::time(nullptr));
      char text[32];
      const bool today = then.tm_year == now.tm_year && then.tm_yday == now.tm_yday;
      std::strftime(text, sizeof(text), today ? "%H:%M" : "%d %b %H:%M", &then);
      return text;
    }

    // What the user should know about the real file before restoring; empty when it did not change.
    std::string disk_text(const SafetyCopies::Leftover &copy) {
      switch(copy.disk) {
        case SafetyCopies::Disk::Same: return {};
        case SafetyCopies::Disk::Changed:
          if(copy.disk_saved > copy.saved) return "The file is newer than this copy. It was changed at " + clock_text(copy.disk_saved) + ".";
          return "The file is not the version this copy was made from.";
        case SafetyCopies::Disk::Missing: return "The file no longer exists. Restore creates it again.";
        case SafetyCopies::Disk::NeverSaved: return "This file was never saved.";
      }
      return {};
    }
  }

  void Editor::start_safety_copies() {
    const auto folder = user_folder();
    if(folder.empty()) return;
    std::ifstream input(folder / preference_file);
    if(int seconds = 0; input >> seconds && seconds >= 0 && seconds <= 3600) safety_interval_ = seconds;
    safety_copies_ = std::make_unique<SafetyCopies>(folder / "safety-copies", project_.root(), wake_editor, SafetyCopies::Limits{});
    safety_copies_->set_interval(safety_interval_);
  }

  bool Editor::tick_safety_copies() {
    if(!safety_copies_) return false;
    // The editor is still here, so the copies are needed after all.
    safety_copies_->remove_on_close(false);
    bool changed = false;
    if(auto found = safety_copies_->take_leftovers(); found && !found->empty()) {
      for(auto &copy : *found) leftovers_.push_back({std::move(copy), {}});
      show_leftovers_ = changed = true;
    }
    const double now = frame_clock_ms();
    if(now < safety_checked_ + 500) return changed;
    safety_checked_ = now;
    std::vector<UnsavedFile> files;
    if(safety_interval_) commands_.unsaved_files(files);
    const auto last = safety_copies_->last_copy();
    const auto problem = safety_copies_->problem();
    safety_copies_->update(files, now);
    return changed || last != safety_copies_->last_copy() || problem != safety_copies_->problem();
  }

  void Editor::draw_safety_menu() {
    if(!ImGui::BeginMenu("Safety Copies", safety_copies_ != nullptr)) return;
    const std::pair<int, const char *> choices[] = {
      {0, "Off"}, {30, "Every 30 seconds"}, {60, "Every minute"}, {120, "Every 2 minutes"}, {300, "Every 5 minutes"}
    };
    for(const auto &[seconds, label] : choices) {
      if(!ImGui::MenuItem(label, nullptr, safety_interval_ == seconds)) continue;
      safety_interval_ = seconds;
      safety_copies_->set_interval(seconds);
      std::ofstream(user_folder() / preference_file) << seconds << '\n';
    }
    ImGui::Separator();
    if(ImGui::MenuItem("Restore Unsaved Work...", nullptr, false, !leftovers_.empty())) show_leftovers_ = true;
    ImGui::Separator();
    ImGui::TextDisabled("Copies of unsaved work, for after a crash.");
    ImGui::TextDisabled("They never change your project files.");
    if(!safety_copies_->problem().empty()) ImGui::TextDisabled("%s", safety_copies_->problem().c_str());
    ImGui::EndMenu();
  }

  void Editor::draw_safety_status() {
    if(!safety_copies_ || !has_unsaved_files()) return;
    const auto &problem = safety_copies_->problem();
    const auto last = safety_copies_->last_copy();
    if(problem.empty() && !last) return;
    const auto text = problem.empty() ? "Safety copy " + clock_text(last) : std::string("No safety copy");
    // The text gives way to the menus in a narrow window.
    if(ImGui::GetCursorPosX() + ImGui::CalcTextSize(text.c_str()).x + ImGui::GetStyle().WindowPadding.x > ImGui::GetWindowWidth()) return;
    ImGui::TextDisabled("%s", text.c_str());
    if(problem.empty()) item_tooltip("Your unsaved work was copied at this time. Save to keep it.");
    else item_tooltip("%s\nSave your work. The editor tries again by itself.", problem.c_str());
  }

  void Editor::restore_leftover(const SafetyCopies::Leftover &copy) {
    const auto content = SafetyCopies::read(copy);
    if(copy.disk == SafetyCopies::Disk::Missing) {
      for(const auto &file : content.files) {
        const auto real = resolve_project_file(project_.root(), fs::u8path(file.path), false);
        if(real.empty()) throw std::runtime_error("The file's folder is no longer inside the project.");
        if(fs::exists(real)) continue;
        fs::create_directories(real.parent_path());
        write_new_file(real, file.bytes.data(), file.bytes.size());
      }
      documents_.refresh_files();
    }
    if(!commands_.restore_copy(copy.kind, copy.path, content)) throw std::runtime_error("No panel can open this copy.");
    route_file_request();
    if(safety_interval_) safety_copies_->adopt(copy, frame_clock_ms());
    else safety_copies_->discard(copy);
  }

  void Editor::draw_leftovers() {
    constexpr const char *title = "Restore unsaved work?";
    if(show_leftovers_ && !ImGui::GetTopMostPopupModal()) {
      show_leftovers_ = discard_leftovers_ = false;
      ImGui::OpenPopup(title);
    }
    ImVec2 max_size(0, 0);
    if(ImGui::IsPopupOpen(title)) max_size = center_creation_popup(44.0f, ImGuiCond_Always);
    if(!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("The editor stopped before this work was saved. Restore opens a file with the work as an unsaved change. "
                       "Undo then goes back to the file on disk.");
    ImGui::Spacing();
    // Removes the row once its copy is restored or discarded.
    const auto restore = [&](LeftoverRow &row) {
      try {
        restore_leftover(row.copy);
        return true;
      } catch(const std::exception &error) {
        row.error = error.what();
        return false;
      }
    };
    begin_popup_list("copies", max_size);
    for(auto row = leftovers_.begin(); row != leftovers_.end();) {
      bool done = false;
      ImGui::PushID(row->copy.file.filename().u8string().c_str());
      ImGui::PushID(int(row->copy.saved));
      if(compact_button("Restore")) done = restore(*row);
      ImGui::SameLine();
      if(compact_button("Discard")) {
        safety_copies_->discard(row->copy);
        done = true;
      }
      ImGui::SameLine();
      ImGui::TextUnformatted(row->copy.path.c_str());
      ImGui::SameLine();
      ImGui::TextDisabled("%s, copy from %s", row->copy.kind.c_str(), clock_text(row->copy.saved).c_str());
      ImGui::PushStyleColor(ImGuiCol_Text, warning_text_color());
      if(const auto disk = disk_text(row->copy); !disk.empty()) ImGui::TextWrapped("%s", disk.c_str());
      if(!row->copy.note.empty()) ImGui::TextWrapped("Not accepted before, so check it again: %s", row->copy.note.c_str());
      if(!row->error.empty()) ImGui::TextWrapped("Could not restore: %s", row->error.c_str());
      ImGui::PopStyleColor();
      // A scene, sprite or tileset that its panel refuses can still be read and corrected.
      if(!row->error.empty() && row->copy.kind != "Document" && row->copy.kind != "Map" && compact_button("Open as Text")) {
        row->copy.kind = "Document";
        done = restore(*row);
      }
      ImGui::Spacing();
      ImGui::PopID();
      ImGui::PopID();
      row = done ? leftovers_.erase(row) : row + 1;
    }
    ImGui::EndChild();
    bool close = false;
    if(discard_leftovers_) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted("Delete all copies for good?");
      ImGui::SameLine();
      if(ImGui::Button("Discard All")) {
        for(const auto &row : leftovers_) safety_copies_->discard(row.copy);
        leftovers_.clear();
      }
      ImGui::SameLine();
      if(ImGui::Button("Keep")) discard_leftovers_ = false;
    } else {
      // Oldest first, so the newest copy of a file ends up on top.
      if(ImGui::Button("Restore All"))
        for(auto row = leftovers_.begin(); row != leftovers_.end();) row = restore(*row) ? leftovers_.erase(row) : row + 1;
      ImGui::SameLine();
      if(ImGui::Button("Discard All...")) discard_leftovers_ = true;
      ImGui::SameLine();
      close = ImGui::Button("Decide Later");
      item_tooltip("File > Safety Copies opens this list again. So does the next start.");
    }
    if(close || leftovers_.empty()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}
