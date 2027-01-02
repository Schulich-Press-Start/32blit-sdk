// Flows that need the whole editor: saving before a start, and adding an entity from a file.
#include "../editor_app.hpp"
#include "../collision_tools_3d.hpp"
#include "../component_setup.hpp"
#include "../shapes_3d.hpp"
#include "../prefab_scene.hpp"
#include "../toolbar.hpp"
#include "../component_draft.hpp"
#include "../sky_inspector.hpp"
#include "../scene_field_widgets.hpp"
#include "../frame_pacing.hpp"
#include "check.hpp"

#include <imgui_internal.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace {
  constexpr const char *player = "player.exe", *started = "started.txt";

  std::string read(const fs::path &path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  }

  void write(const fs::path &path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << text;
    output.close();
    CHECK(output.good());
  }

  bool contains(std::string_view text, std::string_view part) { return text.find(part) != text.npos; }

  // One small valid file of each kind that a 3D component can name.
  void write_asset_files(const fs::path &root) {
    constexpr unsigned char tiles[] = {
      0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,0x00,0x00,0x00,0x10,0x00,0x00,0x00,0x10,
      0x01,0x03,0x00,0x00,0x00,0x25,0x3d,0x6d,0x22,0x00,0x00,0x00,0x06,0x50,0x4c,0x54,0x45,0xce,0xc6,0xb4,0xa6,0xac,0xa0,0x73,
      0x51,0x73,0x62,0x00,0x00,0x00,0x15,0x49,0x44,0x41,0x54,0x78,0xda,0x63,0x60,0xf8,0xcf,0xc4,0xc0,0x80,0x89,0x18,0xfe,0x33,
      0x60,0x15,0x07,0x00,0x47,0x8b,0x02,0x1b,0x0d,0x96,0x7e,0xa3,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82};
    write(root / "assets/tiles.png", {reinterpret_cast<const char *>(tiles), sizeof(tiles)});
    write(root / "assets/tiles.sprite.json", R"({"image":"assets/tiles.png","frame_width":8,"frame_height":8,"clips":{"walk":{"loop":true,"frames":[{"cell":0,"duration_ms":100}]}}})");
    write(root / "assets/menu.ui.json", R"({"width":64,"height":32,"widgets":[{"id":"box","kind":"panel","x":0,"y":0,"w":64,"h":32}]})");
    write(root / "assets/smoke.vfx3d.json", R"({"name":"Smoke","duration_ms":1000,"loop":true,"layers":[{"look":"puff","particles":{"rate":5}}]})");
    write(root / "assets/man.mesh.json", R"({"version":1,"vertices":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],)"
      R"("skin":[[0,255,0,0],[0,255,0,0],[0,255,0,0]],"primitives":[{"indices":[0,1,2]}]})");
    write(root / "assets/man.skel.json", R"({"version":1,"bones":[{"name":"hips"}]})");
    write(root / "assets/man.anim3d.json", R"({"version":1,"clips":[{"name":"walk","tracks":[{"bone":0,"keys":)"
      R"([[0,0,0,0,0,0,0,1,1,1,1],[1,1,0,0,0,0,0,1,1,1,1]]}]}]})");
    write(root / "assets/box.mesh.json", editor::shape_mesh_json(editor::shape_choices_3d[0].shape));
    // 16-bit mono silence.
    std::string tone("RIFF\x2c\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x22\x56\0\0\x44\xac\0\0\2\0\x10\0data\x8\0\0\0", 44);
    write(root / "assets/tone.wav", tone + std::string(8, '\0'));
  }

  fs::path self;
  SDL_Renderer *renderer;
}

namespace editor {
  // A project whose generic player is this program: it copies the scene it is asked to play to started.txt.
  struct EditorTestAccess {
    test::TemporaryFolder folder{"blit-editor-flows"};
    fs::path root = folder.root;
    std::unique_ptr<Editor> editor;

    EditorTestAccess() {
      write(root / "blit-project.json", R"({"name":"Flows","scene":"scenes/a.scene","registry":"registry.json",)"
        R"("windows":{"preview_exe":"player.exe"},"linux":{"preview_exe":"player.exe"}})");
      fs::copy_file(fs::u8path(BLIT_EDITOR_TEST_REGISTRY), root / "registry.json");
      fs::copy_file(self, root / player);
      for(const auto &library : fs::directory_iterator(self.parent_path()))
        if(library.path().extension() == ".dll") fs::copy_file(library.path(), root / library.path().filename());
      write(root / "scenes/a.scene", "scene 1 A\n");
      write(root / "scenes/b.scene", "scene 1 B\n");
      write(root / "scenes/room.scene", "scene 1 Room\nentity camera\n  Transform3D z=6\n  Camera3D\n");
      SDL_setenv("BLIT_EDITOR_USER_DIR", (folder.root / "user").u8string().c_str(), 1);
      editor = std::make_unique<Editor>(nullptr, root.u8string().c_str(), renderer);
      CHECK(editor->project_.loaded());
    }

    ScenePreview &open(const char *path) {
      editor->open_scene(path);
      auto &view = *editor->active_scene_;
      CHECK(view.error_.empty() && view.writable_);
      return view;
    }

    static void place_door(ScenePreview &view) {
      view.refresh_markers();
      view.place_sprite("assets/door", 5, 6);
      CHECK(view.dirty(false));
    }

    static bool has(const ScenePreview &view, const char *key) { return view.scene_.find_object(key, false) != sdk::scene_end; }

    void run() {
      ImGui::NewFrame();
      ImGui::Begin("host");
      editor->save_then_run("Preview", [this] { editor->start_game(Project::Launch::ScenePreview); });
      ImGui::End();
      ImGui::EndFrame();
    }

    void wait_for_player() {
      for(int i = 0; i < 1000 && editor->project_.active(); ++i) {
        editor->project_.tick();
        SDL_Delay(10);
      }
      CHECK(!editor->project_.active());
    }

    static void a_start_saves_every_edit_first() {
      EditorTestAccess test;
      auto &other = test.open("scenes/b.scene");
      place_door(other);
      auto &view = test.open("scenes/a.scene");
      place_door(view);
      test.run();
      test.wait_for_player();
      CHECK(test.editor->save_problems_.empty());
      // The player saw the edit, so the save came first.
      CHECK(contains(read(test.root / started), "entity door"));
      CHECK(contains(read(test.root / "scenes/b.scene"), "entity door"));
      CHECK(!test.editor->has_unsaved_files());
      CHECK(view.can_history(false, false));
      view.history(false, false);
      CHECK(!has(view, "door") && view.dirty(false));
    }

    static void a_file_changed_on_disk_stops_the_start() {
      EditorTestAccess test;
      auto &kept = test.open("scenes/b.scene");
      place_door(kept);
      auto &view = test.open("scenes/a.scene");
      place_door(view);
      const std::string_view outside = "scene 1 B\nentity outside\n";
      write(test.root / "scenes/b.scene", outside);
      test.run();
      CHECK(!test.editor->project_.active() && !fs::exists(test.root / started));
      CHECK(read(test.root / "scenes/b.scene") == outside);
      CHECK(has(kept, "door") && kept.dirty(false) && kept.can_history(false, false));
      CHECK(!view.dirty(false));
      const auto &problems = test.editor->save_problems_;
      CHECK(problems.size() == 1 && problems[0].path == "scenes/b.scene" && contains(problems[0].message, "changed on disk"));
      problems[0].show();
      CHECK(test.editor->active_scene_ == &kept);
    }

#ifdef _WIN32
    static void a_read_only_scene_says_so_and_keeps_the_edit() {
      EditorTestAccess test;
      auto &view = test.open("scenes/a.scene");
      place_door(view);
      editor::test::set_read_only(test.root / "scenes/a.scene", true);
      test.run();
      const auto &problems = test.editor->save_problems_;
      CHECK(!test.editor->project_.active() && problems.size() == 1 && contains(problems[0].message, "a.scene is read-only, so it was not saved."));
      CHECK(!contains(problems[0].message, test.root.filename().u8string()) && has(view, "door") && view.dirty(false));
      editor::test::set_read_only(test.root / "scenes/a.scene", false);
      view.save(test.editor->project_);
      CHECK(!view.dirty(false) && view.notice_.empty());
    }
#endif

