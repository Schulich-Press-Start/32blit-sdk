// Effect tabs in the whole editor: what a new effect starts as, switching between 2D and 3D, Undo, and a restart.
#include "../editor_app.hpp"
#include "../vfx3d_starts.hpp"
#include "check.hpp"

#include <imgui_internal.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace fs = std::filesystem;

namespace {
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
  SDL_Renderer *renderer;
}

namespace editor {
  struct EditorTestAccess {
    test::TemporaryFolder folder{"blit-effect-editor"};
    fs::path root = folder.root / "project";
    std::unique_ptr<Editor> editor;

    explicit EditorTestAccess(const char *scene3d = "false") {
      write(root / "blit-project.json", std::string(R"({"name":"Effects","scene":"scenes/flat.scene","registry":"registry.json","scene3d":)") + scene3d + "}");
      write(root / "CMakeLists.txt", read(fs::u8path(BLIT_EDITOR_TEST_REGISTRY).parent_path().parent_path().parent_path() / "templates/scene-game/CMakeLists.txt"));
      fs::copy_file(fs::u8path(BLIT_EDITOR_TEST_REGISTRY), root / "registry.json");
      write(root / "scenes/flat.scene", "scene 1 Flat\n");
      write(root / "scenes/room.scene", "scene 1 Room\nentity camera\n  Transform3D z=6\n  Camera3D\n");
      write(root / "assets/vfx/rain.vfx.json", R"({"name":"Rain","duration_ms":800,"layers":[{"x":0,"y":0,"start_ms":100,"discs":[{"scale":1}],"particles":{"capacity":32,"burst":4}}]})");
      write(root / "assets/vfx/fire.vfx3d.json", sdk::detail::write_vfx3d_descriptor(make_effect_start3d(1)).dump(2));
      SDL_setenv("BLIT_EDITOR_USER_DIR", (folder.root / "user").u8string().c_str(), 1);
      start();
    }
    ~EditorTestAccess() { ImGui::ClosePopupsOverWindow(nullptr, false); }

    void start() {
      ImGui::ClosePopupsOverWindow(nullptr, false);
      editor.reset();
      editor = std::make_unique<Editor>(nullptr, root.u8string().c_str(), renderer);
      CHECK(editor->project_.loaded());
    }
    void frame(int count = 1) {
      static Appearance appearance;
      for(int i = 0; i < count; ++i) {
        ImGui::NewFrame();
        CHECK(editor->draw(appearance));
        ImGui::Render();
      }
    }
    Documents &documents() { return editor->documents_; }
    Documents::Tab &tab(const std::string &path) {
      for(auto &entry : documents().tabs_) if(entry.path == path) return entry;
      test::fail(__FILE__, __LINE__, "the document is open");
    }
    // Confirms the New VFX dialog as Create does.
    void create() {
      frame(2);
      ImGuiWindow *window = nullptr;
      for(const auto &open : GImGui->OpenPopupStack) if(open.Window && std::string_view(open.Window->Name) == "New VFX") window = open.Window;
      CHECK(window);
      ImGui::ActivateItemByID(window->GetID("Create"));
      frame(3);
      CHECK(documents().new_vfx_.error.empty());
    }

    static void a_new_effect_is_of_the_kind_the_user_works_in() {
      EditorTestAccess test;
      test.editor->open_scene("scenes/room.scene");
      test.documents().request_new_vfx();
      CHECK(test.documents().new_vfx_3d_ && test.documents().new_vfx_.suffix == ".vfx3d.json");
      test.editor->open_scene("scenes/flat.scene");
      test.documents().request_new_vfx();
      CHECK(!test.documents().new_vfx_3d_ && test.documents().new_vfx_.suffix == ".vfx.json");
      // A choice by hand counts, whatever scene is open.
      test.documents().request_new_vfx(true);
      test.create();
      CHECK(fs::exists(test.root / "assets/vfx/effect.vfx3d.json"));
      CHECK(test.documents().active_path(Documents::Vfx) == "assets/vfx/effect.vfx3d.json");
      for(const char *project : {"false", "true"}) {
        EditorTestAccess empty(project);
        empty.editor->scenes_.clear();
        empty.editor->active_scene_ = nullptr;
        empty.documents().request_new_vfx();
        CHECK(empty.documents().new_vfx_3d_ == (std::string_view(project) == "true"));
      }
    }

