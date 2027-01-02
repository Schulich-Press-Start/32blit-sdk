#pragma once
#ifndef __EMSCRIPTEN__
#include "build_state.hpp"
#include "process.hpp"
#endif
#include "../libs/world/render_profile.hpp"
#include "../libs/world/render_settings.hpp"
#include <filesystem>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {
  /// @brief Most collision categories a project can name: one per BoxCollider2D::mask bit.
  constexpr size_t max_collision_categories = 32;

  /// @brief Checks collision category names before they are saved.
  /// @param names Names in category order; index n names category n.
  /// @return A message describing the first problem (too many, empty or duplicate names); empty when they can be saved.
  std::string collision_categories_error(const std::vector<std::string> &names);

  /// @brief Whether a project builds a game with 3D scenes.
  enum class Scenes3D {
    /// The project's own CMakeLists.txt decides, or the project builds no game, so the editor cannot change it.
    Fixed,
    /// A 2D game: it cannot load scenes with 3D components.
    Off,
    /// A 3D game.
    On
  };

  /// @brief The open project: its blit-project.json settings, and the one build or game process it runs at a time.
  class Project {
  public:
    /// @brief Opens the project in a folder, or no project.
    /// @param directory Project root holding blit-project.json; null for no project.
    /// @throws std::runtime_error When the manifest is missing, malformed or names a missing startup scene.
    explicit Project(const char *directory);
    /// @brief Reports whether a project is open.
    /// @return True after a successful open.
    bool loaded() const { return !root_.empty(); }
#ifndef __EMSCRIPTEN__
    /// @brief Reports whether the manifest names a build target for this platform.
    /// @return True when Build and Dev are available.
    bool build_configured() const { return !target_.empty(); }
    /// @brief Reports whether Preview can be offered.
    /// @return True when a runtime profile or a generic player is configured.
    bool has_scene_preview() const { return preview_configured_ && (render_profile_.selected() || !preview_exe_.empty()); }
    /// @brief Project-relative path of the generic player used by Preview.
    /// @return The path; empty when none is configured.
    const std::string &scene_preview_executable() const { return preview_exe_; }
    /// @brief What is missing before Preview can run, such as an uninstalled runtime profile.
    /// @return A message for the user; empty when nothing is missing.
    const std::string &scene_preview_prerequisite() const { return preview_error_; }
    /// @brief Reports whether the manifest names a packaged game executable.
    /// @return True when Play is available without building.
    bool has_packaged_game() const { return !play_exe_.empty(); }
    /// @brief Reports whether a configure, build, game or Dev process is running.
    /// @return True while a process is owned.
    bool active() const { return process_.active(); }
    /// @brief Reports whether a game is running: playing, or Dev once its bridge reported "Connected:".
    /// @return True while the game can be inspected.
    bool running() const;
    /// @brief Reports whether the running process is Preview.
    /// @return True while the generic player runs a saved scene.
    bool scene_preview_running() const;
    /// @brief What start() runs.
    enum class Launch {
      /// The generic player on a saved scene, without project C++.
      ScenePreview,
      /// The configured packaged game executable.
      PackagedGame,
      /// Configure and build what changed since the last successful build, then play.
      Build,
      /// The SDK's `blit dev`: build, run and rebuild on save, connected to the bridge.
      Dev
    };
    /// @brief Chooses what Launch::Dev runs. Set it before start().
    /// @param sdk_root SDK folder holding tools/blit-tools/blit_tools.py.
    /// @param python Python program to run it with, such as `python`.
    void set_host_tools(std::filesystem::path sdk_root, std::string python) {
      host_sdk_ = std::move(sdk_root);
      host_python_ = std::move(python);
    }
    /// @brief Starts a process unless one is already active. Failures are reported through status(), not thrown.
    /// @param mode What to run.
    /// @param address Bridge address passed to the game.
    /// @param scene Saved scene for ScenePreview; empty means the startup scene.
    void start(Launch mode, const std::string &address, std::string_view scene = {});
    /// @brief Restarts a running Preview on the same scene, so it picks up saved changes.
    void restart_scene_preview();
    /// @brief Scene of the current or last Preview.
    /// @return Project-relative path; empty for other launches.
    const std::string &preview_scene() const { return preview_scene_; }
    /// @brief Runs CMake configure again, when a build is configured and nothing is running.
    void reconfigure();
    /// @brief Stops the current process and everything it started.
    void stop();
    /// @brief Collects process output and advances configure -> copy data -> build -> play. Call once per frame.
    void tick();
    /// @brief Draws the Build / Game Log, coloured by log_level().
    void draw_log();
    /// @brief Counts changes to the log, so new output can be noticed without comparing text.
    /// @return A number that changes whenever the log does.
    std::uint64_t log_revision() const { return log_revision_; }
#endif
    /// @brief One-line state for the status bar, including the last error.
    /// @return The status text.
    const std::string &status() const { return status_; }
    /// @brief Reports whether the last start ended in an error, such as a failed build or a crashed game.
    /// @return True until the next start() or reconfigure().
    bool failed() const { return failed_; }
    /// @brief Takes, once, that a start just failed, so the editor can show the log.
    /// @return True on the first call after a failure.
    bool take_failure() { return std::exchange(failure_pending_, false); }
    /// @brief Project name: the root folder's name.
    /// @return The name.
    const std::string &name() const { return name_; }
    /// @brief Canonical project root.
    /// @return The root; empty when no project is open.
    const std::filesystem::path &root() const { return root_; }
    /// @brief Startup scene from the manifest.
    /// @return Project-relative path.
    const std::string &scene() const { return scene_; }
    /// @brief Component registry file from the manifest, used for scene metadata.
    /// @return Project-relative path; empty when none is set.
    const std::string &registry() const { return registry_; }
    /// @brief Collision category labels from the manifest, in bit order.
    /// @return Up to 32 labels. Updated in place by set_collision_categories().
    const std::vector<std::string> &collision_categories() const { return collision_categories_; }
    /// @brief Saves collision category names as the manifest's collision_categories, keeping its encoding and every
    /// other setting. An empty list removes the key. Colliders store category numbers, so renaming or reordering
    /// changes the names they show, not their numbers.
    /// @param names Names in category order, valid for collision_categories_error().
    /// @throws std::runtime_error When no project is open, a name is invalid, or the manifest's categories changed on disk.
    void set_collision_categories(const std::vector<std::string> &names);
    /// @brief Saves another startup scene into the manifest. The next start uses it.
    /// @param scene Project-relative .scene file.
    /// @throws std::runtime_error When no project is open, the scene is not a file of the project, or the manifest
    /// changed on disk.
    void set_startup_scene(const std::string &scene);
#ifndef __EMSCRIPTEN__
    /// @brief Whether Run builds the game with 3D scenes: the manifest's scene3d, else what CMake chose for a project
    /// made before that setting existed.
    /// @return The current choice.
    Scenes3D scenes_3d() const { return scenes_3d_; }
    /// @brief Saves whether the game has 3D scenes as the manifest's scene3d. The next Run configures it. Turning 3D on
    /// also selects a 320x240 3D resolution when the project has none, the size a 2D game has.
    /// @param enabled True for a 3D game.
    /// @throws std::runtime_error When no project is open or the manifest changed on disk.
    void set_scenes_3d(bool enabled);
#endif
    /// @brief The 3D resolution profile for game and preview builds.
    /// @return The saved profile.
    sdk::RenderProfile3D render_profile3d() const { return render_profile_; }
    /// @brief The project's rendering settings.
    /// @return The saved settings.
    sdk::RenderSettings render_settings() const { return render_settings_; }
    /// @brief Saves a new 3D resolution profile into the manifest. The next build reconfigures.
    ///
    /// Call only after saving or discarding authoring edits and stopping external processes.
    /// @param profile New profile.
    /// @throws std::runtime_error When no project is open, a process is running, or the manifest changed on disk.
    void set_render_profile3d(sdk::RenderProfile3D profile);
    /// @brief Saves new rendering settings into the manifest, keeping its encoding and every other setting.
    /// @param settings New settings.
    /// @throws std::runtime_error When no project is open, a process is running, or the manifest changed on disk.
    void set_render_settings(sdk::RenderSettings settings);
  private:
    void load_configuration(const nlohmann::json &config);
    // The settings to save; null for the ones that stay as they are.
    struct Changes {
      const sdk::RenderProfile3D *profile = nullptr;
      const sdk::RenderSettings *settings = nullptr;
      const std::vector<std::string> *categories = nullptr;
      const std::string *scene = nullptr;
      const bool *scenes_3d = nullptr;
    };
    void save_configuration(const Changes &changes);
    std::filesystem::path root_;
    std::string name_, scene_, registry_, status_;
    std::vector<std::string> collision_categories_;
    sdk::RenderProfile3D render_profile_;
    sdk::RenderSettings render_settings_;
    Scenes3D scenes_3d_ = Scenes3D::Fixed;
    // The platform settings name a generic player, even one that is not usable.
    bool preview_configured_ = false;
#ifndef __EMSCRIPTEN__
    enum class Phase { Idle, Configure, Stage, Build, Play, Dev };
    void plan_build();
    void configure();
    void build_or_watch();
    void watch();
    void build();
    void launch_play(const std::string &exe, const char *status);
    void add_panel(std::vector<std::string> &args) const;
    Process process_;
    Phase phase_ = Phase::Idle;
    Launch mode_ = Launch::Build;
    std::optional<BuildState> build_state_;
    BuildPlan plan_;
    BuildProgress progress_;
    std::string preset_, build_, exe_, play_exe_, preview_exe_, target_, address_, log_, preview_scene_;
    std::string preview_error_, host_python_;
    std::filesystem::path host_sdk_;
    std::vector<std::string> scene_watch_;
    bool ready_ = false;
    bool configure_only_ = false;
    // Start offset of each log line, rebuilt only when log_ changes, so drawing touches visible lines only.
    std::vector<std::uint32_t> log_lines_;
    // First error line and number of errors, from the same index; the log scrolls to the first one after a failure.
    std::size_t first_error_ = 0, error_count_ = 0;
    bool scroll_to_error_ = false, failed_ = false, failure_pending_ = false;
    void begin_log();
    void fail(std::string message);
    std::uint64_t log_revision_ = 0, indexed_revision_ = ~std::uint64_t(0);
#endif
  };
}