    static void an_unfinished_component_stops_the_start() {
      EditorTestAccess test;
      auto &view = test.open("scenes/room.scene");
      CHECK(view.edit([&](sdk::SceneError &error) {
        return view.scene_.add_object("bot", {}, false, error) &&
               view.scene_.edit_component(1, view.scene_.type_id("Transform3D"), true, error) &&
               view.scene_.edit_component(1, view.scene_.type_id("MeshRenderer3D"), true, error);
      }));
      test.run();
      CHECK(!test.editor->project_.active() && !fs::exists(test.root / started));
      const auto &problems = test.editor->save_problems_;
      CHECK(problems.size() == 1 && contains(problems[0].message, "bot (MeshRenderer3D)"));
      CHECK(has(view, "bot") && view.dirty(false));
      problems[0].show();
      CHECK(view.selected_ == 1);
      // Saving it on purpose is allowed, and then the saved scene runs as it is.
      view.save_file(test.editor->project_, false);
      test.run();
      test.wait_for_player();
      CHECK(contains(read(test.root / started), "entity bot"));
    }

    // A flat triangle two metres below its own origin.
    void write_mesh() {
      write(root / "assets/stone-wall.mesh.json", R"({"version":1,"vertices":[[0,-2,0,0,1,0,0,0],[0,-2,1,0,1,0,0,0],)"
        R"([1,-2,0,0,1,0,0,0]],"primitives":[{"indices":[0,1,2]}]})");
    }

    static std::string value(const ScenePreview &view, const char *key, const char *component, const char *field) {
      const auto *text = component_value(view.scene_, view.scene_.objects()[view.scene_.find_object(key, false)], component, field);
      return text ? text : "";
    }

    static void an_added_mesh_stands_on_the_ground_and_one_undo_removes_it() {
      EditorTestAccess test;
      test.write_mesh();
      auto &view = test.open("scenes/room.scene");
      const auto before = view.scene_.objects().size();
      view.place_three_d(test.editor->project_, Placement3D::Mesh, "assets/stone-wall.mesh.json");
      CHECK(view.notice_.empty() && view.scene_.objects().size() == before + 1);
      CHECK(view.selected_ == before && has(view, "stone_wall"));
      CHECK(value(view, "stone_wall", "MeshRenderer3D", "mesh") == "assets/stone-wall.mesh.json");
      CHECK(value(view, "stone_wall", "Transform3D", "y") == "2");
      view.place_three_d(test.editor->project_, Placement3D::Mesh, "assets/stone-wall.mesh.json");
      CHECK(has(view, "stone_wall2"));
      view.history(false, false);
      CHECK(!has(view, "stone_wall2") && has(view, "stone_wall"));
      view.history(false, false);
      CHECK(view.scene_.objects().size() == before && !view.dirty(false));
    }

    static void an_added_floor_stays_level_with_the_ground() {
      EditorTestAccess test;
      write(test.root / "assets/pavement.mesh.json", R"({"version":1,"vertices":[[-7,0,-6,0,1,0,0,0],[-7,0,6,0,1,0,0,1],)"
        R"([7,0,6,0,1,0,1,1],[7,-0.22,6,0,0,1,0,0]],"primitives":[{"indices":[0,1,2,1,3,2]}]})");
      auto &view = test.open("scenes/room.scene");
      view.place_three_d(test.editor->project_, Placement3D::Mesh, "assets/pavement.mesh.json");
      // Characters stand at height 0, so that is where the top of a floor belongs.
      CHECK(view.notice_.empty() && has(view, "pavement") && value(view, "pavement", "Transform3D", "y") == "0");
      view.history(false, false);
      CHECK(!has(view, "pavement") && !view.dirty(false));
    }

    static void an_added_shape_is_solid_and_shares_one_file() {
      EditorTestAccess test;
      auto &view = test.open("scenes/room.scene");
      for(const auto &choice : shape_choices_3d) {
        view.add_shape(test.editor->project_, choice, true);
        const auto key = fs::u8path(choice.path).stem().stem().u8string();
        CHECK(view.notice_.empty() && has(view, key.c_str()) && value(view, key.c_str(), "Transform3D", "y") == "0");
        CHECK(value(view, key.c_str(), "MeshRenderer3D", "mesh") == choice.path);
        CHECK(!value(view, key.c_str(), "Collider3D", "offset_y").empty());
      }
      CHECK(view.refresh_three_d());
      const auto &cube = shape_choices_3d[0];
      const auto saved = read(test.root / cube.path);
      const auto count = view.scene_.objects().size();
      view.add_shape(test.editor->project_, cube, false);
      CHECK(has(view, "cube2") && value(view, "cube2", "Collider3D", "offset_y").empty());
      CHECK(read(test.root / cube.path) == saved);
      // One step removes the entity with its collider. The file stays, as an imported mesh does.
      view.history(false, false);
      view.history(false, false);
      CHECK(view.scene_.objects().size() == count - 1 && !has(view, "capsule") && has(view, "cylinder"));
    }

    // Draws one frame of the whole editor.
    void frame() {
      static Appearance appearance;
      ImGui::NewFrame();
      CHECK(editor->draw(appearance));
      ImGui::Render();
    }

    static bool popup(const char *title) {
      for(const auto &open : GImGui->OpenPopupStack) if(open.Window && std::string_view(open.Window->Name) == title) return true;
      return false;
    }

    // Lines and shapes the 3D view draws over its picture with an entity selected.
    size_t overlay(ScenePreview &view, const char *key) {
      view.selected_ = view.scene_.find_object(key, false);
      size_t vertices = 0;
      // The first frames lay the window out.
      for(int i = 0; i < 3; ++i) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({800, 600});
        ImGui::Begin("viewport");
        view.draw_viewport(editor->project_, ImGuiKey_F, ImGuiKey_Space, editor->documents_);
        vertices = size_t(ImGui::GetWindowDrawList()->VtxBuffer.Size);
        ImGui::End();
        ImGui::Render();
      }
      return vertices;
    }

    static void a_selected_spot_light_shows_its_cone_right_after_opening() {
      EditorTestAccess test;
      write(test.root / "scenes/torch.scene", "scene 1 Torch\nentity camera\n  Transform3D z=6\n  Camera3D\n"
        "entity spot\n  Transform3D y=2\n  Light3D kind=2\n");
      auto &view = test.open("scenes/torch.scene");
      const auto opened = test.overlay(view, "spot");
      CHECK(view.commit_three_d(view.selected_, "Light3D", {{"intensity", "3"}}));
      const auto edited = test.overlay(view, "spot");
      CHECK(opened == edited);
      view.history(false, false);
      CHECK(test.overlay(view, "spot") == edited);
      CHECK(view.commit_three_d(view.selected_, "Light3D", {{"kind", "1"}}));
      CHECK(test.overlay(view, "spot") < edited);
    }

    static void every_colour_has_a_swatch() {
      EditorTestAccess test;
      write(test.root / "scenes/colours.scene", "scene 1 Colours\nentity camera\n  Transform3D z=6\n  Camera3D\n"
        "  Fog3D\n  PostFx3D\nentity beam\n  Transform3D\n  LightBeam3D\nentity lake\n  Transform3D\n  Water3D\n"
        "entity fire\n  Transform3D\n  ParticleEmitter3D\nentity rope\n  Rope3D\n");
      auto &view = test.open("scenes/colours.scene");
      const auto swatches = [&](const char *key) {
        view.component_disclosure_ = 1;
        color_drafts().clear();
        ImGui::NewFrame();
        ImGui::Begin("inspector");
        view.draw_object(test.root, test.editor->documents_, view.scene_.find_object(key, false));
        ImGui::End();
        ImGui::Render();
        return color_drafts().size();
      };
      CHECK(swatches("camera") == 2);
      CHECK(swatches("beam") == 1);
      CHECK(swatches("lake") == 1);
      CHECK(swatches("fire") == 2);
      CHECK(swatches("rope") == 1);
    }

