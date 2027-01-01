#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace editor {
  /// @brief What Build & Run still has to do before it can start the game.
  struct BuildPlan {
    /// @brief How much of the build tree to hand to CMake.
    enum class Build {
      /// Nothing the compiler, linker or CMake read has changed.
      None,
      /// Only files that the game target itself reads have changed, so its libraries need no check.
      GameOnly,
      /// Anything else, including a build directory the editor has not built yet.
      All
    };
    /// @brief Run `cmake --preset` first.
    bool configure = true;
    /// @brief Copy changed project data beside the game. Build::All already does it.
    bool stage = false;
    /// @brief How much to build.
    Build build = Build::All;
  };

  /// @brief Decides how little a repeated Build & Run can do, by remembering what the last successful build read.
  ///
  /// MSBuild needs several seconds to find out that nothing changed, and a configure needs several more. Its tracking
  /// logs list every file each target read, so after a successful build the editor records their sizes and times and
  /// compares them on the next run. Anything it cannot vouch for falls back to a configure or a full build, where CMake
  /// and MSBuild decide. The record lives in the build directory and goes away with it.
  class BuildState {
  public:
    /// @brief Describes one project's build; nothing is read until plan().
    /// @param root Project root.
    /// @param build Project-relative build directory.
    /// @param target Game target.
    /// @param exe Project-relative game executable.
    /// @param preset Configure preset.
    BuildState(const std::filesystem::path &root, const std::string &build, std::string target, const std::string &exe,
               std::string preset);
    /// @brief Compares the project with the last successful configure and build, and remembers the comparison for
    /// built(). Call immediately before building.
    /// @return What is left to do; a configure and a full build when there is no usable record.
    BuildPlan plan();
    /// @brief Records a successful configure. The next build is a full one.
    void configured();
    /// @brief Records the files that a successful build started after plan() has read.
    /// @param build_step How much was built; None records only the copied project data.
    void built(BuildPlan::Build build_step);
    /// @brief Counts the C++ sources that a build of this plan is expected to compile, for progress display.
    /// @param build How much is built.
    /// @return The number of sources, or 0 when it is unknown.
    int sources_to_compile(BuildPlan::Build build) const;
    /// @brief Script that copies the project's data beside the game, written by blit_scene_game().
    /// @return Its path, which exists only when the SDK can vouch for partial builds of this project.
    std::filesystem::path stage_script() const;

  private:
    struct Input {
      std::int64_t time = 0;
      std::uint64_t size = 0;
      bool game_only = true;
    };
    void read();
    void write() const;
    std::uint64_t configure_key() const;
    std::uint64_t data_key() const;
    std::filesystem::path root_, build_, exe_;
    std::string target_, preset_;
    // Zero means "not recorded".
    std::uint64_t configured_ = 0, staged_ = 0, planned_configure_ = 0, planned_data_ = 0;
    std::int64_t started_ = 0;
    std::unordered_map<std::string, Input> inputs_;
    std::vector<std::string> changed_;
  };

  /// @brief Follows compiler and CMake output to say what a build is doing.
  ///
  /// Understands MSBuild (`  game.cpp`), Ninja (`[3/12] ...`) and Makefiles (`[ 45%] ...`).
  class BuildProgress {
  public:
    /// @brief Starts a new build.
    /// @param sources Sources expected to compile; 0 when unknown.
    void begin(int sources);
    /// @brief Reads the next piece of output, which may end anywhere.
    /// @param output Text in the order it was produced.
    /// @return True when status() changed.
    bool feed(std::string_view output);
    /// @brief Describes the current step, such as "Compiling 3 of 12: game.cpp".
    /// @return A status line.
    const std::string &status() const { return status_; }

  private:
    void line(std::string_view text);
    std::string status_, partial_;
    int expected_ = 0, compiled_ = 0;
  };
}
