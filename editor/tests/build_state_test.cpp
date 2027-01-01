#include "../build_state.hpp"
#include "check.hpp"

#include <fstream>
#include <initializer_list>

namespace {
  namespace fs = std::filesystem;
  using editor::BuildPlan;
  using editor::BuildProgress;
  using editor::BuildState;

  // A project with an SDK beside it and the files MSBuild leaves behind: one library, and the game that links it.
  struct BuiltProject : editor::test::TemporaryFolder {
    fs::path project = root / "project", build = project / "build-windows", sdk = root / "sdk";
    BuildState state{project, "build-windows", "game", "build-windows/Debug/game.exe", "windows"};

    BuiltProject() : TemporaryFolder("blit-build-state") {
      for(const auto &file : {project / "CMakePresets.json", project / "game.cpp", project / "game.hpp",
                              project / "scenes/main.scene", sdk / "engine.cpp", sdk / "engine.hpp", build / "CMakeCache.txt",
                              build / "engine/Debug/engine.lib", build / "game.dir/Debug/game.obj", build / "Debug/game.exe",
                              build / "Debug/data/.blit-scene-files", build / "blit-stage-game-Debug.cmake"}) write(file, "first");
      log(build / "engine/engine.dir/Debug/engine.tlog/CL.read.1.tlog",
          {"^" + text(sdk / "engine.cpp"), text(sdk / "engine.hpp"), text(root / "never-existed.tmp")});
      log(build / "game.dir/Debug/game.tlog/Microsoft.Build.CPPTasks.CL.read.1.tlog",
          {"^" + text(project / "game.cpp"), text(project / "game.hpp"), text(sdk / "engine.hpp")});
      log(build / "game.dir/Debug/game.tlog/link.read.1.tlog",
          {"^" + text(build / "game.dir/Debug/game.obj"), text(build / "engine/Debug/engine.lib")});
      CHECK(state.plan().configure);
      state.configured();
      CHECK(!state.plan().configure);
      state.built(BuildPlan::Build::All);
    }

    static std::string text(const fs::path &path) { return path.u8string(); }

    static void write(const fs::path &path, const std::string &contents) {
      fs::create_directories(path.parent_path());
      std::ofstream(path, std::ios::binary) << contents;
      // Files saved while a build runs count as changed, so date these before it.
      fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::seconds(10));
    }

    // The compiler's logs are UTF-16 with a byte-order mark.
    static void log(const fs::path &path, std::initializer_list<std::string> lines) {
      std::string bytes = "\xff\xfe";
      for(const auto &line : lines)
        for(const char16_t unit : fs::u8path(line + "\r\n").u16string()) {
          bytes += static_cast<char>(unit & 0xff);
          bytes += static_cast<char>(unit >> 8);
        }
      write(path, bytes);
    }

