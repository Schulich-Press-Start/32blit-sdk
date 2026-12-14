#include "../asset_path_ui.hpp"
#include "../project_file_publication.hpp"
#include "check.hpp"

#include <fstream>

namespace {
  namespace fs = std::filesystem;
  using editor::test::TemporaryFolder;
  using editor::test::throws;

  void suggestions_skip_existing_and_reserved_names() {
    TemporaryFolder folder("blit-asset-path");
    fs::create_directories(folder.root / "scenes");
    const auto first = editor::suggested_project_file_path(folder.root, "scenes", "main", ".scene");
    CHECK(first.generic_u8string() == "scenes/main.scene");
    std::ofstream(folder.root / first) << "scene 1 main\n";
    CHECK(editor::suggested_project_file_path(folder.root, "scenes", "main", ".scene").generic_u8string() == "scenes/main-2.scene");
    const auto reserved = editor::suggested_project_file_path(folder.root, "scenes", "main", ".scene",
        [](const fs::path &path) { return path.filename() == "main-2.scene"; });
    CHECK(reserved.generic_u8string() == "scenes/main-3.scene");
  }

  void suggestion_in_a_missing_folder_round_trips_through_the_name_field() {
    TemporaryFolder folder("blit-asset-path");
    const auto path = editor::suggested_project_file_path(folder.root, "assets/ui", "menu", ".ui.json");
    CHECK(path.generic_u8string() == "assets/ui/menu.ui.json");
    CHECK(editor::project_file_input_name(path, ".ui.json") == "assets/ui/menu");
    CHECK(editor::project_file_with_suffix("assets/ui/menu", ".ui.json").generic_u8string() == "assets/ui/menu.ui.json");
  }

  void suggestions_reject_escapes_and_separators_in_the_stem() {
    TemporaryFolder folder("blit-asset-path");
    CHECK(throws<std::runtime_error>([&] { editor::suggested_project_file_path(folder.root, "../outside", "main", ".scene"); }));
    CHECK(throws<std::runtime_error>([&] { editor::suggested_project_file_path(folder.root, "scenes", "a/b", ".scene"); }));
    CHECK(throws<std::runtime_error>([&] { editor::suggested_project_file_path(folder.root, "scenes", "a\\b", ".scene"); }));
  }

  void a_typed_name_with_another_extension_is_rejected() {
    CHECK(throws<std::runtime_error>([] { editor::project_file_with_suffix("a.png", ".ui.json"); }));
    CHECK(throws<std::runtime_error>([] { editor::project_file_with_suffix("", ".ui.json"); }));
  }

  // Import Tiled map: the Name and path boxes pick an existing source; a name without an extension gets the suffix.
  void an_import_dialog_names_an_existing_project_file() {
    TemporaryFolder folder("blit-asset-path");
    fs::create_directories(folder.root / "maps");
    std::ofstream(folder.root / "maps/level.tmx") << "<map/>";
    std::ofstream(folder.root / "maps/town.tmj") << "{}";
    editor::NewFileDialog dialog("Import", "maps", "level", ".tmj", "Convert", editor::NewFileDialog::Target::ExistingFile);
    dialog.request(folder.root);
    CHECK(dialog.path == "maps/");
    std::string relative;
    dialog.path = "maps/level.tmx";
    CHECK(dialog.destination(folder.root, relative) == fs::canonical(folder.root / "maps/level.tmx"));
    CHECK(relative == "maps/level.tmx");
    dialog.path = "maps/town";
    CHECK(dialog.destination(folder.root, relative) == fs::canonical(folder.root / "maps/town.tmj"));
    CHECK(relative == "maps/town.tmj");
    dialog.path = "maps/level";
    CHECK(throws<std::runtime_error>([&] { dialog.destination(folder.root, relative); }));
    dialog.path = "../level.tmx";
    CHECK(throws<std::runtime_error>([&] { dialog.destination(folder.root, relative); }));
    // Reopening keeps the last source.
    dialog.path = "maps/town.tmj";
    dialog.request(folder.root);
    CHECK(dialog.path == "maps/town.tmj");
  }

  // New Project: Path is a folder anywhere on disk and Name the new folder, suggested free.
  void a_new_folder_dialog_suggests_and_checks_a_free_folder() {
    TemporaryFolder folder("blit-asset-path");
    fs::create_directories(folder.root / "my-game");
    editor::NewFileDialog dialog("New Project", "", "my-game", "", "Create", editor::NewFileDialog::Target::NewFolder);
    dialog.request(folder.root);
    CHECK(fs::u8path(dialog.path) == folder.root / "my-game-2");
    std::string name;
    CHECK(dialog.destination(fs::path(), name) == folder.root / "my-game-2");
    CHECK(name == "my-game-2");
    dialog.path = (folder.root / "my-game").generic_u8string();
    CHECK(throws<std::runtime_error>([&] { dialog.destination(fs::path(), name); }));
    dialog.path = (folder.root / "missing/game").generic_u8string();
    CHECK(throws<std::runtime_error>([&] { dialog.destination(fs::path(), name); }));
    dialog.path = "relative/game";
    CHECK(throws<std::runtime_error>([&] { dialog.destination(fs::path(), name); }));
    dialog.request(fs::path());
    CHECK(dialog.path.empty());
  }
}

int main() {
  suggestions_skip_existing_and_reserved_names();
  suggestion_in_a_missing_folder_round_trips_through_the_name_field();
  suggestions_reject_escapes_and_separators_in_the_stem();
  a_typed_name_with_another_extension_is_rejected();
  an_import_dialog_names_an_existing_project_file();
  a_new_folder_dialog_suggests_and_checks_a_free_folder();
  std::puts("Asset path suggestion tests passed");
  return EXIT_SUCCESS;
}