    static void the_startup_scene_changes_without_reopening() {
      EditorTestAccess test;
      test.open("scenes/b.scene");
      auto &project = test.editor->project_;
      CHECK(project.scene() == "scenes/a.scene");
      test.editor->change_project([&] { project.set_startup_scene("scenes/b.scene"); });
      CHECK(test.editor->project_settings_error_.empty() && project.scene() == "scenes/b.scene");
      CHECK(contains(read(test.root / "blit-project.json"), "\"scene\": \"scenes/b.scene\""));
      CHECK(contains(project.status(), "scenes/b.scene"));
      test.editor->change_project([&] { project.set_startup_scene("scenes/missing.scene"); });
      CHECK(contains(test.editor->project_settings_error_, "scenes/missing.scene") && project.scene() == "scenes/b.scene");
      test.frame();
      CHECK(popup("Project settings not saved"));
      ImGui::ClosePopupsOverWindow(nullptr, false);
    }

#ifdef _WIN32
    // Opens a project made the way File > New Project makes one.
    void create(const char *name, bool three_d) {
      const auto sdk = fs::u8path(BLIT_EDITOR_TEST_REGISTRY).parent_path().parent_path().parent_path();
      root = create_native_project(folder.root, name, {}, sdk, three_d);
      editor = std::make_unique<Editor>(nullptr, root.u8string().c_str(), renderer);
    }

    static void a_new_3d_project_starts_with_something_to_see() {
      EditorTestAccess test;
      test.create("New World", true);
      CHECK(test.editor->project_.scenes_3d() == Scenes3D::On && test.editor->project_.render_profile3d().width == 320);
      CHECK(test.editor->project_.render_settings().mipmaps == true);
      CHECK(test.editor->active_scene_ && test.editor->active_scene_->path() == "scenes/main.scene");
      auto &view = test.open("scenes/main.scene");
      CHECK(view.three_d() && view.refresh_three_d());
      CHECK(has(view, "camera") && has(view, "sun") && has(view, "floor"));
      test.create("Flat World", false);
      CHECK(test.editor->project_.scenes_3d() == Scenes3D::Off && !test.editor->project_.render_profile3d().selected());
      CHECK(!test.editor->project_.render_settings().mipmaps);
      CHECK(test.open("scenes/main.scene").scene_.objects().empty());
    }

    static void a_3d_project_has_2d_scenes_too() {
      EditorTestAccess test;
      test.create("Mixed World", true);
      test.editor->new_map_ = test.editor->new_scene_3d_ = false;
      test.editor->create_viewport_asset(test.root / "scenes/minigame.scene");
      test.frame();
      test.frame();
      CHECK(!popup("Use 3D in this project?"));
      auto &view = test.open("scenes/minigame.scene");
      const auto add = [&](const char *key, const char *component) {
        CHECK(view.edit([&](sdk::SceneError &error) {
          return view.scene_.add_object(key, {}, false, error) &&
                 view.scene_.edit_component(uint32_t(view.scene_.objects().size() - 1), view.scene_.type_id(component), true, error);
        }));
        test.frame();
        test.frame();
      };
      add("ship", "Transform2D");
      CHECK(!view.three_d() && !popup("Use 3D in this project?"));
      // The frame shows what the game's screen shows, also when the text and HUD are doubled.
      CHECK(view.screen_size_[0] == 320 && view.screen_size_[1] == 240);
      test.editor->project_.set_render_profile3d({160, 120});
      view.prepare_scene(test.editor->project_);
      CHECK(view.screen_size_[0] == 160 && view.screen_size_[1] == 120);
      test.editor->project_.set_render_profile3d({320, 240, 0, 2});
      view.prepare_scene(test.editor->project_);
      CHECK(view.screen_size_[0] == 640 && view.screen_size_[1] == 480);
      // The first 3D component shows the scene in 3D at once.
      add("crate", "Transform3D");
      CHECK(view.three_d());
    }

    static void the_first_3d_component_offers_3d_and_run_asks_again() {
      EditorTestAccess test;
      test.create("Flat World", false);
      constexpr const char *question = "Use 3D in this project?";
      auto &view = test.open("scenes/main.scene");
      auto &prompt = test.editor->scenes_3d_prompt_;
      const auto add = [&](const char *key, const char *component) {
        CHECK(view.edit([&](sdk::SceneError &error) {
          return view.scene_.add_object(key, {}, false, error) &&
                 view.scene_.edit_component(uint32_t(view.scene_.objects().size() - 1), view.scene_.type_id(component), true, error);
        }));
        // One frame notices the edit; the next one shows the question.
        test.frame();
        test.frame();
      };
      test.frame();
      add("hero", "Transform2D");
      CHECK(!popup(question));
      add("crate", "Transform3D");
      CHECK(popup(question));
      // Not Now.
      prompt.declined = true;
      ImGui::ClosePopupsOverWindow(nullptr, false);
      add("barrel", "Transform3D");
      CHECK(!popup(question));
      // A start would build a game that cannot load the scene, so it asks instead of starting.
      test.editor->save_all_files();
      test.editor->start_game(Project::Launch::Build);
      CHECK(!test.editor->project_.active() && prompt.start == Project::Launch::Build);
      test.frame();
      test.frame();
      CHECK(popup(question));
      ImGui::ClosePopupsOverWindow(nullptr, false);
      prompt.start.reset();
      test.editor->change_project([&] { test.editor->project_.set_scenes_3d(true); });
      CHECK(contains(read(test.root / "blit-project.json"), "\"scene3d\": true"));
      CHECK(!test.editor->ask_for_3d(Project::Launch::Build));
    }
#endif

    static void an_added_particle_effect_plays_in_the_view_and_refuses_bad_values() {
      EditorTestAccess test;
      auto &view = test.open("scenes/room.scene");
      const auto before = uint32_t(view.scene_.objects().size());
      write(test.root / "assets/vfx/smoke.vfx3d.json", R"({"name":"Smoke","duration_ms":1000,"loop":true,"layers":[{"look":"puff","particles":{"rate":5}}]})");
      view.place_three_d(test.editor->project_, Placement3D::Effect, "assets/vfx/smoke.vfx3d.json");
      CHECK(view.notice_.empty() && view.selected_ == before && has(view, "smoke"));
      // The view has prepared the scene with its effect.
      CHECK(view.refresh_three_d());
      CHECK(!view.commit_three_d(before, "Vfx3D", {{"amount", "9"}}));
      CHECK(contains(view.notice_, "amount"));
      CHECK(view.commit_three_d(before, "Vfx3D", {{"size", "2"}}));
      CHECK(value(view, "smoke", "Vfx3D", "size") == "2");
      view.history(false, false);
      view.history(false, false);
      CHECK(view.scene_.objects().size() == before && !view.dirty(false));
    }

    static void an_added_spot_light_is_ready_and_one_undo_removes_it() {
      EditorTestAccess test;
      auto &view = test.open("scenes/room.scene");
      const auto before = view.scene_.objects().size();
      view.place_three_d(test.editor->project_, Placement3D::SpotLight);
      CHECK(view.notice_.empty() && view.selected_ == before && has(view, "spot"));
      CHECK(value(view, "spot", "Light3D", "kind") == "2");
      view.history(false, false);
      CHECK(view.scene_.objects().size() == before && !view.dirty(false));
    }

