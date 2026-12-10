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
}

int main() {
  suggestions_skip_existing_and_reserved_names();
  suggestion_in_a_missing_folder_round_trips_through_the_name_field();
  suggestions_reject_escapes_and_separators_in_the_stem();
  a_typed_name_with_another_extension_is_rejected();
  std::puts("Asset path suggestion tests passed");
  return EXIT_SUCCESS;
}
