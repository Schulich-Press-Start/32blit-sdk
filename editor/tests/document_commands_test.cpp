#include "../document_commands.hpp"
#include "check.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
  using editor::DocumentCommandTable;
  using editor::NoDocumentCommands;
  using editor::TabbedAssetCommands;
  using editor::test::throws;

  enum Panel { Sprites, Tilesets, Files, PanelCount };

  // A panel of tabs with the SpriteAssets/TilesetAssets API, recording what the menus asked it to do.
  struct FakeAssets {
    std::string active;
    bool active_unsaved = false, any_unsaved = false;
    // A save keeps the file unsaved while this is set.
    std::string error;
    std::vector<std::string> log;

    const std::string &active_path() const { return active; }
    bool active_dirty() const { return active_unsaved; }
    bool dirty() const { return any_unsaved; }
    bool can_history(bool redo) const { return !redo; }
    void history(bool redo) { log.push_back(redo ? "redo" : "undo"); }
    void save(bool all) { log.push_back(all ? "save all" : "save " + active); any_unsaved = !error.empty(); }
    void revert(const std::string &path) { log.push_back("revert " + path); }
    void open(const std::string &path) { log.push_back("open " + path); }
    template<class Visit> void each_unsaved(const Visit &visit) const { if(any_unsaved) visit(active, error); }
    void unsaved_files(const std::string &kind, std::vector<editor::UnsavedFile> &files) const {
      if(any_unsaved) files.push_back({kind, active, 1, {}});
    }
    void restore_copy(const std::string &path, const std::string &bytes) { log.push_back("restore " + path + " " + bytes); }
  };

  using Table = DocumentCommandTable<PanelCount>;

  Table make_table() { return Table(std::make_unique<NoDocumentCommands>("Scene")); }

  void the_edited_panel_dispatches_to_its_registered_document() {
    FakeAssets sprites, tilesets;
    sprites.active = "assets/hero.sprite.json";
    tilesets.active = "assets/grass.tileset.json";
    auto table = make_table();
    table.add({Sprites}, std::make_unique<TabbedAssetCommands<FakeAssets>>(sprites, "Sprite", [] {}));
    table.add({Tilesets}, std::make_unique<TabbedAssetCommands<FakeAssets>>(tilesets, "Tileset", [] {}));

    auto &edited = table.active(Tilesets);
    CHECK(std::string(edited.kind()) == "Tileset");
    CHECK(edited.path() == "assets/grass.tileset.json");
    edited.history(false);
    edited.save();
    CHECK((tilesets.log == std::vector<std::string>{"undo", "save assets/grass.tileset.json"}));
    CHECK(sprites.log.empty());
  }

  void a_panel_without_a_document_disables_every_command() {
    FakeAssets sprites;
    auto table = make_table();
    table.add({Sprites}, std::make_unique<TabbedAssetCommands<FakeAssets>>(sprites, "Sprite", [] {}));
    // No tab open, an unregistered panel, and the "no edited panel" ID all show the disabled fallback.
    for(const std::size_t panel : {std::size_t(Sprites), std::size_t(Files), std::size_t(PanelCount)}) {
      auto &edited = table.active(panel);
      CHECK(std::string(edited.kind()) == "Scene");
      CHECK(edited.path().empty());
      CHECK(!edited.dirty());
      CHECK(!edited.can_history(false));
      CHECK(!edited.can_history(true));
      CHECK(!edited.can_revert());
    }
  }

  void each_panel_registers_one_document_type() {
    FakeAssets sprites, tilesets;
    auto table = make_table();
    table.add({Sprites, Files}, std::make_unique<TabbedAssetCommands<FakeAssets>>(sprites, "Sprite", [] {}));
    CHECK(throws<std::logic_error>([&] {
      table.add({Tilesets, Files}, std::make_unique<TabbedAssetCommands<FakeAssets>>(tilesets, "Tileset", [] {}));
    }));
    CHECK(throws<std::logic_error>([&] {
      table.add({PanelCount}, std::make_unique<TabbedAssetCommands<FakeAssets>>(tilesets, "Tileset", [] {}));
    }));
    // The rejected registration left Tilesets free.
    tilesets.active = "assets/grass.tileset.json";
    table.add({Tilesets}, std::make_unique<TabbedAssetCommands<FakeAssets>>(tilesets, "Tileset", [] {}));
    CHECK(std::string(table.active(Tilesets).kind()) == "Tileset");
  }

  void revert_discards_the_file_chosen_when_the_user_asked() {
    FakeAssets sprites;
    sprites.active = "assets/hero.sprite.json";
    auto table = make_table();
    table.add({Sprites}, std::make_unique<TabbedAssetCommands<FakeAssets>>(sprites, "Sprite", [] {}));
    auto revert = table.active(Sprites).revert();
    // The confirmation is open while another tab becomes active.
    sprites.active = "assets/enemy.sprite.json";
    revert();
    CHECK((sprites.log == std::vector<std::string>{"revert assets/hero.sprite.json"}));
  }

  void save_all_saves_only_unsaved_documents_in_registration_order() {
    FakeAssets sprites, tilesets;
    std::vector<std::string> order;
    int maps_reloaded = 0;
    auto table = make_table();
    table.add({Sprites}, std::make_unique<TabbedAssetCommands<FakeAssets>>(sprites, "Sprite", [] {}, [&] { order.push_back("sprites"); }));
    table.add({Tilesets}, std::make_unique<TabbedAssetCommands<FakeAssets>>(tilesets, "Tileset", [] {}, [&] {
      order.push_back("tilesets");
      ++maps_reloaded;
    }));
    CHECK(!table.unsaved());
    table.save_all();
    CHECK(sprites.log.empty() && tilesets.log.empty() && maps_reloaded == 0);

    sprites.any_unsaved = tilesets.any_unsaved = true;
    CHECK(table.unsaved());
    table.save_all();
    CHECK((sprites.log == std::vector<std::string>{"save all"}));
    CHECK((tilesets.log == std::vector<std::string>{"save all"}));
    CHECK((order == std::vector<std::string>{"sprites", "tilesets"}));
    CHECK(maps_reloaded == 1);
  }

  void a_start_waits_for_every_save() {
    FakeAssets sprites, tilesets;
    sprites.any_unsaved = tilesets.any_unsaved = true;
    auto table = make_table();
    table.add({Sprites}, std::make_unique<TabbedAssetCommands<FakeAssets>>(sprites, "Sprite", [] {}));
    table.add({Tilesets}, std::make_unique<TabbedAssetCommands<FakeAssets>>(tilesets, "Tileset", [] {}));
    bool saved_first = false;
    CHECK(table.save_then_run([&] { saved_first = !table.unsaved(); }).empty());
    CHECK(saved_first);
  }

  void a_failed_save_starts_nothing_and_names_the_file() {
    FakeAssets sprites, tilesets;
    sprites.active = "assets/hero.sprite.json";
    sprites.error = "Sprite descriptor changed on disk.";
    sprites.any_unsaved = tilesets.any_unsaved = true;
    bool started = false, shown = false;
    auto table = make_table();
    table.add({Sprites}, std::make_unique<TabbedAssetCommands<FakeAssets>>(sprites, "Sprite", [&] { shown = true; }));
    table.add({Tilesets}, std::make_unique<TabbedAssetCommands<FakeAssets>>(tilesets, "Tileset", [] {}));
    const auto problems = table.save_then_run([&] { started = true; });
    CHECK(!started);
    CHECK(problems.size() == 1 && problems[0].path == sprites.active && problems[0].message == sprites.error);
    // The other file is saved all the same.
    CHECK((tilesets.log == std::vector<std::string>{"save all"}));
    problems[0].show();
    CHECK(shown && sprites.log.back() == "open assets/hero.sprite.json");
  }

  void a_safety_copy_goes_back_to_its_kind_of_document() {
    FakeAssets sprites, tilesets;
    tilesets.active = "assets/grass.tileset.json";
    tilesets.any_unsaved = true;
    auto table = make_table();
    table.add({Sprites}, std::make_unique<TabbedAssetCommands<FakeAssets>>(sprites, "Sprite", [] {}));
    table.add({Tilesets}, std::make_unique<TabbedAssetCommands<FakeAssets>>(tilesets, "Tileset", [] {}));
    std::vector<editor::UnsavedFile> files;
    table.unsaved_files(files);
    CHECK(files.size() == 1 && files[0].kind == "Tileset" && files[0].path == tilesets.active);
    const editor::SafetyContent content{{editor::SafetyFile{tilesets.active, {}, "work"}}, {}};
    CHECK(table.restore_copy("Tileset", tilesets.active, content) && !table.restore_copy("Mesh", tilesets.active, content));
    CHECK(sprites.log.empty() && tilesets.log == std::vector<std::string>{"restore assets/grass.tileset.json work"});
  }

  void menu_labels_name_the_file() {
    CHECK(editor::file_label("Save Sprite", "assets/sprite/hero.sprite.json") == "Save Sprite (hero.sprite.json)");
    CHECK(editor::file_label("Undo Scene Edit", "") == "Undo Scene Edit");
  }
}

int main() {
  the_edited_panel_dispatches_to_its_registered_document();
  a_panel_without_a_document_disables_every_command();
  each_panel_registers_one_document_type();
  revert_discards_the_file_chosen_when_the_user_asked();
  save_all_saves_only_unsaved_documents_in_registration_order();
  a_start_waits_for_every_save();
  a_failed_save_starts_nothing_and_names_the_file();
  a_safety_copy_goes_back_to_its_kind_of_document();
  menu_labels_name_the_file();
  std::puts("Document command tests passed");
  return EXIT_SUCCESS;
}