    // The pictures and meshes of a starting point come along, and the effect shows without an error.
    static void every_starting_point_opens() {
      EditorTestAccess test;
      for(size_t i = 0; i < effect_starts3d().size(); ++i) {
        test.documents().request_new_vfx(true);
        test.documents().new_vfx_start_ = i;
        test.documents().suggest_new_vfx();
        test.create();
        const auto path = test.documents().active_path(Documents::Vfx);
        test.frame(3);
        CHECK(test.tab(path).vfx && !test.tab(path).unsaved());
        CHECK(test.documents().tabs_.size() == i + 1);
      }
    }

    static void a_2d_effect_becomes_a_new_3d_file() {
      EditorTestAccess test;
      const auto before = read(test.root / "assets/vfx/rain.vfx.json");
      test.documents().refresh_files();
      test.documents().request_new_vfx(true);
      test.documents().new_vfx_source_ = "assets/vfx/rain.vfx.json";
      test.documents().suggest_new_vfx();
      test.create();
      CHECK(test.documents().active_path(Documents::Vfx) == "assets/vfx/rain.vfx3d.json");
      CHECK(contains(read(test.root / "assets/vfx/rain.vfx3d.json"), "\"burst\": 4"));
      CHECK(read(test.root / "assets/vfx/rain.vfx.json") == before);
    }

    // Another tab, the other kind of scene and a 3D effect leave an unsaved 2D effect as it was.
    static void an_unsaved_effect_waits_in_its_tab() {
      EditorTestAccess test;
      const std::string flat = "assets/vfx/rain.vfx.json", room = "assets/vfx/fire.vfx3d.json";
      test.documents().open(flat);
      test.frame(3);
      const auto saved = test.tab(flat).content;
      auto &rain = test.tab(flat);
      rain.vfx->replace(rain.content, read(test.root / flat).replace(saved.find("800"), 3, "900"));
      rain.content_changed();
      test.frame(2);
      CHECK(rain.unsaved() && test.documents().can_history(Documents::Vfx, false));
      test.documents().open(room);
      test.editor->open_scene("scenes/room.scene");
      test.frame(3);
      CHECK(test.documents().active_path(Documents::Vfx) == room && !test.documents().can_history(Documents::Vfx, false));
      test.documents().open(flat);
      test.frame(3);
      CHECK(contains(test.tab(flat).content, "900") && test.tab(flat).unsaved());
      test.documents().history(Documents::Vfx, false);
      test.frame(2);
      CHECK(test.tab(flat).content == saved && !test.tab(flat).unsaved());
    }

    static void tabs_come_back_after_a_restart() {
      EditorTestAccess test;
      const std::string flat = "assets/vfx/rain.vfx.json", room = "assets/vfx/fire.vfx3d.json";
      test.documents().open(flat);
      test.documents().open(room);
      test.documents().open(flat);
      test.frame(3);
      write(test.root / ".editor-layout.json", test.editor->layout_json().dump());
      test.start();
      test.frame(3);
      CHECK(test.documents().open_paths().size() == 2 && test.documents().active_path(Documents::Vfx) == flat);
      CHECK(contains(test.tab(room).label, "3D: ") && contains(test.tab(flat).label, "2D: "));
    }

    static void an_emitter_becomes_an_effect_file_and_back() {
      EditorTestAccess test;
      test.editor->open_scene("scenes/room.scene");
      auto &view = *test.editor->active_scene_;
      write(test.root / "scenes/old.scene", "scene 1 Old\nentity camera\n  Transform3D z=6\n  Camera3D\nentity fire\n  Transform3D\n  ParticleEmitter3D size=2 enabled=false\n");
      test.editor->open_scene("scenes/old.scene");
      auto &old = *test.editor->active_scene_;
      (void)view;
      const auto fire = old.scene_.find_object("fire", false);
      old.make_effect_file(test.root, test.documents(), fire);
      CHECK(old.notice_.empty() && fs::exists(test.root / "assets/vfx/fire-2.vfx3d.json"));
      const auto has = [&](const char *name) { return old.scene_.has_component(old.scene_.objects()[fire], old.scene_.type_id(name)); };
      CHECK(has("Vfx3D") && !has("ParticleEmitter3D"));
      CHECK(test.documents().active_path(Documents::Vfx) == "assets/vfx/fire-2.vfx3d.json");
      old.history(false, false);
      CHECK(!has("Vfx3D") && has("ParticleEmitter3D"));
    }

