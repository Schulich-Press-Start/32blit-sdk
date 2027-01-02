// What happens to unsaved work when the editor closes, in the whole editor.
#include "../editor_app.hpp"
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
    test::TemporaryFolder folder{"blit-unsaved-work"};
    fs::path root = folder.root / "project";
    std::unique_ptr<Editor> editor;

    EditorTestAccess() {
      write(root / "blit-project.json", R"({"name":"Unsaved","scene":"scenes/a.scene","registry":"registry.json"})");
      fs::copy_file(fs::u8path(BLIT_EDITOR_TEST_REGISTRY), root / "registry.json");
      write(root / "scenes/a.scene", "scene 1 A\n");
      write(root / "notes.txt", "first\r\nsecond\r\n");
      start();
    }
    ~EditorTestAccess() { ImGui::ClosePopupsOverWindow(nullptr, false); }

    void start() {
      editor.reset();
      editor = std::make_unique<Editor>(nullptr, root.u8string().c_str(), renderer);
      CHECK(editor->project_.loaded());
    }

    // Draws one frame of the whole editor.
    void frame() {
      static Appearance appearance;
      ImGui::NewFrame();
      CHECK(editor->draw(appearance));
      ImGui::Render();
    }

    static ImGuiWindow *popup(const char *title) {
      for(const auto &open : GImGui->OpenPopupStack) if(open.Window && std::string_view(open.Window->Name) == title) return open.Window;
      return nullptr;
    }

    // Presses a button by its label, as the keyboard does.
    void press(const char *title, const char *button) {
      auto *window = popup(title);
      CHECK(window);
      const auto id = window->GetID(button);
      ImGui::ActivateItemByID(id);
      frame();
      frame();
    }

    ScenePreview &scene(const char *path = "scenes/a.scene") {
      editor->open_scene(path);
      CHECK(editor->active_scene_->error_.empty());
      return *editor->active_scene_;
    }

    static void add(ScenePreview &view, const char *key) {
      CHECK(view.edit([&](sdk::SceneError &error) { return view.scene_.add_object(key, {}, false, error); }));
    }

    static constexpr const char *question = "Close unsaved files?";

    static void closing_without_unsaved_files_does_not_ask() {
      EditorTestAccess test;
      test.editor->request_leave();
      CHECK(!test.editor->asking_to_leave() && test.editor->take_leave() && !test.editor->take_leave());
    }

    static void closing_with_unsaved_files_asks_first() {
      EditorTestAccess test;
      add(test.scene(), "hero");
      test.editor->request_leave();
      CHECK(test.editor->asking_to_leave() && !test.editor->take_leave());
      test.frame();
      test.frame();
      test.press(question, "Cancel");
      CHECK(!popup(question) && !test.editor->asking_to_leave() && !test.editor->take_leave());
      CHECK(test.editor->has_unsaved_files());

      test.editor->request_leave();
      test.frame();
      test.frame();
      test.press(question, "Close Without Saving");
      CHECK(test.editor->take_leave() && read(test.root / "scenes/a.scene") == "scene 1 A\n");

      test.editor->request_leave();
      test.frame();
      test.frame();
      test.press(question, "Save All and Close");
      CHECK(test.editor->take_leave() && contains(read(test.root / "scenes/a.scene"), "entity hero"));
      CHECK(!test.editor->has_unsaved_files());
    }

    static void a_file_that_cannot_be_saved_keeps_the_editor_open() {
      EditorTestAccess test;
      add(test.scene(), "hero");
      const std::string_view outside = "scene 1 A\nentity outside\n";
      write(test.root / "scenes/a.scene", outside);
      test.editor->request_leave();
      test.frame();
      test.frame();
      test.press(question, "Save All and Close");
      CHECK(test.editor->asking_to_leave() && test.editor->leave_failed_ && !test.editor->take_leave());
      const auto problems = test.editor->commands_.save_problems();
      CHECK(problems.size() == 1 && contains(problems[0].message, "changed on disk"));
      CHECK(read(test.root / "scenes/a.scene") == outside && test.editor->has_unsaved_files());
      test.press(question, "Cancel");
      CHECK(!test.editor->take_leave());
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
  Test::closing_without_unsaved_files_does_not_ask();
  Test::closing_with_unsaved_files_asks_first();
  Test::a_file_that_cannot_be_saved_keeps_the_editor_open();

  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_FreeSurface(surface);
  SDL_Quit();
  std::puts("Unsaved work tests passed");
}
