// Flows that need the whole editor: saving before a start, and adding an entity from a file.
#include "../editor_app.hpp"
#include "../component_setup.hpp"
#include "../frame_pacing.hpp"
#include "check.hpp"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>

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

    static void an_added_particle_effect_plays_in_the_view_and_refuses_bad_values() {
      EditorTestAccess test;
      auto &view = test.open("scenes/room.scene");
      const auto before = uint32_t(view.scene_.objects().size());
      view.place_three_d(test.editor->project_, Placement3D::Particles, {});
      CHECK(view.notice_.empty() && view.selected_ == before && has(view, "effect"));
      // The view has prepared the scene with its effect.
      CHECK(view.refresh_three_d());
      CHECK(!view.commit_three_d(before, "ParticleEmitter3D", {{"amount", "9"}}));
      CHECK(contains(view.notice_, "amount"));
      CHECK(view.commit_three_d(before, "ParticleEmitter3D", {{"preset", "4"}}));
      CHECK(value(view, "effect", "ParticleEmitter3D", "preset") == "4");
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
  Test::an_unfinished_component_stops_the_start();
  Test::an_added_mesh_stands_on_the_ground_and_one_undo_removes_it();
  Test::an_added_particle_effect_plays_in_the_view_and_refuses_bad_values();
  Test::an_added_spot_light_is_ready_and_one_undo_removes_it();
  Test::playing_a_clip_leaves_the_scene_alone_and_ends_with_the_selection();
  Test::an_added_sprite_is_in_the_middle_of_the_2d_view();

  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_FreeSurface(surface);
  SDL_Quit();
  std::puts("Editor flow tests passed");
  return EXIT_SUCCESS;
}