    static void holding_a_mesh_is_one_undo_step_and_an_instance_can_differ() {
      EditorTestAccess test;
      test.write_mesh();
      write(test.root / "scenes/room.scene", "scene 1 Room\nprefab gun\n  Transform3D\n  MeshRenderer3D mesh=assets/stone-wall.mesh.json\n"
        "entity camera\n  Transform3D z=6\n  Camera3D\nentity one : gun\n  Parent3D parent=@camera\nentity two : gun\n");
      auto &view = test.open("scenes/room.scene");
      const auto one = view.scene_.find_object("one", false);
      CHECK(view.commit_three_d(one, "MeshRenderer3D", {{"held_in_front", "true"}}));
      CHECK(value(view, "one", "MeshRenderer3D", "held_in_front") == "true" && value(view, "two", "MeshRenderer3D", "held_in_front").empty());
      CHECK(view.refresh_three_d());
      view.save_file(test.editor->project_, false);
      CHECK(contains(read(test.root / "scenes/room.scene"), "held_in_front=true"));
      view.history(false, false);
      CHECK(value(view, "one", "MeshRenderer3D", "held_in_front").empty());
    }

    // The registry of a game built against this SDK: every Sky3D field there is.
    void refresh_sky_metadata() {
      const auto path = root / "registry.json";
      auto registry = nlohmann::json::parse(read(path));
      const auto *sky = sdk::component_info<sdk::Sky3D>();
      auto &fields = registry["components"]["Sky3D"], &defaults = registry["defaults"]["Sky3D"];
      fields = nlohmann::json::object();
      defaults = nlohmann::json::object();
      const sdk::Sky3D usual;
      for(uint8_t i = 0; i < sky->field_count; ++i) {
        char text[sdk::max_value_text];
        CHECK(sdk::format_value(sky->fields[i].type, reinterpret_cast<const char *>(&usual) + sky->fields[i].offset, text, sizeof(text)) >= 0);
        fields[sky->fields[i].name] = sdk::field_type_name(sky->fields[i].type);
        defaults[sky->fields[i].name] = text;
      }
      write(path, registry.dump());
    }

    static void a_sky_preset_is_one_undo_step() {
      EditorTestAccess test;
      test.refresh_sky_metadata();
      write(test.root / "scenes/sky.scene", "scene 1 Sky\nentity camera\n  Transform3D z=6\n  Camera3D\nentity sky\n  Sky3D time=9 sunset_yaw=40 picture_yaw=15\n");
      test.editor = std::make_unique<Editor>(nullptr, test.root.u8string().c_str(), renderer);
      auto &view = test.open("scenes/sky.scene");
      const auto sky = view.scene_.find_object("sky", false);
      const auto value = [&](const char *field) {
        const auto *text = component_value(view.scene_, view.scene_.objects()[sky], "Sky3D", field);
        return std::string(text ? text : "");
      };
      for(const auto &preset : sky_presets) {
        ComponentDraft<sdk::Sky3D> draft;
        sdk::Sky3D before;
        before.time = 9;
        before.sunset_yaw = 40;
        before.picture_yaw = 15;
        draft.refresh(before);
        SkyChoices().apply(draft.value, preset);
        CHECK(view.commit_three_d(sky, "Sky3D", draft.changes()));
        CHECK(value("time") != "9" && value("sunset_yaw") == "40" && value("picture_yaw") == "15" && value("enabled").empty());
        CHECK(value("picture").empty() && value("lens_flare").empty());
        view.history(false, false);
        CHECK(value("time") == "9" && value("clouds").empty() && value("sky_r").empty() && !view.dirty(false));
      }
    }

    void draw_view(ScenePreview &view) {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos({0, 0});
      ImGui::SetNextWindowSize({1000, 700});
      ImGui::Begin("view", nullptr, ImGuiWindowFlags_NoDecoration);
      requested_frame_ms = std::numeric_limits<double>::infinity();
      view.draw_three_d(editor->project_, ImGuiKey_F, ImGuiKey_Space, editor->documents_);
      ImGui::End();
      ImGui::EndFrame();
    }

    static void every_field_of_every_3d_component_can_be_edited() {
      EditorTestAccess test;
      write_asset_files(test.root);
      // What a component needs beside it and in its own fields before it is complete. References are set by the test.
      struct Setup { std::string_view component, beside, fields; };
      constexpr Setup setups[] = {
        {"MeshRenderer3D", "", "mesh=assets/man.mesh.json reflection_picture=assets/tiles.png"},
        {"Sprite3D", "", "asset=assets/tiles clip=walk"}, {"Ui3D", "", "asset=assets/menu.ui.json"},
        {"Decal3D", "", "texture=assets/tiles.png"}, {"AudioEmitter3D", "", "clip=assets/tone.wav"},
        {"Vfx3D", "", "asset=assets/smoke.vfx3d.json"}, {"Collider3D", "", "convex_mesh=assets/box.mesh.json"},
        {"Lod3D", "MeshRenderer3D", "mesh_1=assets/man.mesh.json"}, {"UvScroll3D", "MeshRenderer3D", ""},
        {"Animator3D", "MeshRenderer3D", "skeleton=assets/man.skel.json animations=assets/man.anim3d.json clip=walk upper_bone=hips"},
        {"Ragdoll3D", "Animator3D", ""}, {"RigidBody3D", "Collider3D", ""}, {"Velocity3D", "RigidBody3D", ""},
        {"CameraRig3D", "Camera3D", ""}, {"AudioZone3D", "Zone3D", ""}, {"BuoyancyZone3D", "", "surface=0"},
      };
      const auto setup_of = [&](std::string_view component) {
        for(const auto &setup : setups) if(setup.component == component) return setup;
        return Setup{component, "", ""};
      };
      std::string refused;
      unsigned components = 0, references = 0;
      for(uint16_t id = 0; id < sdk::component_count(); ++id) {
        const auto &native = *sdk::component_by_id(id);
        const std::string_view name = native.name;
        if(!native.builtin || name.size() < 2 || name.substr(name.size() - 2) != "3D") continue;
        ++components;
        std::string text = "scene 1 Fields\nentity left\n  Transform3D x=-3\n  Collider3D\n  RigidBody3D\n"
          "entity right\n  Transform3D x=3\n  Collider3D\n  RigidBody3D\nentity room_a\n  Transform3D x=-3\n  Zone3D half_x=3 half_y=2 half_z=2\n"
          "entity room_b\n  Transform3D x=3\n  Zone3D half_x=3 half_y=2 half_z=2\nentity subject\n";
        if(name != "Transform3D") text += "  Transform3D\n";
        for(auto setup = setup_of(name); ; setup = setup_of(setup.beside)) {
          text += "  " + std::string(setup.component) + " " + std::string(setup.fields) + "\n";
          if(setup.beside.empty()) break;
        }
        const std::string path = "scenes/" + std::string(name) + ".scene";
        write(test.root / path, text);
        auto &view = test.open(path.c_str());
        const auto subject = view.scene_.find_object("subject", false);
        const auto type_id = view.scene_.type_id(name);
        const auto *type = type_id == UINT16_MAX ? nullptr : view.scene_.type(type_id);
        if(!type) { refused += std::string(name) + ": not in the registry\n"; continue; }
        const auto put = [&](uint8_t field, const std::string &value) {
          const std::string_view written = value;
          view.notice_.clear();
          const bool ok = view.edit_scene_field(subject, type_id, field, &written);
          if(!ok) refused += std::string(name) + "." + type->fields[field].name + "=" + value + ": " + view.notice_ + "\n";
          return ok;
        };
        bool second = false;
        for(uint8_t i = 0; i < type->field_count; ++i) {
          const auto &field = type->fields[i];
          if(field.type != sdk::FieldType::Entity) continue;
          ++references;
          const bool room = std::string_view(field.name).substr(0, 4) == "zone";
          put(i, second ? room ? "@room_b" : "@right" : room ? "@room_a" : "@left");
          second = true;
        }
        // The references stay set. Each other value is written alone and taken back.
        if(!view.refresh_three_d()) refused += std::string(name) + " cannot be drawn\n";
        for(uint8_t i = 0; i < type->field_count; ++i) {
          const auto &field = type->fields[i];
          if(field.type == sdk::FieldType::Entity) continue;
          char buffer[sdk::max_value_text];
          const auto *set = component_value(view.scene_, view.scene_.objects()[subject], name, field.name);
          const auto *usual = set ? set : field_default(view.registry_, *type, field, buffer);
          const std::string current = usual ? usual : "";
          std::vector<std::string> values{current};
          if(field.choice_count) for(uint8_t c = 0; c < field.choice_count; ++c) values.push_back(std::to_string(field.choices[c].value));
          else if(field.type == sdk::FieldType::Bool) values = {"true", "false"};
          else if(field.type == sdk::FieldType::Float) values.push_back(std::to_string(std::strtof(current.c_str(), nullptr) * .99f));
          for(const auto &value : values) {
            const auto revision = view.revision_;
            if(put(i, value) && view.revision_ != revision) view.history(false, false);
          }
        }
        while(view.can_history(false, false)) view.history(false, false);
      }
      if(!refused.empty()) std::fprintf(stderr, "Refused:\n%s", refused.c_str());
      CHECK(refused.empty() && components > 30 && references >= 7);
    }

