#include "../workspace.hpp"
#include "check.hpp"

#include <fstream>

namespace {
  using Json = nlohmann::json;
  using editor::Workspace;
  using editor::test::TemporaryFolder;

  const Json *saved_panel(const Json &layout, const char *name) {
    for(const auto &panel : layout["panels"]) if(panel["name"] == name) return &panel;
    return nullptr;
  }

  void damaged_layout_file_is_treated_as_missing() {
    TemporaryFolder folder("blit-editor-layout");
    const auto file = folder.root / ".editor-layout.json";
    CHECK(!editor::read_layout_file(file));
    for(const char *text : {"{\"workspace\": {\"right\": fal", "[1, 2]", "\"layout\"", ""}) {
      std::ofstream(file, std::ios::binary) << text;
      CHECK(!editor::read_layout_file(file));
    }
    std::ofstream(file, std::ios::binary) << "{\"tool\": 1}";
    const auto layout = editor::read_layout_file(file);
    CHECK(layout && (*layout)["tool"] == 1);
  }

  void wrong_typed_value_throws_before_changing_the_layout() {
    // A valid key before the bad one must not be kept either; the restore path then opens the default layout.
    Workspace workspace;
    const Json defaults = workspace.to_json();
    CHECK(editor::test::throws<Json::exception>([&] { workspace.apply_json({{"right", false}, {"top_ratio", "wide"}}); }));
    CHECK(workspace.to_json() == defaults);
  }

  void unknown_panels_and_regions_are_ignored() {
    Workspace workspace;
    const Json defaults = workspace.to_json();
    workspace.apply_json({{"panels", Json::array({{{"name", "Retired Panel"}, {"region", "main"}, {"open", true}},
                                                  {{"name", "Entities"}, {"region", "left"}}})}});
    CHECK(workspace.to_json() == defaults);
    workspace.apply_json({{"panels", Json::array({{{"name", "Entities"}, {"region", "bottom"}, {"open", false}}})}});
    const Json moved = workspace.to_json();
    CHECK((*saved_panel(moved, "Entities"))["region"] == "bottom");
    CHECK(!workspace.is_open(Workspace::EntitiesPanel));
  }

  void active_main_applies_only_to_a_panel_in_main() {
    Workspace workspace;
    workspace.apply_json({{"active_main", "Entities"}});
    CHECK(workspace.to_json()["active_main"] == "Scene Viewport");
    workspace.apply_json({{"active_main", "Sprites"}});
    CHECK(workspace.to_json()["active_main"] == "Sprites");
    CHECK(!workspace.primary_view());
    // A panel moved into Main by the same layout can be its active tab.
    workspace.apply_json({{"panels", Json::array({{{"name", "Entities"}, {"region", "main"}}})}, {"active_main", "Entities"}});
    CHECK(workspace.to_json()["active_main"] == "Entities");
  }

  // Draws the docks for one frame and returns the panel shown in Main.
  Workspace::PanelId draw_frame(Workspace &workspace) {
    Workspace::PanelId main = Workspace::PanelCount;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("editor", nullptr, ImGuiWindowFlags_NoDecoration);
    workspace.draw([&](Workspace::PanelId panel) { if(main == Workspace::PanelCount) main = panel; });
    ImGui::End();
    ImGui::Render();
    return main;
  }

  void restored_main_tab_is_shown_once_and_then_follows_tab_clicks() {
    // A layout saved while Input was the Main tab; Scene Viewport, the first Main tab, is open too.
    Workspace workspace;
    workspace.apply_json({{"active_main", "Input"},
                          {"panels", Json::array({{{"name", "Input"}, {"region", "main"}, {"open", true}}})}});
    Workspace::PanelId shown = Workspace::PanelCount;
    for(int frame = 0; frame < 3; ++frame) shown = draw_frame(workspace);
    CHECK(shown == Workspace::InputPanel);
    CHECK(workspace.to_json()["active_main"] == "Input");
    // The selection is one-shot: choosing another tab afterwards sticks.
    workspace.show(Workspace::SceneViewportPanel);
    for(int frame = 0; frame < 3; ++frame) shown = draw_frame(workspace);
    CHECK(shown == Workspace::SceneViewportPanel);
    CHECK(workspace.to_json()["active_main"] == "Scene Viewport");
  }

  void edit_target_is_the_last_focused_file_editing_panel() {
    Workspace workspace;
    CHECK(workspace.edit_panel() == Workspace::SceneViewportPanel);
    const auto focus = [&](Workspace::PanelId panel) {
      workspace.show(panel, true);
      for(int frame = 0; frame < 3; ++frame) draw_frame(workspace);
    };
    focus(Workspace::InputPanel);
    CHECK(workspace.edit_panel() == Workspace::InputPanel);
    // Browsing Project Files keeps the document Ctrl+S saves.
    focus(Workspace::FilesPanel);
    CHECK(workspace.edit_panel() == Workspace::InputPanel);
    focus(Workspace::TilesetsPanel);
    CHECK(workspace.edit_panel() == Workspace::TilesetsPanel);
    focus(Workspace::EntitiesPanel);
    CHECK(workspace.edit_panel() == Workspace::EntitiesPanel);
  }
}

int main() {
  damaged_layout_file_is_treated_as_missing();
  wrong_typed_value_throws_before_changing_the_layout();
  unknown_panels_and_regions_are_ignored();
  active_main_applies_only_to_a_panel_in_main();
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {1024, 768};
  io.DeltaTime = 1.0f / 60.0f;
  unsigned char *pixels = nullptr;
  int width = 0, height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  restored_main_tab_is_shown_once_and_then_follows_tab_clicks();
  edit_target_is_the_last_focused_file_editing_panel();
  ImGui::DestroyContext();
  std::puts("Workspace layout tests passed");
  return EXIT_SUCCESS;
}
