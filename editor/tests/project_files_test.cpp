#include "../project_file_publication.hpp"
#include "../project_paths.hpp"
#include "check.hpp"

#include <fstream>
#include <iterator>

namespace {
  namespace fs = std::filesystem;
  using editor::test::TemporaryFolder;
  using editor::test::throws;

  void write(const fs::path &path, const std::string &text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
  }
  std::string read(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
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

#ifdef _WIN32
  void a_refused_save_says_what_to_do() {
    TemporaryFolder folder;
    const auto file = folder.root / "level.scene";
    write(file, "loaded");
    const auto message = [&] {
      try { editor::publish_file(file, "editor", [] { return true; }, "changed"); }
      catch(const std::runtime_error &error) { return std::string(error.what()); }
      return std::string();
    };
    editor::test::set_read_only(file, true);
    CHECK(message() == "level.scene is read-only, so it was not saved. Allow changes to the file in its properties, then save again.");
    editor::test::set_read_only(file, false);
    {
      // Another program has the file open.
      std::ifstream other(file);
      CHECK(other && message() == "level.scene was not saved. Close it in other programs, check that you may change files in its folder, then save again.");
    }
    CHECK(read(file) == "loaded" && !fs::exists(folder.root / "level.scene.editor-save"));
    CHECK(message().empty() && read(file) == "editor");
  }
#endif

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
#ifdef _WIN32
  a_refused_save_says_what_to_do();
#endif
  new_files_never_replace_existing_ones();
  path_rule_rejects_escapes_and_ambiguous_names();
  resolver_stays_inside_the_project();
  std::puts("Project file publication and path tests passed");
  return EXIT_SUCCESS;
}
