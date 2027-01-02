#pragma once

#include "process.hpp"
#include "scene.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief One mesh or light of a scene, as the Bake Light window lists it.
  struct LightBakeItem {
    /// Entity key.
    std::string key;
    /// Why it cannot be baked, in words for the user; empty when it can.
    std::string reason;
  };

  /// @brief What a scene's sky makes of its directional light at the sky's time of day.
  struct LightBakeSky {
    /// Unit direction the light shines.
    std::array<float, 3> direction;
    /// Red, green and blue of the light, 0 to 255.
    std::array<int, 3> color;
    /// Multiplies the light's intensity.
    float strength;
    /// Multiplies the light's ambient level.
    float ambient;
  };

  /// @brief What of a scene can be baked into textures.
  struct LightBakePlan {
    /// Every entity with a mesh, in scene order.
    std::vector<LightBakeItem> meshes;
    /// Every enabled light, in scene order. One with a reason moves and has to stay a live light.
    std::vector<LightBakeItem> lights;
    /// Set when a Sky3D with drive_light replaces the directional light's own values, as it does while the game runs.
    std::optional<LightBakeSky> sky;
    /// What will look wrong after a bake, in words for the user; empty when nothing will.
    std::string warning;
  };

  /// @brief Lists the meshes and lights of a scene and says which can be baked.
  ///
  /// The checks follow tools/blit-tools/blit_light_bake.py, which repeats them and refuses what this misses, such as a
  /// mesh file with a skin.
  /// @param scene Scene being edited.
  /// @return The plan.
  LightBakePlan plan_light_bake(const sdk::SceneDocument &scene);

  /// @brief Choices for one bake.
  struct LightBakeOptions {
    /// Project-relative saved .scene.
    std::string scene;
    /// Keys of the entities to bake.
    std::vector<std::string> entities;
    /// Keys of the lights to leave out.
    std::vector<std::string> excluded_lights;
    /// The plan's sky.
    std::optional<LightBakeSky> sky;
    /// Baked texels per texel of the mesh's own texture, above 0.
    float detail = 1;
    /// Most texture memory the bake may use, in KiB.
    int budget_kib = 1024;
    /// Cast shadows between the baked meshes.
    bool shadows = false;
  };

  /// @brief The scene a bake writes: a copy beside the original, which is never changed.
  /// @param scene Project-relative .scene that is baked.
  /// @return Project-relative path ending in "_baked.scene".
  std::string baked_scene_path(const std::string &scene);

  /// @brief Arguments of `blit_tools.py` for a bake.
  /// @param options Choices.
  /// @param root Project root.
  /// @param dry_run True to only work out the texture memory.
  /// @return The arguments after the script's path.
  std::vector<std::string> light_bake_arguments(const LightBakeOptions &options, const std::filesystem::path &root, bool dry_run);

  /// @brief Runs the SDK's light baker (`blit_tools.py bake-lights`) as a background process.
  class LightBake {
  public:
    /// @brief What the last finished run produced.
    struct Result {
      /// False when the run failed; `message` then says why.
      bool ok = false;
      /// The run only estimated.
      bool dry_run = false;
      /// Texture memory line on success, or the error.
      std::string message;
      /// On a failure for size, a detail that fits; 0 when there is none.
      float fitting_detail = 0;
    };
    /// @brief Reports whether the baker is running.
    /// @return True until tick() sees it exit.
    bool active() const { return process_.active(); }
    /// @brief Starts a bake or an estimate, replacing a run in progress.
    /// @param options Choices.
    /// @param root Project root.
    /// @param sdk_root SDK folder holding tools/blit-tools/blit_tools.py.
    /// @param python Host Python executable.
    /// @param dry_run True to estimate without writing files.
    /// @throws std::runtime_error When the SDK folder is wrong or the process cannot start.
    void start(const LightBakeOptions &options, const std::filesystem::path &root, const std::filesystem::path &sdk_root,
               const std::string &python, bool dry_run);
    /// @brief Stops a run. Files are only written at the end, so a stopped bake changes nothing.
    void stop() { process_.stop(); }
    /// @brief Reads the baker's output. Call once per frame.
    /// @return The result on the call that sees it finish.
    std::optional<Result> tick();

  private:
    Process process_;
    std::string log_;
    bool dry_run_ = false;
  };

  /// @brief Reads the baker's output into a result.
  /// @param log Everything it printed.
  /// @param exit_code Its exit code.
  /// @param dry_run True when it only estimated.
  /// @return The result.
  LightBake::Result light_bake_result(std::string_view log, int exit_code, bool dry_run);
}
