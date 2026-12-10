#include "../project_file_publication.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

int main() {
  namespace fs = std::filesystem;
  const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto root = fs::temp_directory_path() / ("32blit-asset-path-" + std::to_string(id));
  fs::create_directories(root / "scenes");
  struct Cleanup {
    fs::path root;
    ~Cleanup() { std::error_code error; fs::remove_all(root, error); }
  } cleanup{root};

  const auto first = editor::suggested_project_file_path(root, "scenes", "main", ".scene");
  if(first.generic_u8string() != "scenes/main.scene") return 1;
  std::ofstream(root / first) << "scene 1 main\n";
  const auto second = editor::suggested_project_file_path(root, "scenes", "main", ".scene");
  if(second.generic_u8string() != "scenes/main-2.scene") return 2;

  const auto reserved = editor::suggested_project_file_path(root, "scenes", "main", ".scene",
      [](const fs::path &path) { return path.filename() == "main-2.scene"; });
  if(reserved.generic_u8string() != "scenes/main-3.scene") return 3;

  const auto folder_not_created_yet = editor::suggested_project_file_path(root, "assets/ui", "menu", ".ui.json");
  if(folder_not_created_yet.generic_u8string() != "assets/ui/menu.ui.json") return 4;
  if(editor::project_file_input_name(folder_not_created_yet, ".ui.json") != "assets/ui/menu") return 5;
  if(editor::project_file_with_suffix("assets/ui/menu", ".ui.json").generic_u8string() != "assets/ui/menu.ui.json") return 6;
  return 0;
}