    static void a_camera_added_from_a_flat_view_is_flat() {
      EditorTestAccess test;
      auto &view = test.open("scenes/room.scene");
      for(int i = 0; i < 3; ++i) test.draw_view(view);
      ImGui::ActivateItemByID(ImHashStr("Flat view", 0, ImHashStr("view")));
      for(int i = 0; i < 3; ++i) test.draw_view(view);
      CHECK(!view.dirty(false));
      view.place_three_d(test.editor->project_, Placement3D::Camera, {});
      const auto key = std::string(view.scene_.objects()[view.selected_].key);
      CHECK(value(view, key.c_str(), "Camera3D", "projection") == "1");
      CHECK(std::stof(value(view, key.c_str(), "Camera3D", "view_height")) > 1);
      // The new camera shows the same, and one Undo brings the old one back.
      test.draw_view(view);
      CHECK(view.error_.empty());
      view.history(false, false);
      CHECK(!view.dirty(false) && value(view, "camera", "Camera3D", "active").empty());
    }

    static void playing_a_clip_leaves_the_scene_alone_and_ends_with_the_selection() {
      EditorTestAccess test;
      write(test.root / "assets/man.mesh.json", R"({"version":1,"vertices":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,0,0],[0,1,0,0,0,1,0,0]],)"
        R"("skin":[[0,255,0,0],[0,255,0,0],[0,255,0,0]],"primitives":[{"indices":[0,1,2]}]})");
      write(test.root / "assets/man.skel.json", R"({"version":1,"bones":[{"name":"hips"}]})");
      write(test.root / "assets/man.anim3d.json", R"({"version":1,"clips":[{"name":"walk","tracks":[{"bone":0,"keys":)"
        R"([[0,0,0,0,0,0,0,1,1,1,1],[1,1,0,0,0,0,0,1,1,1,1]]}]}]})");
      write(test.root / "scenes/room.scene", "scene 1 Room\nentity camera\n  Transform3D z=6\n  Camera3D\nentity man\n  Transform3D\n"
        "  MeshRenderer3D mesh=assets/man.mesh.json\n"
        "  Animator3D skeleton=assets/man.skel.json animations=assets/man.anim3d.json clip=walk\n");
      const auto saved = read(test.root / "scenes/room.scene");
      auto &view = test.open("scenes/room.scene");
      view.selected_ = view.scene_.find_object("man", false);
      const auto revision = view.revision_;
      auto &io = ImGui::GetIO();
      for(int i = 0; i < 3; ++i) test.draw_view(view);
      // Nothing plays yet, so the editor may sleep.
      CHECK(!std::isfinite(requested_frame_ms));
      const auto &style = ImGui::GetStyle();
      io.AddMousePosEvent(style.WindowPadding.x + 10, 700 - style.WindowPadding.y - ImGui::GetFontSize());
      test.draw_view(view);
      io.AddMouseButtonEvent(0, true);
      test.draw_view(view);
      io.AddMouseButtonEvent(0, false);
      for(int i = 0; i < 3; ++i) test.draw_view(view);
      CHECK(std::isfinite(requested_frame_ms));
      CHECK(!view.dirty(false) && !view.can_history(false, false) && view.revision_ == revision);
      CHECK(read(test.root / "scenes/room.scene") == saved);
      view.selected_ = 0;
      test.draw_view(view);
      CHECK(!std::isfinite(requested_frame_ms));
      view.selected_ = view.scene_.find_object("man", false);
      for(int i = 0; i < 2; ++i) test.draw_view(view);
      CHECK(!std::isfinite(requested_frame_ms));
      io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    }

    static void collision_outlines_show_for_every_entity_only_when_asked() {
      EditorTestAccess test;
      write(test.root / "scenes/yard.scene", "scene 1 Yard\nentity camera\n  Transform3D z=6\n  Camera3D\n"
        "entity crate\n  Transform3D\n  Collider3D\nentity hero\n  Transform3D x=1\n  CharacterController3D\n"
        "entity door\n  Transform3D x=-1 rotation_y=0.3826834 rotation_w=0.9238795\n  TriggerVolume3D half_z=0.2\n");
      auto &view = test.open("scenes/yard.scene");
      const auto none = test.overlay(view, "camera");
      const auto crate = test.overlay(view, "crate");
      CHECK(crate > none);
      view.show_collision_ = true;
      const auto all = test.overlay(view, "camera");
      CHECK(all > crate);
      view.show_collision_ = false;
      // A turned trigger is a larger box in the game, and the view says so.
      test.overlay(view, "door");
      CHECK(view.collision_3d_->notes("TriggerVolume3D").size() == 1);
      CHECK(!view.dirty(false) && !view.can_history(false, false));
      write(test.root / "scenes/flat.scene", "scene 1 Flat\nentity hero\n  Transform2D x=40 y=40\n  BoxCollider2D\n"
        "entity wall\n  Transform2D x=80 y=80\n  BoxCollider2D\nentity spot\n  Transform2D x=9 y=9\n");
      auto &flat = test.open("scenes/flat.scene");
      const auto plain = test.overlay(flat, "spot");
      CHECK(test.overlay(flat, "hero") > plain);
      flat.show_collision_ = true;
      CHECK(test.overlay(flat, "spot") > plain && !flat.dirty(false));
    }

    static void a_fit_on_an_instance_is_an_override_and_one_undo_step() {
      EditorTestAccess test;
      test.write_mesh();
      write(test.root / "scenes/yard.scene", "scene 1 Yard\nprefab crate\n  Transform3D\n  MeshRenderer3D mesh=assets/stone-wall.mesh.json\n"
        "  Collider3D category=4\nentity camera\n  Transform3D z=6\n  Camera3D\nentity one : crate\n  Transform3D x=1\nentity bare\n  Transform3D\n  Collider3D\n");
      auto &view = test.open("scenes/yard.scene");
      const auto one = view.scene_.find_object("one", false), crate = view.scene_.find_object("crate", true);
      CHECK(view.fit_collision_3d(test.root, one, "Collider3D", false).empty() && !view.dirty(false));
      CHECK(contains(view.fit_collision_3d(test.root, view.scene_.find_object("bare", false), "Collider3D", false), "MeshRenderer3D"));
      CHECK(view.fit_collision_3d(test.root, one, "Collider3D", true).empty());
      CHECK(value(view, "one", "Collider3D", "offset_y") == "-2" && value(view, "one", "Collider3D", "category") == "4");
      CHECK(!component_value(view.scene_, view.scene_.objects()[crate], "Collider3D", "offset_y"));
      view.history(false, false);
      CHECK(!view.dirty(false) && value(view, "one", "Collider3D", "offset_y").empty());
      CHECK(view.fit_collision_3d(test.root, crate, "Collider3D", true).empty());
      CHECK(value(view, "one", "Collider3D", "offset_y") == "-2");
    }

