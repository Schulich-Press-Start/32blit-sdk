#include "editor_app.hpp"
#include "asset_path_ui.hpp"
#include "component_setup.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <exception>
#include <string>
#include <utility>

namespace editor {
  // Saves one project setting, or shows why it could not be saved.
  void Editor::change_project(const std::function<void()> &change) {
    try {
      change();
      documents_.reload_saved_file("blit-project.json");
    } catch(const std::exception &error) { project_settings_error_ = error.what(); }
  }

  void Editor::draw_startup_scene_menu() {
    if(!ImGui::BeginMenu("Startup Scene", project_.loaded())) {
      item_tooltip("The scene the game opens first.");
      return;
    }
    if(ImGui::IsWindowAppearing()) documents_.refresh_files();
    for(const auto &path : documents_.scene_paths()) {
      const bool current = path == project_.scene();
      if(ImGui::MenuItem(path.c_str(), nullptr, current) && !current) change_project([&] { project_.set_startup_scene(path); });
    }
    ImGui::Separator();
    // Short lines: a wide menu would push the check mark out of a small window.
    ImGui::TextDisabled("The game opens this scene first.");
    ImGui::TextDisabled("Saved at once, for the next Run.");
    ImGui::EndMenu();
  }

  void Editor::draw_scene_tab_menu(const ScenePreview &scene) {
    if(!ImGui::BeginPopupContextItem()) return;
    const bool current = scene.path() == project_.scene();
    if(ImGui::MenuItem("Use as startup scene", nullptr, current, !scene.map_only() && !current))
      change_project([&] { project_.set_startup_scene(scene.path()); });
    ImGui::EndPopup();
  }

  void Editor::draw_project_settings_error() {
    constexpr const char *title = "Project settings not saved";
    if(!project_settings_error_.empty() && !ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
    if(ImGui::IsPopupOpen(title)) center_creation_popup(34.0f, ImGuiCond_Always);
    if(!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("%s", project_settings_error_.c_str());
    if(ImGui::Button("Close")) {
      project_settings_error_.clear();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }

#ifndef __EMSCRIPTEN__
  void Editor::draw_scenes_3d_item() {
    const auto setting = project_.scenes_3d();
    if(ImGui::MenuItem("3D Game", nullptr, setting == Scenes3D::On, project_.loaded() && setting != Scenes3D::Fixed))
      change_project([&] { project_.set_scenes_3d(setting != Scenes3D::On); });
    item_tooltip("%s", setting == Scenes3D::Fixed ? "This project's own CMakeLists.txt decides whether the game has 3D."
                                                  : "Build the game with 3D scenes. The choice is saved in blit-project.json.\n"
                                                    "The next Run after turning it on also builds the 3D library, which takes longer once.");
  }

  // Offers 3D when an edit gives a scene of a 2D project its first 3D component. Scenes that were only opened are left
  // alone until Run.
  void Editor::watch_scenes_3d() {
    auto &prompt = scenes_3d_prompt_;
    if(!active_scene_ || active_scene_->map_only() || project_.scenes_3d() != Scenes3D::Off) { prompt.view = nullptr; return; }
    const auto state = active_scene_->rename_boundary();
    const bool same = prompt.view == active_scene_ && prompt.state.first == state.first;
    if(same && prompt.state == state) return;
    prompt.view = active_scene_;
    prompt.state = state;
    if(same && !prompt.declined && uses_three_d(active_scene_->document())) prompt.open = true;
  }

  // Reports whether a start must wait for the user's answer, because the game would be built without the 3D its scenes use.
  bool Editor::ask_for_3d(Project::Launch mode) {
    auto &prompt = scenes_3d_prompt_;
    if(mode != Project::Launch::Build && mode != Project::Launch::Dev) return false;
    if(prompt.run_without || project_.scenes_3d() != Scenes3D::Off || !uses_three_d(project_.root(), documents_.scene_paths())) return false;
    prompt.start = mode;
    prompt.open = true;
    return true;
  }

  void Editor::draw_scenes_3d_prompt() {
    constexpr const char *title = "Use 3D in this project?";
    auto &prompt = scenes_3d_prompt_;
    // Popups that are still open, such as the list the component was chosen from, close first.
    if(prompt.open && !ImGui::GetTopMostPopupModal()) {
      prompt.open = false;
      ImGui::OpenPopup(title);
    }
    if(ImGui::IsPopupOpen(title)) center_creation_popup(34.0f, ImGuiCond_Always);
    if(!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("%s", prompt.start ? "Scenes in this project use 3D components, but the project builds a 2D game. A 2D game cannot load those scenes."
                                          : "This scene now uses 3D components, but the project builds a 2D game. A 2D game cannot load this scene.");
    wrapped_hint("Turning on 3D saves the choice in blit-project.json. The next Run also builds the 3D library, which takes longer once. "
                 "File > 3D Game changes it again.");
    const bool turn_on = ImGui::Button(prompt.start ? "Turn On 3D and Run" : "Turn On 3D");
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    const bool decline = ImGui::Button(prompt.start ? "Run Without 3D" : "Not Now");
    ImGui::SameLine();
    const bool cancel = prompt.start && ImGui::Button("Cancel");
    if(turn_on || decline || cancel) {
      const auto start = std::exchange(prompt.start, std::nullopt);
      if(turn_on) change_project([&] { project_.set_scenes_3d(true); });
      else if(decline) (start ? prompt.run_without : prompt.declined) = true;
      ImGui::CloseCurrentPopup();
      if(start && !cancel && project_settings_error_.empty()) start_game(*start);
    }
    ImGui::EndPopup();
  }
#endif
}
