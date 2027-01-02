#include "editor_app.hpp"
#include "numeric_field.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <stdexcept>

namespace editor {
  namespace {
    namespace fs = std::filesystem;

    // Checkboxes for meshes or lights. An entry with a reason cannot be chosen and shows why.
    bool choose_items(const char *id, const std::vector<LightBakeItem> &items, std::vector<char> &chosen, float height) {
      bool changed = false;
      if(ImGui::BeginChild(id, {0, height}, ImGuiChildFlags_Borders)) {
        for(size_t i = 0; i < items.size(); ++i) {
          const auto &item = items[i];
          ImGui::PushID(static_cast<int>(i));
          bool on = chosen[i] != 0;
          ImGui::BeginDisabled(!item.reason.empty());
          if(ImGui::Checkbox("##chosen", &on)) { chosen[i] = on; changed = true; }
          ImGui::SameLine();
          ImGui::TextUnformatted(item.key.c_str());
          ImGui::EndDisabled();
          if(!item.reason.empty()) {
            ImGui::SameLine();
            wrapped_hint("%s", item.reason.c_str());
          }
          ImGui::PopID();
        }
      }
      ImGui::EndChild();
      return changed;
    }
  }

  void Editor::prepare_host_tools() {
    if(!host_sdk_.empty()) return;
    // The SDK main() discovered and exported: beside the editor, 32BLIT_DIR, or this checkout.
    const char *sdk = SDL_getenv("32BLIT_DIR");
    host_sdk_ = sdk && *sdk ? sdk : BLIT_EDITOR_SOURCE_SDK;
  }

  bool Editor::tick_light_bake() {
    auto result = light_bake_.tick();
    if(!result) return false;
    auto &dialog = bake_dialog_;
    dialog.result = std::move(*result);
    if(!dialog.result->ok || dialog.result->dry_run) return true;
    documents_.refresh_files();
    invalidate_maps();
    // A tab showing the previous bake still holds the old scene.
    const auto baked = baked_scene_path(dialog.options.scene);
    for(const auto &view : scenes_) if(view->path() == baked) view->revert_file(project_, false);
    return true;
  }

  void Editor::start_light_bake(bool dry_run) {
    auto &dialog = bake_dialog_;
    auto &options = dialog.options;
    options.entities.clear();
    options.excluded_lights.clear();
    for(size_t i = 0; i < dialog.plan.meshes.size(); ++i) if(dialog.meshes[i]) options.entities.push_back(dialog.plan.meshes[i].key);
    for(size_t i = 0; i < dialog.plan.lights.size(); ++i) if(!dialog.lights[i]) options.excluded_lights.push_back(dialog.plan.lights[i].key);
    dialog.result.reset();
    light_bake_.stop();
    if(options.entities.empty()) return;
    dialog.baking = !dry_run;
    try { light_bake_.start(options, project_.root(), fs::u8path(host_sdk_), host_python_, dry_run); }
    catch(const std::exception &error) { dialog.result = LightBake::Result{false, dry_run, error.what()}; }
  }