    // One frame of a scene view with the mouse at a place, as the window backend reports it.
    void point(ScenePreview &view, ImVec2 mouse, bool down, bool escape = false) {
      auto &io = ImGui::GetIO();
      io.AddMousePosEvent(mouse.x, mouse.y);
      io.AddMouseButtonEvent(0, down);
      io.AddKeyEvent(ImGuiKey_Escape, escape);
      ImGui::NewFrame();
      ImGui::SetNextWindowPos({0, 0});
      ImGui::SetNextWindowSize({800, 600});
      ImGui::Begin("viewport");
      view.draw_viewport(editor->project_, ImGuiKey_F, ImGuiKey_Space, editor->documents_);
      canvas_min = ImGui::GetItemRectMin();
      canvas_max = ImGui::GetItemRectMax();
      ImGui::End();
      ImGui::Render();
    }
    ImVec2 canvas_min{}, canvas_max{};

#ifdef _WIN32
    // The rendered image a scene view shows, without the lines drawn over it.
    std::vector<uint32_t> image(ScenePreview &view) {
      for(int i = 0; i < 3; ++i) point(view, {-50, -50}, false);
      SDL_Texture *shown = nullptr;
      for(const auto *list : ImGui::GetDrawData()->CmdLists)
        for(const auto &command : list->CmdBuffer)
          if(!shown && command.GetTexID() != ImGui::GetIO().Fonts->TexID) shown = reinterpret_cast<SDL_Texture *>(command.GetTexID());
      int width = 0, height = 0;
      CHECK(shown && SDL_QueryTexture(shown, nullptr, nullptr, &width, &height) == 0);
      std::vector<uint32_t> pixels(size_t(width) * height);
      auto *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, width, height);
      CHECK(target && SDL_SetRenderTarget(renderer, target) == 0 && SDL_RenderCopy(renderer, shown, nullptr, nullptr) == 0);
      CHECK(SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, pixels.data(), width * 4) == 0);
      SDL_SetRenderTarget(renderer, nullptr);
      SDL_DestroyTexture(target);
      return pixels;
    }

    static void the_view_follows_the_mipmaps_setting_at_once() {
      EditorTestAccess test;
      test.create("Far Tiles", true);
      const auto root = test.editor->project_.root();
      // The starter floor with its tiles ten times as small, so that they are far away from any camera.
      write(root / "assets/floor.mesh.json", R"({"version":1,"vertices":[[-6,0,-6,0,1,0,0,0],[-6,0,6,0,1,0,0,60],)"
        R"([6,0,6,0,1,0,60,60],[6,0,-6,0,1,0,60,0]],"primitives":[{"indices":[0,1,2,0,2,3]}]})");
      auto &view = test.open("scenes/main.scene");
      const auto choose = [&](bool mipmaps) {
        auto settings = test.editor->project_.render_settings();
        settings.mipmaps = mipmaps;
        test.editor->project_.set_render_settings(settings);
        return test.image(view);
      };
      const auto off = choose(false), on = choose(true);
      CHECK(off != on && choose(false) == off && !view.dirty(false));
    }
    // One frame of the inspector of one component.
    void inspect(ScenePreview &view, const char *component) {
      ImGui::NewFrame();
      ImGui::SetNextWindowSize({500, 600});
      ImGui::Begin("inspector");
      view.draw_three_d_inspector(root, view.selected_, view.scene_.type_id(component));
      ImGui::End();
      ImGui::Render();
    }

    // Opens the list of an asset field, clicks a file in it and returns whether that became the saved value.
    bool choose(ScenePreview &view, const char *component, const char *label, const char *field, const char *file) {
      const auto panel = ImHashStr("inspector");
      for(int i = 0; i < 2; ++i) inspect(view, component);
      ImGui::ActivateItemByID(ImHashStr("##asset", 0, ImHashStr(label, 0, panel)));
      for(int i = 0; i < 3; ++i) inspect(view, component);
      CHECK(!GImGui->OpenPopupStack.empty());
      ImGui::ActivateItemByID(GImGui->OpenPopupStack.back().Window->GetID(file));
      for(int i = 0; i < 3; ++i) inspect(view, component);
      const bool chosen = value(view, view.scene_.objects()[view.selected_].key, component, field) == file;
      ImGui::ClosePopupsOverWindow(nullptr, false);
      inspect(view, component);
      return chosen;
    }

    // Clicks a button of the whole editor, wherever its panel is.
    void press(const char *label) {
      for(int i = 0; i < 3; ++i) frame();
      std::vector<ImGuiID> buttons;
      for(auto *window : GImGui->Windows) if(window->WasActive) buttons.push_back(window->GetID(label));
      for(const auto button : buttons) {
        ImGui::ActivateItemByID(button);
        for(int i = 0; i < 2; ++i) frame();
      }
    }

    static void copied_files_are_in_every_3d_list_after_a_refresh() {
      const char *slab = R"({"version":1,"vertices":[[-2,0,-2,0,1,0,0,0],[-2,0,2,0,1,0,0,0],[2,0,2,0,1,0,0,0],[2,0,-2,0,1,0,0,0]],)"
        R"("primitives":[{"indices":[0,1,2,0,2,3]}]})";
      enum Way { RefreshFiles, Reload, ReloadAssets, OtherProgram };
      for(const auto way : {RefreshFiles, Reload, ReloadAssets, OtherProgram}) {
        EditorTestAccess test;
        write(test.root / "assets/old.mesh.json", slab);
        write(test.root / "scenes/yard.scene", "scene 1 Yard\nentity camera\n  Transform3D z=6\n  Camera3D\nentity floor\n  Transform3D\n"
          "  MeshRenderer3D mesh=assets/old.mesh.json\n  Sprite3D\n  Ui3D\n");
        auto &view = test.open("scenes/yard.scene");
        view.selected_ = view.scene_.find_object("floor", false);
        // The lists are filled before the files come.
        CHECK(!test.choose(view, "MeshRenderer3D", "Mesh", "mesh", "assets/new.mesh.json"));
        const auto before = test.image(view);
        // The Reload button is off while the scene has unsaved work.
        const bool unsaved = way != Reload;
        if(unsaved) CHECK(view.commit_three_d(view.selected_, "Transform3D", {{"z", "0.5"}}));
        const auto edited = test.image(view);

        write(test.root / "assets/new.mesh.json", slab);
        write(test.root / "assets/new.material.json", R"({"version":1,"color":[255,0,0]})");
        write_asset_files(test.root);
        fs::copy_file(test.root / "assets/tiles.png", test.root / "assets/new.png");
        fs::copy_file(test.root / "assets/tiles.sprite.json", test.root / "assets/new.sprite.json");
        fs::copy_file(test.root / "assets/menu.ui.json", test.root / "assets/new.ui.json");
        // A build copies the assets next to the game. Those copies are not the project's files.
        for(const char *build : {"build-windows/Debug/data/assets", "cmake-build-debug/data/assets"})
          for(const char *name : {"new.mesh.json", "new.material.json", "new.png"}) {
            fs::create_directories(test.root / build);
            fs::copy_file(test.root / "assets" / name, test.root / build / name);
          }
        // The mesh in use changes too: it is half as large.
        write(test.root / "assets/old.mesh.json", R"({"version":1,"vertices":[[-1,0,-1,0,1,0,0,0],[-1,0,1,0,1,0,0,0],[1,0,1,0,1,0,0,0],[1,0,-1,0,1,0,0,0]],)"
          R"("primitives":[{"indices":[0,1,2,0,2,3]}]})");
        if(way == RefreshFiles) test.press("Refresh files");
        else if(way == Reload) {
          test.point(view, {-50, -50}, false);
          ImGui::ActivateItemByID(ImHashStr("Reload", 0, ImHashStr("viewport")));
          for(int i = 0; i < 2; ++i) test.point(view, {-50, -50}, false);
          test.frame();
        } else if(way == ReloadAssets) test.editor->three_d_.invalidate();
        else {
          test.editor->documents_.refresh_files(true);
          test.frame();
        }
        CHECK(view.selected_ == view.scene_.find_object("floor", false) && view.dirty(false) == unsaved);
        if(way != OtherProgram) CHECK(test.image(view) != (unsaved ? edited : before));
        CHECK(!test.choose(view, "MeshRenderer3D", "Mesh", "mesh", "build-windows/Debug/data/assets/new.mesh.json"));
        CHECK(!test.choose(view, "MeshRenderer3D", "Mesh", "mesh", "cmake-build-debug/data/assets/new.mesh.json"));
        CHECK(!test.choose(view, "MeshRenderer3D", "Material override", "material", "build-windows/Debug/data/assets/new.material.json"));
        CHECK(!test.choose(view, "MeshRenderer3D", "Texture override", "texture", "build-windows/Debug/data/assets/new.png"));
        CHECK(test.choose(view, "MeshRenderer3D", "Mesh", "mesh", "assets/new.mesh.json"));
        CHECK(test.choose(view, "MeshRenderer3D", "Material override", "material", "assets/new.material.json"));
        CHECK(test.choose(view, "MeshRenderer3D", "Texture override", "texture", "assets/new.png"));
        CHECK(test.choose(view, "Ui3D", "UI layout", "asset", "assets/new.ui.json"));
        CHECK(test.choose(view, "Sprite3D", "Sprite asset", "asset", "assets/new"));
        while(view.can_history(false, false)) view.history(false, false);
        CHECK(!view.dirty(false));
      }
    }

    static void a_thin_floor_hides_its_underside_and_near_things_stay_whole() {
      EditorTestAccess test;
      // One piece, as an imported model: red all around, and with a white top drawn last.
      const auto box = [](float x, float y, float z, bool white_top) {
        auto vertices = nlohmann::json::array(), colors = nlohmann::json::array();
        for(int i = 0; i < 12; ++i) {
          const int corner = i < 8 ? i : i - 8 < 2 ? i - 6 : i - 4;
          vertices.push_back({corner & 1 ? x : -x, corner & 2 ? y : -y, corner & 4 ? z : -z, 0, 1, 0, 0, 0});
          colors.push_back({255, i < 8 || !white_top ? 0 : 255, i < 8 || !white_top ? 0 : 255});
        }
        return nlohmann::json{{"version", 1}, {"vertices", vertices}, {"colors", colors}, {"primitives", {{{"indices",
          {0, 1, 5, 0, 5, 4, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 4, 5, 7, 4, 7, 6, 0, 2, 3, 0, 3, 1, 8, 10, 11, 8, 11, 9}}}}}}.dump();
      };
      write(test.root / "assets/floor.mesh.json", box(12, .11f, 12, true));
      write(test.root / "assets/card.mesh.json", box(.05f, .05f, .05f, false));
      write(test.root / "scenes/yard.scene", "scene 1 Yard\nentity camera\n  Transform3D z=6\n  Camera3D\n"
        "entity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json lighting=0\n"
        "entity card\n  Transform3D\n  MeshRenderer3D mesh=assets/card.mesh.json lighting=0\n");
      auto &view = test.open("scenes/yard.scene");
      const auto red = [](uint32_t pixel) { return (pixel & 255) > 200 && (pixel >> 8 & 255) < 60; };
      const auto white = [](uint32_t pixel) { return (pixel & 255) > 200 && (pixel >> 8 & 255) > 200; };
      // From the start distance only the edge of the floor is red: a few rows, not bands across it.
      auto pixels = test.image(view);
      const auto top = std::count_if(pixels.begin(), pixels.end(), white), rest = std::count_if(pixels.begin(), pixels.end(), red);
      CHECK(top > 1000 && rest < top / 10);

      // A small thing close to the eye, while the view still aims at the floor far behind it.
      const auto middle = pixels.size() / 2 + 80;
      ImVec2 over{(test.canvas_min.x + test.canvas_max.x) * .5f, (test.canvas_min.y + test.canvas_max.y) * .5f};
      test.point(view, over, false);
      ImGui::GetIO().AddMouseWheelEvent(0, 10);
      test.point(view, over, false);
      pixels = test.image(view);
      CHECK(white(pixels[middle]));
      const float distance = std::sqrt(24 * 24 * 2 + .22f * .22f) * .5f * 2.5f * std::exp(-1.5f) - .2f;
      const auto at = [&](float part) { return std::to_string(part * distance); };
      CHECK(view.commit_three_d(view.scene_.find_object("card", false), "Transform3D",
        {{"x", at(std::sin(.6f) * std::cos(.35f))}, {"y", at(std::sin(.35f))}, {"z", at(std::cos(.6f) * std::cos(.35f))}}));
      pixels = test.image(view);
      CHECK(red(pixels[middle]));
      view.history(false, false);
    }
