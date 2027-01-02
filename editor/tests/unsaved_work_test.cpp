// What happens to unsaved work when the editor closes or crashes, in the whole editor.
#include "../editor_app.hpp"
#include "../scene_preview_internal.hpp"
#include "check.hpp"

#include <imgui_internal.h>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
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

  // Every file below a folder with its bytes.
  std::map<std::string, std::string> files(const fs::path &folder) {
    std::map<std::string, std::string> found;
    if(fs::exists(folder))
      for(const auto &entry : fs::recursive_directory_iterator(folder))
        if(entry.is_regular_file()) found[entry.path().lexically_relative(folder).generic_u8string()] = read(entry.path());
    return found;
  }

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
      const auto garden = fs::u8path(BLIT_EDITOR_TEST_REGISTRY).parent_path().parent_path() / "garden-walk";
      fs::copy(garden / "assets", root / "assets", fs::copy_options::recursive);
      fs::copy(garden / "scenes", root / "garden", fs::copy_options::recursive);
      SDL_setenv("BLIT_EDITOR_USER_DIR", user.u8string().c_str(), 1);
      start();
    }
    ~EditorTestAccess() { ImGui::ClosePopupsOverWindow(nullptr, false); }

    fs::path user = folder.root / "user";
    double now = 0;

    // Starts an editor. One that is still open ends without an answer about its unsaved files, like in a crash.
    void start() {
      ImGui::ClosePopupsOverWindow(nullptr, false);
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

    // Lets the time for the next copies pass and waits for them.
    void copy() {
      auto &copies = *editor->safety_copies_;
      for(int i = 0; i < 3; ++i) {
        std::vector<UnsavedFile> unsaved;
        editor->commands_.unsaved_files(unsaved);
        copies.update(unsaved, now += SafetyCopies::pause_ms);
        copies.wait();
      }
      CHECK(copies.problem().empty());
    }

    // The copies the editor offers after its start.
    std::vector<Editor::LeftoverRow> &offered() {
      editor->safety_copies_->wait();
      editor->tick_safety_copies();
      return editor->leftovers_;
    }

    void restore(const std::string &path) {
      auto &rows = offered();
      const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto &entry) { return entry.copy.path == path; });
      CHECK(row != rows.end());
      editor->restore_leftover(row->copy);
      rows.erase(row);
    }

    Documents::Tab &tab(const std::string &path) {
      editor->documents_.open(path);
      for(auto &entry : editor->documents_.tabs_) if(entry.path == path) return entry;
      test::fail(__FILE__, __LINE__, "the document is open");
    }

    void type(const std::string &path, std::string text) {
      auto &entry = tab(path);
      entry.content = std::move(text);
      entry.content_changed();
    }

    // Paints one cell of the top layer, and a solid cell when asked.
    blit::Point paint(ScenePreview &view, bool solid) {
      view.prepare_map(editor->project_);
      const blit::Point cell(2, 3);
      auto &map = *view.map_;
      const auto &layer = map.tiles.map()->layers.at(map.tiles.map()->layer_order[map.layer]);
      view.select_brush(layer.tile_at(cell) == 1 ? 2 : 1);
      view.paint_rectangle(cell.x, cell.y, cell.x, cell.y);
      CHECK(view.native_map_dirty());
      if(solid) {
        map.solid_brush = map.tiles.solidity(cell) == sdk::SolidOverride::Solid ? sdk::SolidOverride::Walkable : sdk::SolidOverride::Solid;
        view.paint_rectangle(cell.x, cell.y, cell.x, cell.y);
        CHECK(view.map_sidecar_dirty());
      }
      return cell;
    }

    static blit::TileRef tile(const ScenePreview &view, blit::Point cell) {
      const auto &map = *view.map_->tiles.map();
      return map.layers.at(map.layer_order[view.map_->layer]).tile_at(cell);
    }

    static bool has(const ScenePreview &view, const char *key) { return view.scene_.find_object(key, false) != sdk::scene_end; }

    static void work_survives_a_crash_and_one_undo_goes_back_to_the_file() {
      EditorTestAccess test;
      auto &sprites = test.editor->sprites_;
      auto &tilesets = test.editor->tilesets_;
      const std::string sprite = "assets/gardener.sprite.json", tileset = "assets/garden.tileset.json", effect = "assets/vfx/fountain-pop.vfx.json";
      add(test.scene(), "hero");
      auto &view = test.scene("garden/main.scene");
      const auto cell = test.paint(view, true);
      const auto painted = tile(view, cell);
      const auto solid = view.map_->tiles.solidity(cell);
      sprites.open(sprite);
      SpriteAssets::record_edit(sprites.tabs_.at(sprite));
      sprites.tabs_.at(sprite).descriptor.clips.begin()->second.frames[0].duration_ms = 777;
      SpriteAssets::changed(sprites.tabs_.at(sprite));
      tilesets.open(tileset);
      tilesets.tabs_.at(tileset).descriptor.properties["slippery"].set(1, true);
      TilesetAssets::edited(tilesets.tabs_.at(tileset));
      test.type("notes.txt", "first\nhalf a sen");
      test.type("assets/input.bindings", "jump keyboard");
      auto broken = test.tab(effect).content;
      broken.insert(broken.size() / 2, "{");
      test.type(effect, broken);
      const auto before = files(test.root);
      test.copy();
      CHECK(files(test.root) == before && files(test.user).size() >= 7);

      test.start();
      CHECK(test.offered().size() == 7 && !test.editor->has_unsaved_files());
      for(const auto &row : test.offered()) CHECK(row.copy.disk == SafetyCopies::Disk::Same);
      for(const char *path : {"scenes/a.scene", "garden/main.map", "notes.txt", "assets/input.bindings"}) test.restore(path);
      for(const auto &path : {sprite, tileset, effect}) test.restore(path);
      CHECK(test.offered().empty() && files(test.root) == before);

      auto &scene = test.scene();
      auto &map = test.scene("garden/main.map");
      auto &sprite_tab = test.editor->sprites_.tabs_.at(sprite);
      auto &tileset_tab = test.editor->tilesets_.tabs_.at(tileset);
      CHECK(has(scene, "hero") && scene.dirty(false));
      CHECK(tile(map, cell) == painted && map.map_->tiles.solidity(cell) == solid && map.native_map_dirty() && map.map_sidecar_dirty());
      CHECK(sprite_tab.descriptor.clips.begin()->second.frames[0].duration_ms == 777 && sprite_tab.dirty);
      CHECK(tileset_tab.descriptor.properties.count("slippery") && tileset_tab.dirty);
      CHECK(test.tab("notes.txt").content == "first\nhalf a sen" && test.tab("assets/input.bindings").content == "jump keyboard");
      CHECK(test.tab(effect).content == broken);

      scene.history(false, false);
      map.history(true, false);
      test.editor->sprites_.active_tab_ = sprite;
      test.editor->sprites_.history(false);
      test.editor->tilesets_.active_tab_ = tileset;
      test.editor->tilesets_.history(false);
      for(const auto &[panel, path] : {std::pair<Documents::Panel, std::string>{Documents::Text, "notes.txt"},
                                       {Documents::Input, "assets/input.bindings"}, {Documents::Vfx, effect}}) {
        test.editor->documents_.show_tab(panel, path);
        test.editor->documents_.history(panel, false);
      }
      CHECK(!has(scene, "hero") && !test.editor->has_unsaved_files());
      CHECK(!scene.can_history(false, false) && !map.can_history(true, false));
      // Redo brings the work back once more, and saving it writes exactly that.
      map.history(true, true);
      scene.history(false, true);
      CHECK(tile(map, cell) == painted && has(scene, "hero"));
      test.editor->save_all_files();
      CHECK(!test.editor->has_unsaved_files() && contains(read(test.root / "scenes/a.scene"), "entity hero"));
      // Saved or undone: no copy is left, also not of the restored work.
      test.copy();
      for(const auto &[path, bytes] : files(test.user)) CHECK(!contains(path, ".copy"));
    }

    static void a_second_crash_right_after_restoring_loses_nothing() {
      EditorTestAccess test;
      test.type("notes.txt", "work");
      test.copy();
      test.start();
      test.restore("notes.txt");
      test.start();
      test.restore("notes.txt");
      CHECK(test.tab("notes.txt").content == "work" && test.tab("notes.txt").modified);
    }

    static void a_file_that_changed_since_is_reported_and_stays_in_reach() {
      EditorTestAccess test;
      test.type("notes.txt", "work");
      add(test.scene(), "hero");
      test.copy();
      write(test.root / "notes.txt", "pulled");
      fs::remove_all(test.root / "scenes");
      write(test.root / "blit-project.json", R"({"name":"Unsaved","scene":"garden/shed.scene","registry":"registry.json"})");
      test.start();
      auto &rows = test.offered();
      CHECK(rows.size() == 2);
      for(const auto &row : rows) CHECK(row.copy.disk == (row.copy.path == "notes.txt" ? SafetyCopies::Disk::Changed : SafetyCopies::Disk::Missing));
      test.restore("notes.txt");
      CHECK(read(test.root / "notes.txt") == "pulled" && test.tab("notes.txt").content == "work");
      test.editor->documents_.show_tab(Documents::Text, "notes.txt");
      test.editor->documents_.history(Documents::Text, false);
      CHECK(test.tab("notes.txt").content == "pulled" && !test.tab("notes.txt").modified);
      // A deleted file comes back only because the user asked for it.
      CHECK(!fs::exists(test.root / "scenes"));
      test.restore("scenes/a.scene");
      CHECK(contains(read(test.root / "scenes/a.scene"), "entity hero") && has(test.scene(), "hero") && !test.editor->has_unsaved_files());
    }

    static void two_editors_do_not_offer_each_others_work() {
      EditorTestAccess test;
      test.type("notes.txt", "crashed");
      test.copy();
      test.start();
      CHECK(test.offered().size() == 1);
      test.type("notes.txt", "first editor");
      test.copy();
      {
        Editor second(nullptr, test.root.u8string().c_str(), renderer);
        second.safety_copies_->wait();
        second.tick_safety_copies();
        CHECK(second.leftovers_.empty());
        second.request_leave();
        CHECK(second.take_leave());
      }
      test.start();
      CHECK(test.offered().size() == 2);
    }

    static void a_never_saved_sprite_comes_back_as_a_draft() {
      EditorTestAccess test;
      auto &sprites = test.editor->sprites_;
      sprites.new_image_ = "assets/door.png";
      sprites.create(test.root / "assets/sprite/new.sprite.json", "assets/sprite/new.sprite.json");
      test.copy();
      test.start();
      test.restore("assets/sprite/new.sprite.json");
      const auto &tab = test.editor->sprites_.tabs_.at("assets/sprite/new.sprite.json");
      CHECK(tab.dirty && !tab.original && tab.descriptor.image == "assets/door.png" && tab.preview.texture);
      CHECK(!fs::exists(test.root / "assets/sprite/new.sprite.json"));
    }

    static void a_scene_copy_that_does_not_load_keeps_the_scene_and_the_copy() {
      EditorTestAccess test;
      add(test.scene(), "hero");
      test.copy();
      test.start();
      auto &rows = test.offered();
      auto &view = test.scene();
      bool failed = false;
      try { view.restore_scene(test.editor->project_, "scene 1 A\nentity hero\n  Gone x=1\n"); }
      catch(const std::exception &) { failed = true; }
      CHECK(failed && !view.dirty(false) && rows.size() == 1);
    }

    // The effect editor keeps a name that it does not accept, so the document stays unsaved without a change in its text.
    static void an_effect_draft_is_part_of_the_copy() {
      EditorTestAccess test;
      const std::string path = "assets/vfx/fountain-pop.vfx.json";
      auto source = test.tab(path).content;
      const auto original = source;
      const auto editor = make_vfx_editor(renderer, test.root);
      auto &effect = *editor;
      const std::vector<std::string> none;
      ImGuiID name = 0;
      const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::Begin("effect");
        CHECK(!effect.draw(source, {none, none, {}, {}, [] {}}));
        ImGui::End();
        for(auto *window : GImGui->Windows) if(contains(window->Name, "stacked")) name = window->GetID("Name");
        ImGui::Render();
      };
      const auto type = [&](const char *text) {
        draw();
        ImGui::ActivateItemByID(name);
        draw();
        draw();
        auto &io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiKey_A, true);
        draw();
        io.AddKeyEvent(ImGuiKey_A, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        draw();
        io.AddKeyEvent(ImGuiKey_Delete, true);
        draw();
        io.AddKeyEvent(ImGuiKey_Delete, false);
        io.AddInputCharactersUTF8(text);
        draw();
        draw();
      };
      std::string note;
      type("Half typed");
      // Still typing: nothing is written yet.
      CHECK(effect.pending() && contains(effect.draft(note), "\"Half typed\"") && note.empty());
      type("");
      CHECK(effect.pending() && contains(effect.draft(note), original.substr(original.find("\"layers\""), 8)) && !note.empty());
      CHECK(source == original);
      ImGui::ClearActiveID();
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
      test.copy();
      CHECK(!files(test.user).empty());
      test.press(question, "Close Without Saving");
      CHECK(test.editor->take_leave() && read(test.root / "scenes/a.scene") == "scene 1 A\n");
      // The user gave the edits up, so nothing is offered again.
      test.start();
      CHECK(test.offered().empty() && !test.editor->has_unsaved_files());
      add(test.scene(), "hero");
      test.copy();

      test.editor->request_leave();
      test.frame();
      test.frame();
      test.press(question, "Save All and Close");
      CHECK(test.editor->take_leave() && contains(read(test.root / "scenes/a.scene"), "entity hero"));
      CHECK(!test.editor->has_unsaved_files());
      test.editor.reset();
      CHECK(files(test.user).empty());
    }

    static void the_list_of_lost_work_restores_and_discards() {
      EditorTestAccess test;
      constexpr const char *list = "Restore unsaved work?";
      test.type("notes.txt", "work");
      add(test.scene(), "hero");
      test.copy();
      test.start();
      CHECK(test.offered().size() == 2);
      test.frame();
      test.frame();
      test.press(list, "Decide Later");
      CHECK(!popup(list) && test.editor->leftovers_.size() == 2);
      test.start();
      test.offered();
      test.frame();
      test.frame();
      test.press(list, "Restore All");
      CHECK(!popup(list) && test.tab("notes.txt").modified && has(test.scene(), "hero"));
      test.start();
      test.offered();
      test.frame();
      test.frame();
      test.press(list, "Discard All...");
      CHECK(test.editor->leftovers_.size() == 2);
      test.press(list, "Discard All");
      CHECK(!popup(list) && !test.editor->has_unsaved_files());
      test.start();
      CHECK(test.offered().empty());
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
  Test::work_survives_a_crash_and_one_undo_goes_back_to_the_file();
  Test::a_second_crash_right_after_restoring_loses_nothing();
  Test::a_file_that_changed_since_is_reported_and_stays_in_reach();
  Test::two_editors_do_not_offer_each_others_work();
  Test::a_never_saved_sprite_comes_back_as_a_draft();
  Test::a_scene_copy_that_does_not_load_keeps_the_scene_and_the_copy();
  Test::an_effect_draft_is_part_of_the_copy();
  Test::the_list_of_lost_work_restores_and_discards();

  ImGui::DestroyContext();
  SDL_DestroyRenderer(renderer);
  SDL_FreeSurface(surface);
  SDL_Quit();
  std::puts("Unsaved work tests passed");
}
