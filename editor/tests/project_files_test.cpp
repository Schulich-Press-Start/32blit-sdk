#include "../project_file_publication.hpp"
#include "../project_paths.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace {
  namespace fs = std::filesystem;
  [[noreturn]] void fail(const char *expression, int line) {
    std::fprintf(stderr, "project_files_test.cpp:%d: %s\n", line, expression);
    std::exit(EXIT_FAILURE);
  }
  #define CHECK(x) do { if(!(x)) fail(#x, __LINE__); } while(false)

  struct TemporaryFolder {
    fs::path root = fs::temp_directory_path() /
      ("blit-editor-files-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TemporaryFolder() { CHECK(fs::create_directory(root)); root = fs::canonical(root); }
    ~TemporaryFolder() { std::error_code error; fs::remove_all(root, error); }
  };

  void write(const fs::path &path, const std::string &text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
  }
  std::string read(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }
  bool throws(const std::function<void()> &action) {
    try { action(); } catch(const std::exception &) { return true; }
    return false;
  }

  void publish_refuses_a_file_changed_on_disk() {
    TemporaryFolder folder;
    const auto file = folder.root / "level.scene";
    write(file, "loaded");
    const std::string loaded = read(file);
    // Another program edits the file after the editor loaded it.
    write(file, "edited elsewhere");
    CHECK(throws([&] { editor::publish_file(file, "editor", [&] { return read(file) == loaded; }, "changed"); }));
    CHECK(read(file) == "edited elsewhere");
    CHECK(!fs::exists(folder.root / "level.scene.editor-save"));

    editor::publish_file(file, "editor", [] { return true; }, "changed");
    CHECK(read(file) == "editor");
    CHECK(!fs::exists(folder.root / "level.scene.editor-save"));
  }

  void publish_keeps_a_leftover_staging_folder_and_the_file() {
    TemporaryFolder folder;
    const auto file = folder.root / "level.scene";
    write(file, "loaded");
    CHECK(fs::create_directory(folder.root / "level.scene.editor-save"));
    CHECK(throws([&] { editor::publish_file(file, "editor", [] { return true; }, "changed"); }));
    CHECK(read(file) == "loaded");
  }

  void new_files_never_replace_existing_ones() {
    TemporaryFolder folder;
    const auto file = folder.root / "cues.audio.json";
    editor::write_new_file(file, "{}\n", 3);
    CHECK(throws([&] { editor::write_new_file(file, "x", 1); }));
    CHECK(read(file) == "{}\n");
  }

  void path_rule_rejects_escapes_and_ambiguous_names() {
    for(const char *path : {"C:x", "/abs", "a/../b", "./a", "a//b", "a\\b", "", "a/"})
      CHECK(!editor::valid_relative_path(path));
#ifdef _WIN32
    // Windows strips a trailing dot or space, so "dir./x" would alias "dir/x".
    CHECK(!editor::valid_relative_path("dir./x"));
    CHECK(!editor::valid_relative_path("dir /x"));
#endif
    CHECK(editor::valid_relative_path("assets/sprite/player.sprite.json"));
    CHECK(throws([] { editor::checked_relative_path("a/../b"); }));
  }

  void resolver_stays_inside_the_project() {
    TemporaryFolder folder;
    write(folder.root / "inside.txt", "x");
    CHECK(editor::resolve_project_file(folder.root, "inside.txt", true) == folder.root / "inside.txt");
    CHECK(editor::resolve_project_file(folder.root, "missing.txt", true).empty());
    CHECK(editor::resolve_project_file(folder.root, "missing.txt", false) == folder.root / "missing.txt");
    CHECK(editor::resolve_project_file(folder.root, "../outside.txt", false).empty());
    CHECK(fs::create_directory(folder.root / "folder"));
    CHECK(editor::resolve_project_file(folder.root, "folder", false).empty());
  }
}

int main() {
  publish_refuses_a_file_changed_on_disk();
  publish_keeps_a_leftover_staging_folder_and_the_file();
  new_files_never_replace_existing_ones();
  path_rule_rejects_escapes_and_ambiguous_names();
  resolver_stays_inside_the_project();
  std::puts("Project file publication and path tests passed");
  return EXIT_SUCCESS;
}