#endif

    static void dragging_a_2d_box_is_one_undo_step_and_leaves_the_entity() {
      EditorTestAccess test;
      write(test.root / "scenes/flat.scene", "scene 1 Flat\nprefab slime\n  BoxCollider2D width=20 height=20\n"
        "entity one : slime\n  Transform2D x=100 y=100\nentity two : slime\n  Transform2D x=200 y=100\n");
      auto &view = test.open("scenes/flat.scene");
      view.selected_ = view.scene_.find_object("one", false);
      view.collision_edit_ = "BoxCollider2D";
      for(int i = 0; i < 3; ++i) test.point(view, {-50, -50}, false);
      const auto edge = [&](double x) { return view.view_.to_screen(x, 110); };
      for(const bool escape : {true, false}) {
        test.point(view, edge(120), false);
        test.point(view, edge(120), true);
        test.point(view, edge(126), true);
        CHECK(view.box_gizmo_.dragging() && !view.dirty(false));
        if(escape) test.point(view, edge(126), true, true);
        test.point(view, edge(126), false);
        CHECK(!view.box_gizmo_.dragging() && view.dirty(false) != escape);
      }
      CHECK(value(view, "one", "BoxCollider2D", "width") == "26" && value(view, "two", "BoxCollider2D", "width") == "20");
      CHECK(value(view, "one", "Transform2D", "x") == "100" && view.selected_ == view.scene_.find_object("one", false));
      view.history(false, false);
      CHECK(!view.dirty(false) && !view.can_history(false, false));
      // Without the handles, the same drag on another entity selects and moves as before.
      view.selected_ = view.scene_.find_object("two", false);
      view.collision_edit_.clear();
      test.point(view, view.view_.to_screen(200, 100), false);
      test.point(view, view.view_.to_screen(200, 100), true);
      test.point(view, view.view_.to_screen(230, 100), true);
      test.point(view, view.view_.to_screen(230, 100), false);
      CHECK(std::lround(std::strtod(value(view, "two", "Transform2D", "x").c_str(), nullptr)) == 230);
    }

    static void dragging_a_3d_shape_is_one_undo_step(bool flat) {
      EditorTestAccess test;
      write(test.root / "scenes/yard.scene", "scene 1 Yard\nentity camera\n  Transform3D z=6\n  Camera3D\nentity ball\n  Transform3D\n  Collider3D shape=1\n");
      auto &view = test.open("scenes/yard.scene");
      view.selected_ = view.scene_.find_object("ball", false);
      view.collision_edit_ = "Collider3D";
      view.frame_requested_ = true;
      if(flat) {
        test.point(view, {-50, -50}, false);
        ImGui::ActivateItemByID(ImHashStr("Flat view", 0, ImHashStr("viewport")));
      }
      for(int i = 0; i < 3; ++i) test.point(view, {-50, -50}, false);
      // Framed, the round handle of the offset is in the middle of the view.
      const ImVec2 middle{(test.canvas_min.x + test.canvas_max.x) * .5f, (test.canvas_min.y + test.canvas_max.y) * .5f};
      const ImVec2 away{middle.x, middle.y - 60};
      for(const bool escape : {true, false}) {
        test.point(view, middle, false);
        test.point(view, middle, true);
        test.point(view, away, true);
        CHECK(view.collision_3d_->gizmo().dragging() && !view.dirty(false));
        if(escape) test.point(view, away, true, true);
        test.point(view, away, false);
        CHECK(!view.collision_3d_->gizmo().dragging() && view.dirty(false) != escape);
      }
      CHECK(std::strtof(value(view, "ball", "Collider3D", "offset_y").c_str(), nullptr) > .1f);
      CHECK(view.selected_ == view.scene_.find_object("ball", false));
      view.history(false, false);
      CHECK(!view.dirty(false) && !view.can_history(false, false));
      // A new camera takes over the kind of view.
      view.place_three_d(test.editor->project_, Placement3D::Camera);
      CHECK(value(view, view.scene_.objects()[view.selected_].key, "Camera3D", "projection") == (flat ? "1" : "0"));
    }

    static void looking_at_a_prefab_changes_nothing_and_edits_reach_it() {
      EditorTestAccess test;
      test.write_mesh();
      const std::string_view text = "scene 1 Yard\nprefab crate\n  MeshRenderer3D mesh=assets/stone-wall.mesh.json\n  Collider3D\n"
        "prefab idea\n  Velocity3D\nentity camera\n  Transform3D z=6\n  Camera3D\nentity one : crate\n  Transform3D x=1\n  Collider3D size_y=3\n";
      write(test.root / "scenes/yard.scene", text);
      auto &view = test.open("scenes/yard.scene");
      const auto objects = view.scene_.objects().size();
      view.show_prefab(view.scene_.find_object("crate", true));
      for(int i = 0; i < 3; ++i) test.point(view, {-50, -50}, false);
      CHECK(view.prefab_shown() && view.prefab_scene_->reason.empty() && view.prefab_scene_->object != sdk::scene_end);
      CHECK(!view.dirty(false) && !view.can_history(false, false) && view.scene_.objects().size() == objects);
      CHECK(view.fit_collision_3d(test.root, view.selected_prefab_, "Collider3D", true).empty());
      test.point(view, {-50, -50}, false);
      CHECK(value(view, "one", "Collider3D", "offset_y") == "-2" && value(view, "one", "Collider3D", "size_y") == "3");
      view.history(false, false);
      CHECK(!view.dirty(false) && view.prefab_shown());
      view.show_prefab(view.scene_.find_object("idea", true));
      test.point(view, {-50, -50}, false);
      CHECK(contains(view.prefab_scene_->reason, "nothing to show"));
      view.show_scene();
      test.point(view, {-50, -50}, false);
      CHECK(!view.prefab_shown() && !view.dirty(false) && read(test.root / "scenes/yard.scene") == text);
    }

    static void a_2d_prefab_is_edited_in_its_own_view() {
      EditorTestAccess test;
      write(test.root / "scenes/flat.scene", "scene 1 Flat\nprefab slime\n  BoxCollider2D width=20 height=20\nentity one : slime\n  Transform2D x=100 y=100\n");
      auto &view = test.open("scenes/flat.scene");
      view.show_prefab(view.scene_.find_object("slime", true));
      view.collision_edit_ = "BoxCollider2D";
      for(int i = 0; i < 3; ++i) test.point(view, {-50, -50}, false);
      const auto at = [&](double x) { return view.prefab_canvas_.to_screen(x, 10); };
      test.point(view, at(20), false);
      test.point(view, at(20), true);
      test.point(view, at(24), true);
      test.point(view, at(24), false);
      CHECK(value(view, "one", "BoxCollider2D", "width") == "24" && view.scene_.objects().size() == 2);
      view.history(false, false);
      CHECK(!view.dirty(false) && !view.can_history(false, false));
    }

    static void an_added_sprite_is_in_the_middle_of_the_2d_view() {
      EditorTestAccess test;
      auto &view = test.open("scenes/a.scene");
      view.view_.place({0, 0}, 1);
      view.view_.fit(40, 30, 2);
      view.place_sprite_in_view("assets/door");
      CHECK(value(view, "door", "Transform2D", "x") == "40" && value(view, "door", "Transform2D", "y") == "30");
      CHECK(view.selected_ == view.scene_.find_object("door", false));
      view.place_sprite_in_view("assets/door");
      CHECK(has(view, "door2"));
      view.history(false, false);
      view.history(false, false);
      CHECK(view.scene_.objects().empty() && !view.dirty(false));
    }
  };
}