    void expect(BuildPlan::Build build, bool stage = false, bool configure = false) {
      const auto plan = state.plan();
      CHECK(plan.build == build);
      CHECK(plan.stage == stage);
      CHECK(plan.configure == configure);
    }
  };

  void unchanged_project_skips_configure_and_build() {
    BuiltProject files;
    files.expect(BuildPlan::Build::None);
    // The record is on disk, so a reopened editor knows it too.
    CHECK(BuildState(files.project, "build-windows", "game", "build-windows/Debug/game.exe", "windows").plan().build == BuildPlan::Build::None);
  }

  void changed_data_is_copied_without_building() {
    BuiltProject files;
    files.write(files.project / "scenes/main.scene", "changed scene");
    files.expect(BuildPlan::Build::None, true);
    files.state.built(BuildPlan::Build::None);
    files.expect(BuildPlan::Build::None);
    files.write(files.project / "scenes/added.scene", "new");
    files.expect(BuildPlan::Build::None, true);
  }

  void changed_game_code_builds_only_the_game() {
    BuiltProject files;
    files.write(files.project / "game.cpp", "changed source");
    files.expect(BuildPlan::Build::GameOnly);
    CHECK(files.state.sources_to_compile(BuildPlan::Build::GameOnly) == 1);
    files.state.built(BuildPlan::Build::GameOnly);
    files.expect(BuildPlan::Build::None);
    files.write(files.project / "game.hpp", "changed header");
    files.expect(BuildPlan::Build::GameOnly);
    CHECK(files.state.sources_to_compile(BuildPlan::Build::GameOnly) == 1);
  }

  void changed_sdk_builds_everything() {
    BuiltProject files;
    files.write(files.sdk / "engine.hpp", "changed header");
    files.expect(BuildPlan::Build::All);
    CHECK(files.state.sources_to_compile(BuildPlan::Build::All) == 2);
    files.state.built(BuildPlan::Build::All);
    files.write(files.sdk / "engine.cpp", "changed source");
    files.expect(BuildPlan::Build::All);
    CHECK(files.state.sources_to_compile(BuildPlan::Build::All) == 1);
  }

  void missing_outputs_are_built_again() {
    BuiltProject files;
    fs::remove(files.build / "Debug/game.exe");
    files.expect(BuildPlan::Build::GameOnly);
    // Only the game reads the library, but another target has to make it.
    fs::remove(files.build / "engine/Debug/engine.lib");
    files.expect(BuildPlan::Build::All);
  }

  void file_saved_during_the_build_is_built_next_time() {
    BuiltProject files;
    files.write(files.project / "game.cpp", "changed source");
    files.expect(BuildPlan::Build::GameOnly);
    std::ofstream(files.project / "game.cpp", std::ios::binary) << "saved while the compiler ran";
    fs::last_write_time(files.project / "game.cpp", fs::file_time_type::clock::now() + std::chrono::seconds(1));
    files.state.built(BuildPlan::Build::GameOnly);
    files.expect(BuildPlan::Build::GameOnly);
  }

  // blit_component_metadata() writes registry.json into the project, and another target reads it.
  void file_written_by_the_build_is_not_a_change() {
    BuiltProject files;
    const auto registry = files.project / "registry.json";
    files.write(files.sdk / "engine.cpp", "changed source");
    files.expect(BuildPlan::Build::All);
    files.write(registry, "generated");
    fs::last_write_time(registry, fs::file_time_type::clock::now() + std::chrono::seconds(1));
    const auto logs = files.build / "x64/Debug/registry/registry.tlog";
    files.log(logs / "CustomBuild.write.1.tlog", {"^" + files.text(files.build / "registry.rule"), files.text(registry)});
    files.log(logs / "CustomBuild.read.1.tlog", {"^" + files.text(files.build / "target.rule"), files.text(registry)});
    files.state.built(BuildPlan::Build::All);
    // The new file is data to copy, but nothing to build.
    files.expect(BuildPlan::Build::None, true);
  }

  void new_sources_and_presets_configure_again() {
    BuiltProject files;
    files.write(files.project / "enemy.cpp", "new");
    files.expect(BuildPlan::Build::All, false, true);
    fs::remove(files.project / "enemy.cpp");
    files.expect(BuildPlan::Build::None);
    files.write(files.project / "CMakePresets.json", "changed preset");
    files.expect(BuildPlan::Build::All, false, true);
    // Files that a preset includes are not followed, so CMake looks every time.
    files.write(files.project / "CMakePresets.json", "{\"include\": [\"shared.json\"]}");
    files.state.plan();
    files.state.configured();
    files.expect(BuildPlan::Build::All, false, true);
  }

  void projects_with_unknown_steps_are_built_in_full() {
    BuiltProject files;
    files.write(files.build / "game.vcxproj", "<PreBuildEvent><Command>generate</Command></PreBuildEvent>");
    files.expect(BuildPlan::Build::None);
    files.state.built(BuildPlan::Build::All);
    files.expect(BuildPlan::Build::All);
    // blit_scene_game() leaves the script out when the project has custom targets of its own.
    BuiltProject custom;
    fs::remove(custom.build / "blit-stage-game-Debug.cmake");
    custom.expect(BuildPlan::Build::All);
  }

  void first_build_counts_the_sources_of_referenced_projects() {
    BuiltProject files;
    fs::remove_all(files.build / "game.dir");
    fs::remove_all(files.build / "engine");
    files.write(files.build / "game.vcxproj", "<ClCompile Include=\"a.cpp\" /><ProjectReference Include=\"" +
                files.text(files.build / "engine.vcxproj") + "\">");
    files.write(files.build / "engine.vcxproj", "<ClCompile Include=\"b.cpp\" />\n<ClCompile Include=\"c.cpp\" />");
    files.state.plan();
    files.state.configured();
    files.state.plan();
    CHECK(files.state.sources_to_compile(BuildPlan::Build::All) == 3);
  }

  void progress_names_the_file_being_compiled() {
    BuildProgress progress;
    progress.begin(2);
    CHECK(progress.status() == "Building...");
    CHECK(!progress.feed("MSBuild version 18\r\n\r\n  engi"));
    CHECK(progress.feed("ne.cpp\r\n"));
    CHECK(progress.status() == "Compiling 1 of 2: engine.cpp");
    CHECK(!progress.feed("  engine.vcxproj -> C:\\build\\engine.lib\r\nC:\\game.cpp(3,1): error C2065: 'x' in game.cpp\r\n"));
    CHECK(progress.feed("  my game.cpp\r\n  engine.vcxproj -> C:\\build\\engine.lib\r\n"));
    CHECK(progress.status() == "Linking...");
    // More files than expected: the total was wrong, so it is not shown.
    progress.feed("  extra.cpp\n");
    CHECK(progress.status() == "Compiling extra.cpp");
    progress.feed("-- Configuring done (1.0s)\n");
    CHECK(progress.status() == "Configuring...");
  }

  void progress_reads_ninja_and_makefiles() {
    BuildProgress progress;
    progress.begin(0);
    progress.feed("[3/12] Building CXX object CMakeFiles/game.dir/game.cpp.o\n");
    CHECK(progress.status() == "Compiling 3 of 12: game.cpp");
    progress.feed("[ 45%] Building CXX object CMakeFiles/game.dir/game.cpp.o\n");
    CHECK(progress.status() == "Compiling 45%: game.cpp");
    progress.feed("[100%] Linking CXX executable game\n");
    CHECK(progress.status() == "Linking...");
  }
}

int main() {
  unchanged_project_skips_configure_and_build();
  changed_data_is_copied_without_building();
  changed_game_code_builds_only_the_game();
  changed_sdk_builds_everything();
  missing_outputs_are_built_again();
  file_saved_during_the_build_is_built_next_time();
  file_written_by_the_build_is_not_a_change();
  new_sources_and_presets_configure_again();
  projects_with_unknown_steps_are_built_in_full();
  first_build_counts_the_sources_of_referenced_projects();
  progress_names_the_file_being_compiled();
  progress_reads_ninja_and_makefiles();
  std::puts("Build planning and progress tests passed");
  return EXIT_SUCCESS;
}
