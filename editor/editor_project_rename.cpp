#include "editor_app.hpp"
#include "../libs/world/scene_text.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <stdexcept>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
  }

  std::vector<std::shared_ptr<ScenePreview>> Editor::retained_scenes() const {
    auto views = scenes_;
    const auto append = [&](const auto &stack) {
      for(const auto &rename : stack) for(const auto &entry : rename.views)
        if(std::find(views.begin(), views.end(), entry.view) == views.end()) views.push_back(entry.view);
    };
    append(rename_undo_);
    append(rename_redo_);
    return views;
  }

  std::shared_ptr<ScenePreview> Editor::retained_scene(const std::string &path) const {
    for(const auto &view : retained_scenes()) if(view->path() == path) return view;
    return {};
  }

  bool Editor::rename_affects(const ScenePreview &view, const std::vector<SceneRenameFile> &files) const {
    return !view.map_only() && std::any_of(files.begin(), files.end(), [&](const auto &file) {
      return view.depends_on(project_.root() / fs::u8path(file.path));
    });
  }

  bool Editor::can_project_history(bool redo) const {
    const auto &stack = redo ? rename_redo_ : rename_undo_;
    return !stack.empty() && std::all_of(stack.back().views.begin(), stack.back().views.end(), [](const auto &entry) {
      return !entry.view->dirty(false) && entry.view->rename_boundary() == entry.boundary;
    });
  }

  void Editor::apply_project_rename() {
    if(rename_replacement_ == rename_target_.key) return;
    save_all_files();
    if(has_unsaved_files()) throw std::runtime_error("Save All could not save every editor. Resolve the save diagnostic before renaming.");
    documents_.refresh_files();
    ProjectRename rename{rename_owner_, rename_target_, rename_replacement_, {}, {}};
    rename.files = rename.owner->prepare_key_rename(project_, documents_.scene_paths(), rename.target, rename.replacement);
    if(rename.files.empty()) return;
    documents_.check_scene_rename(rename.files);
    for(const auto &view : retained_scenes()) if(rename_affects(*view, rename.files)) {
      auto state = view->prepare_rename_state(project_, rename.files, rename.target, rename.replacement);
      rename.views.push_back({view, std::move(state), {}});
    }
    // Reserve before publication: a successful disk transaction must have an undo entry.
    rename_undo_.reserve(rename_undo_.size() + 1);
    publish_scene_rename(project_.root(), rename.files);
    for(auto &entry : rename.views) {
      entry.view->swap_rename_state(*entry.parked);
      entry.boundary = entry.view->rename_boundary();
    }
    documents_.apply_scene_rename(rename.files);
    rename_undo_.push_back(std::move(rename));
    rename_redo_.clear();
    three_d_.invalidate();
  }

  void Editor::project_rename_history(bool redo) {
    auto &from = redo ? rename_redo_ : rename_undo_;
    if(from.empty()) return;
    auto &rename = from.back();
    if(!can_project_history(redo))
      throw std::runtime_error("Undo later edits in each affected scene, then Save All if any scene remains unsaved. A reverted/reloaded scene cannot cross its old project rename boundary.");
    documents_.refresh_files();
    auto target = rename.target;
    if(!redo) target.key = rename.replacement;
    const auto replacement = redo ? std::string_view(rename.replacement) : std::string_view(rename.target.key);
    // Validate the exact saved destination, including newly added closed scene dependents.
    rename.owner->validate_key_rename(project_, documents_.scene_paths(), rename.files, !redo);
    documents_.check_scene_rename(rename.files, !redo);
    std::vector<RenameView> additional;
    for(const auto &view : retained_scenes()) if(rename_affects(*view, rename.files) &&
        std::none_of(rename.views.begin(), rename.views.end(), [&](const auto &entry) { return entry.view == view; })) {
      auto state = view->prepare_rename_state(project_, rename.files, target, replacement, !redo);
      additional.push_back({view, std::move(state), {}});
    }
    for(auto &entry : rename.views) {
      entry.view->check_saved_sources(project_);
      entry.view->prepare_rename_exchange(*entry.parked);
    }
    auto &to = redo ? rename_undo_ : rename_redo_;
    to.reserve(to.size() + 1);
    rename.views.reserve(rename.views.size() + additional.size());
    publish_scene_rename(project_.root(), rename.files, !redo);
    for(auto &entry : additional) rename.views.push_back(std::move(entry));
    for(auto &entry : rename.views) {
      entry.view->swap_rename_state(*entry.parked);
      entry.boundary = entry.view->rename_boundary();
    }
    documents_.apply_scene_rename(rename.files, !redo);
    to.push_back(std::move(rename));
    from.pop_back();
    three_d_.invalidate();
  }

  void Editor::draw_project_rename() {
    for(const auto &view : scenes_) if(auto request = view->take_rename_request()) {
      rename_owner_ = view;
      rename_target_ = std::move(*request);
      rename_replacement_ = rename_target_.key;
      rename_error_.clear();
      ImGui::OpenPopup("Rename Scene Key");
    }
    ImGui::SetNextWindowSize({ImGui::GetFontSize() * 31, 0}, ImGuiCond_Appearing);
    if(ImGui::BeginPopupModal("Rename Scene Key", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextUnformatted(rename_target_.prefab ? "Prefab key" : "Entity key");
      ImGui::TextWrapped("%s", rename_target_.key.c_str());
      ImGui::TextDisabled("Defining source");
      ImGui::TextWrapped("%s", rename_target_.source.c_str());
      if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      ImGui::SetNextItemWidth(-1);
      if(ImGui::InputText("##replacement key", &rename_replacement_)) rename_error_.clear();
      ImGui::TextWrapped("Saves all editor changes, then renames this key and saved scene references throughout the project, including closed scenes and includes.");
      ImGui::TextWrapped("Entity default Name follows its key. Custom Names, literal string fields, C++ symbols/string lookups and asset filenames stay unchanged. Edit > Undo/Redo Project Rename crosses the saved rename boundary.");
      const char *key_error = rename_replacement_.empty() ? "Enter a nonempty key." :
        rename_replacement_.size() >= sdk::scene_key_size ? "Key exceeds 63 bytes; it will not be truncated." :
        !sdk::detail::scene_bare_token(rename_replacement_) ? "Use a bare ASCII key without spaces, quotes, backslashes, =, # or :." : nullptr;
      if(key_error) ImGui::TextWrapped("%s", key_error);
      ImGui::BeginDisabled(key_error != nullptr);
      const bool apply = ImGui::Button(rename_replacement_ == rename_target_.key ? "Close (unchanged)" : "Save All & Rename");
      ImGui::EndDisabled();
      if(apply) {
        try { apply_project_rename(); ImGui::CloseCurrentPopup(); }
        catch(const std::exception &error) { rename_error_ = error.what(); }
      }
      ImGui::SameLine();
      if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
      if(!rename_error_.empty()) ImGui::TextWrapped("%s", rename_error_.c_str());
      ImGui::EndPopup();
    }
    if(!ImGui::IsPopupOpen("Rename Scene Key")) rename_owner_.reset();
  }
}