int main(int argc, char **argv) {
  for(int i = 1; i + 1 < argc; ++i) if(std::string_view(argv[i]) == "--launch_path") {
    write(fs::current_path() / started, read(fs::u8path(argv[i + 1])));
    return EXIT_SUCCESS;
  }
  self = fs::absolute(fs::u8path(argv[0]));
  if(!self.has_extension() && !fs::exists(self)) self += ".exe";
  SDL_SetMainReady();
  SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
  CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);
  auto *surface = SDL_CreateRGBSurfaceWithFormat(0, 64, 64, 32, SDL_PIXELFORMAT_RGBA32);
  renderer = SDL_CreateSoftwareRenderer(surface);
  CHECK(renderer);
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {1280, 800};
  io.Fonts->Build();

  using Test = editor::EditorTestAccess;
  Test::a_start_saves_every_edit_first();
  Test::a_file_changed_on_disk_stops_the_start();
#ifdef _WIN32
  Test::a_read_only_scene_says_so_and_keeps_the_edit();
#endif
  Test::an_unfinished_component_stops_the_start();
  Test::an_added_mesh_stands_on_the_ground_and_one_undo_removes_it();
  Test::an_added_floor_stays_level_with_the_ground();
  Test::an_added_shape_is_solid_and_shares_one_file();
  Test::a_selected_spot_light_shows_its_cone_right_after_opening();
  Test::every_colour_has_a_swatch();
  Test::the_startup_scene_changes_without_reopening();
#ifdef _WIN32
  Test::a_new_3d_project_starts_with_something_to_see();
  Test::the_view_follows_the_mipmaps_setting_at_once();
  Test::copied_files_are_in_every_3d_list_after_a_refresh();
  Test::a_thin_floor_hides_its_underside_and_near_things_stay_whole();
  Test::a_3d_project_has_2d_scenes_too();
  Test::the_first_3d_component_offers_3d_and_run_asks_again();
#endif
  Test::an_added_particle_effect_plays_in_the_view_and_refuses_bad_values();
  Test::an_added_spot_light_is_ready_and_one_undo_removes_it();
  Test::holding_a_mesh_is_one_undo_step_and_an_instance_can_differ();
  Test::a_sky_preset_is_one_undo_step();
  Test::every_field_of_every_3d_component_can_be_edited();
  Test::a_camera_added_from_a_flat_view_is_flat();
  Test::playing_a_clip_leaves_the_scene_alone_and_ends_with_the_selection();
  Test::an_added_sprite_is_in_the_middle_of_the_2d_view();
  Test::looking_at_a_prefab_changes_nothing_and_edits_reach_it();
  Test::a_2d_prefab_is_edited_in_its_own_view();
  Test::dragging_a_2d_box_is_one_undo_step_and_leaves_the_entity();
  for(const bool flat : {false, true}) Test::dragging_a_3d_shape_is_one_undo_step(flat);
  Test::a_fit_on_an_instance_is_an_override_and_one_undo_step();
  Test::collision_outlines_show_for_every_entity_only_when_asked();

  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_FreeSurface(surface);
  SDL_Quit();
  std::puts("Editor flow tests passed");
  return EXIT_SUCCESS;
}