    // The fill hint agrees with what the device measured: pixels, pixels of pictures, triangles, milliseconds.
    static void the_cost_hint_follows_the_measurements() {
      struct Measured { uint32_t pixels, image_pixels; size_t triangles; float ms; };
      for(const auto &measured : {Measured{46769, 0, 0, .72f}, {76483, 0, 0, .88f}, {76800, 76800, 0, 3.44f}, {25568, 25568, 224, 2.43f}}) {
        EffectResult3D result;
        result.pixels = measured.pixels;
        result.image_pixels = measured.image_pixels;
        result.triangles = measured.triangles;
        const float ms = effect_cost_ms(result);
        CHECK(ms > measured.ms * .7f && ms < measured.ms * 1.3f);
      }
    }

    // The longest duration means "no end": the slider covers the start, and playing goes on past it.
    static void an_endless_effect_has_a_usable_slider() {
      const std::string rain = "assets/vfx/rain.vfx.json", flat = R"("particles":{"capacity":32,"burst":4)";
      for(const auto &[layer, seconds] : {std::pair<std::string, float>{flat, 5.0f},
                                          {flat + R"(,"lifetime_ms":[1000,8000])", 8.1f},
                                          {flat + R"(,"duration_ms":6000,"lifetime_ms":[1000,2000])", 8.1f}}) {
        EditorTestAccess test;
        auto text = read(test.root / rain);
        text.replace(text.find(flat), flat.size(), layer);
        text.replace(text.find("\"duration_ms\":800"), 17, "\"duration_ms\":3600000");
        write(test.root / rain, text);
        test.documents().open(rain);
        test.frame(3);
        auto &vfx = *test.tab(rain).vfx;
        CHECK(std::abs(vfx.timeline_.length - seconds) < .001f);
        vfx.time_ms_ = 20000;
        vfx.timeline_.playing = true;
        test.frame(2);
        CHECK(vfx.timeline_.playing && vfx.time_ms_ >= 20000 && vfx.timeline_.time == vfx.timeline_.length);
        CHECK(test.tab(rain).content == text && !test.tab(rain).unsaved());
      }
      EditorTestAccess test;
      test.documents().open(rain);
      test.frame(3);
      CHECK(test.tab(rain).vfx->timeline_.length == .8f);
    }

    // The panel also works where it has little room.
    static void small_windows_keep_every_part() {
      EditorTestAccess test;
      test.documents().open("assets/vfx/fire.vfx3d.json");
      test.documents().open("assets/vfx/rain.vfx.json");
      for(const ImVec2 size : {ImVec2(1280, 800), ImVec2(640, 480), ImVec2(320, 240)})
        for(const char *path : {"assets/vfx/fire.vfx3d.json", "assets/vfx/rain.vfx.json"}) {
          auto &entry = test.tab(path);
          for(int i = 0; i < 3; ++i) {
            ImGui::NewFrame();
            ImGui::SetNextWindowSize(size);
            ImGui::Begin("host");
            test.documents().draw_vfx(entry);
            ImGui::End();
            ImGui::Render();
          }
          CHECK(!entry.unsaved());
        }
    }
  };
}

int main() {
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
  Test::a_new_effect_is_of_the_kind_the_user_works_in();
  Test::every_starting_point_opens();
  Test::a_2d_effect_becomes_a_new_3d_file();
  Test::an_unsaved_effect_waits_in_its_tab();
  Test::tabs_come_back_after_a_restart();
  Test::an_emitter_becomes_an_effect_file_and_back();
  Test::the_cost_hint_follows_the_measurements();
  Test::an_endless_effect_has_a_usable_slider();
  Test::small_windows_keep_every_part();

  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_FreeSurface(surface);
  SDL_Quit();
  std::puts("effect editor tests passed");
}