  void Editor::draw_light_bake() {
    auto &dialog = bake_dialog_;
    if(auto *scene = scene_context(); scene && scene->take_bake_request()) {
      prepare_host_tools();
      // Keep detail, budget and shadows from the last bake; the lists follow the scene as it is now.
      dialog.options.scene = scene->path();
      dialog.plan = plan_light_bake(scene->document());
      dialog.options.sky = dialog.plan.sky;
      const auto available = [](const auto &items) {
        std::vector<char> chosen;
        for(const auto &item : items) chosen.push_back(item.reason.empty());
        return chosen;
      };
      dialog.meshes = available(dialog.plan.meshes);
      dialog.lights = available(dialog.plan.lights);
      dialog.estimate_due = true;
      dialog.result.reset();
      ImGui::OpenPopup("Bake Light");
    }
    const float font = ImGui::GetFontSize();
    const auto screen = ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSize({std::min(font * 42, screen.x * .95f), std::min(font * 44, screen.y * .95f)}, ImGuiCond_Appearing);
    if(!ImGui::BeginPopupModal("Bake Light")) return;

    const bool baking = light_bake_.active() && dialog.baking;
    const auto baked = baked_scene_path(dialog.options.scene);
    wrapped_hint("Paints the light that falls on still meshes into their textures. Lamps then show a smooth pool of light, "
                 "and the meshes draw faster. Anything that moves keeps its live light.");
    ImGui::BeginDisabled(baking);
    bool changed = false;
    const auto count = std::count(dialog.meshes.begin(), dialog.meshes.end(), char(1));
    ImGui::Text("Meshes: %d of %d", int(count), int(dialog.meshes.size()));
    const auto set_all = [&](bool on) {
      for(size_t i = 0; i < dialog.meshes.size(); ++i) dialog.meshes[i] = on && dialog.plan.meshes[i].reason.empty();
      changed = true;
    };
    toolbar_next("All");
    if(compact_button("All")) set_all(true);
    toolbar_next("None");
    if(compact_button("None")) set_all(false);
    const float row = ImGui::GetFrameHeightWithSpacing();
    changed |= choose_items("meshes", dialog.plan.meshes, dialog.meshes, row * 7);
    ImGui::TextUnformatted("Lights to bake");
    item_tooltip("A light you leave out no longer lights the baked meshes, but still lights everything else.");
    changed |= choose_items("lights", dialog.plan.lights, dialog.lights, row * 3.5f);
    if(dialog.plan.sky) wrapped_hint("The sky sets the sunlight, so it is baked for the Sky3D's time of day.");
    if(!dialog.plan.warning.empty()) wrapped_hint("%s", dialog.plan.warning.c_str());

    auto &options = dialog.options;
    const auto label = [&](const char *text, const char *help) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(text);
      item_tooltip("%s", help);
      ImGui::SameLine(font * 12);
    };
    label("Detail", "Baked pixels for each pixel of the mesh's own texture. 1 keeps the texture sharp; 0.5 uses a quarter of the memory.");
    changed |= numeric_edit<float>("##detail", sdk::FieldType::Float, options.detail, options.detail, font * 7, .01f, .02, 16);
    label("Memory limit (KiB)", "The bake is refused when its textures would use more than this.");
    changed |= numeric_edit<int>("##budget", sdk::FieldType::Int32, options.budget_kib, options.budget_kib, font * 7, 8.0f, 16, 65536);
    changed |= ImGui::Checkbox("Shadows between baked meshes", &options.shadows);
    item_tooltip("Baked walls and pillars cast shadows from every baked light. Baking takes longer.");
    if(ImGui::TreeNode("Python tools")) {
      changed |= ImGui::InputText("SDK folder", &host_sdk_);
      changed |= ImGui::InputText("Python program", &host_python_);
      ImGui::TreePop();
    }
    ImGui::EndDisabled();
    dialog.estimate_due |= changed;
    // One estimate per finished change, not one for every step of a drag or keystroke.
    if(dialog.estimate_due && !baking && !ImGui::IsAnyItemActive()) {
      dialog.estimate_due = false;
      start_light_bake(true);
    }

    ImGui::Separator();
    const auto &result = dialog.result;
    if(!count) wrapped_hint("%s", dialog.meshes.empty() ? "This scene has no meshes." : "Choose at least one mesh.");
    else if(baking) ImGui::TextUnformatted("Baking...");
    else if(light_bake_.active() || dialog.estimate_due) ImGui::TextDisabled("Working out the texture memory...");
    else if(result && !result->ok) {
      ImGui::PushStyleColor(ImGuiCol_Text, warning_text_color());
      ImGui::TextWrapped("%s", result->message.c_str());
      ImGui::PopStyleColor();
      if(result->fitting_detail > 0) {
        char use[48];
        std::snprintf(use, sizeof(use), "Use detail %.3g", double(result->fitting_detail));
        if(compact_button(use)) { options.detail = result->fitting_detail; dialog.estimate_due = true; }
      }
    } else if(result && result->dry_run) ImGui::Text("Texture memory: %s", result->message.c_str());
    else if(result) ImGui::TextWrapped("Baked %s. Texture memory: %s.", baked.c_str(), result->message.c_str());

    const bool done = result && result->ok && !result->dry_run;
    std::error_code error;
    if(!done) wrapped_hint("%s is not changed. Baking %s %s and writes its files to assets/baked.", options.scene.c_str(),
                           fs::exists(project_.root() / fs::u8path(baked), error) ? "replaces" : "creates", baked.c_str());
    if(baking) {
      if(ImGui::Button("Cancel")) light_bake_.stop();
    } else {
      if(done) {
        if(ImGui::Button("Open baked scene")) {
          open_scene(baked);
          ImGui::CloseCurrentPopup();
        }
      } else {
        ImGui::BeginDisabled(!result || !result->ok);
        if(ImGui::Button("Bake")) start_light_bake(false);
        ImGui::EndDisabled();
      }
      ImGui::SameLine();
      if(ImGui::Button("Close")) {
        light_bake_.stop();
        ImGui::CloseCurrentPopup();
      }
    }
    ImGui::EndPopup();
  }
}
