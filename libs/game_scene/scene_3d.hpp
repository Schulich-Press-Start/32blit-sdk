#pragma once

#include "scene.hpp"
#include "../three_d/three_d.hpp"
#include "../three_d/affine_3d.hpp"
#include "../three_d/physics_3d.hpp"

#include <memory>
#include <string_view>

namespace sdk {
  class ProjectAssets;
  struct Transform3D;
  class Scene3DSession;

  struct Scene3DConfig {
    // Shared session limits include every active, staged and retained view.
    Config3D renderer{512, 128, 1024, 16 * 1024 * 1024, {32, 39, 52}};
    uint16_t max_objects = 256;
    uint16_t max_draws = 512;
    uint16_t max_catch_up_steps = 25; // 250 ms; whole excess steps are explicitly dropped.
    PhysicsConfig3D physics{};
  };

  struct Scene3DStats {
    Stats3D session{};
    size_t cpu_resource_bytes = 0;
    uint32_t active_draws = 0;
    uint32_t last_update_steps = 0;
    uint64_t dropped_simulation_ms = 0;
    bool refresh_required = false;
  };

  enum class SceneBillboardKind3D : uint8_t { Sprite, Ui };
  struct ScenePick3D {
    Entity entity{};
    uint32_t document_index=scene_end;
    float distance=0;
    Vec3D point{};
    float u=0, v=0;
    bool ui=false;
  };
  struct Ui3DAction {
    Entity entity{};
    uint32_t document_index=scene_end;
    std::string_view id{};
    bool captured=false;
  };


  /// Shared local-pose sampling for runtime rendering and picking. Authoring
  /// views stay direct. A null clock passes time zero to the supplied sampler.
  struct SceneTransformSampler3D {
    const void *context = nullptr;
    uint32_t (*time)(const void *) noexcept = nullptr;
    bool (*sample)(const void *, Entity, uint32_t render_time, Transform3D &) noexcept = nullptr;
    bool (*enabled)(const void *) noexcept = nullptr;
  };
  /// No-HAL scene renderer. Shared sessions retain one renderer, while each view
  /// owns its selected instances and published scene independently.
  class Scene3D {
  public:
    Scene3D();
    explicit Scene3D(const Scene3DConfig &config);
    explicit Scene3D(std::shared_ptr<Scene3DSession> session);
    ~Scene3D();
    Scene3D(const Scene3D &) = delete;
    Scene3D &operator=(const Scene3D &) = delete;

    std::shared_ptr<Scene3DSession> session() const noexcept;
    const Scene3DConfig &config() const noexcept;
    /// `retained` may be an earlier retained_resources() from the same ProjectAssets
    /// generation: asset names it already resolved are reused without resolving
    /// their paths again, so travel to a preloaded scene is not filesystem-bound.
    /// Other names, and snapshots from another generation, use the normal lookups.
    bool prepare(const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &, bool require_camera = true,
                 const SceneDocument *catalogue = nullptr, std::shared_ptr<const void> retained = {});
    void finish(bool success, const SceneRuntime *runtime = nullptr) noexcept;
    bool render(blit::Surface &, Error3D &, const Camera3DValue *navigation_camera = nullptr);
    void set_render_transform_sampler(SceneTransformSampler3D) noexcept;
    /// Authoring-only transform preview; refuses runtime-bound worlds and performs no allocation/IO.
    bool preview_transform(uint32_t document_index, const Transform3DValue &, Error3D &) noexcept;
    /// Resolve prepared/runtime local hierarchy poses without allocation. Output stays unchanged on failure.
    /// Runtime render samplers also apply here; simulation components and physics are never changed.
    bool world_transform(uint32_t document_index, Affine3D &output) const noexcept;
    bool parent_transform(uint32_t document_index, Affine3D &output) const noexcept;
    Physics3D *physics() noexcept;
    PhysicsBody3D physics_body(Entity entity) const noexcept;
    /// Same geometry/alpha as rendering. Miss returns false/None without changing output.
    bool pick(const Camera3DValue &, float x, float y, uint16_t width, uint16_t height, ScenePick3D &, Error3D &) const noexcept;
    bool billboard_corners(uint32_t document_index, SceneBillboardKind3D, const Camera3DValue &, Vec3D *output) const noexcept;
    Ui3DAction pointer(const Camera3DValue &, float x, float y, uint16_t width, uint16_t height, bool down, Error3D &);
    Ui3DAction pointer(float x, float y, bool down, Error3D &);
    Ui3DAction navigate_ui(Entity, int dx, int dy, bool accept, Error3D &);
    void update(uint32_t simulation_time);
    void reset_clock(uint32_t simulation_time) noexcept;
    bool active() const noexcept;
    bool has_geometry() const noexcept;
    Scene3DStats stats() const noexcept;
    const SceneError &last_error() const noexcept;
    /// Immutable CPU ownership for cached travel/preload, never renderer handles.
    std::shared_ptr<const void> retained_resources() const noexcept;
    size_t retained_resource_bytes() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
  };
}
