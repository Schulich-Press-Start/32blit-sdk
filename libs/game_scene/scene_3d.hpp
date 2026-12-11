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
  BLIT3D_VARIANT_BEGIN
  class Scene3DSession;
  BLIT3D_VARIANT_END

  /// @brief Budgets for a Scene3D and the renderer session it creates.
  struct Scene3DConfig {
    /// @brief Renderer limits: meshes, textures, instances, resource bytes and clear colour.
    /// Shared session limits include every active, staged and retained view.
    Config3D renderer{512, 128, 1024, 16 * 1024 * 1024, {32, 39, 52}};
    /// @brief Most 3D objects one scene may hold.
    uint16_t max_objects = 256;
    /// @brief Most draws (meshes, ropes and billboards) one scene may submit.
    uint16_t max_draws = 512;
    /// @brief Most fixed physics steps one update may run; 25 is 250 ms. Whole excess steps are dropped.
    uint16_t max_catch_up_steps = 25;
    /// @brief Physics world settings.
    PhysicsConfig3D physics{};
  };

  /// @brief Resource and timing counters, for HUDs and budget tuning.
  struct Scene3DStats {
    /// @brief The shared renderer's counters.
    Stats3D session{};
    /// @brief CPU bytes held by the active scene's prepared assets.
    size_t cpu_resource_bytes = 0;
    /// @brief Draws the active scene submits.
    uint32_t active_draws = 0;
    /// @brief Fixed physics steps run by the last update().
    uint32_t last_update_steps = 0;
    /// @brief Simulation time skipped because updates exceeded max_catch_up_steps, in milliseconds.
    uint64_t dropped_simulation_ms = 0;
    /// @brief The renderer lost resources and the scene must be prepared again.
    bool refresh_required = false;
  };

  /// @brief Which billboard of an object billboard_corners describes.
  enum class SceneBillboardKind3D : uint8_t { Sprite, Ui };
  /// @brief The nearest object under a screen point, from Scene3D::pick.
  struct ScenePick3D {
    /// @brief The entity hit (invalid in authoring views).
    Entity entity{};
    /// @brief Index of the hit object in the scene document.
    uint32_t document_index=scene_end;
    /// @brief Distance from the camera along the ray, in world units.
    float distance=0;
    /// @brief World-space hit point.
    Vec3D point{};
    /// @brief Horizontal texture coordinate at the hit, 0 to 1; see v.
    float u=0, v=0;
    /// @brief true when a Ui3D panel was hit rather than geometry.
    bool ui=false;
  };
  /** @var ScenePick3D::v
      @brief Vertical texture coordinate at the hit, 0 to 1. */
  /// @brief What a world-space UI panel did with pointer or navigation input.
  struct Ui3DAction {
    /// @brief The panel's entity, or invalid when no panel was involved.
    Entity entity{};
    /// @brief Index of the panel's object in the scene document.
    uint32_t document_index=scene_end;
    /// @brief Activated button ID, or empty; valid until the next load.
    std::string_view id{};
    /// @brief The panel holds the pointer, so the game should ignore it.
    bool captured=false;
  };


  /// @brief Shared local-pose sampling for runtime rendering and picking. Authoring
  /// views stay direct. A null clock passes time zero to the supplied sampler.
  struct SceneTransformSampler3D {
    /// @brief Passed unchanged to every callback.
    const void *context = nullptr;
    /// @brief The render time to sample at.
    uint32_t (*time)(const void *) noexcept = nullptr;
    /// @brief Write an entity's local pose at render_time; false fails the render with InvalidTransform.
    bool (*sample)(const void *, Entity, uint32_t render_time, Transform3D &) noexcept = nullptr;
    /// @brief Whether sampling is on; null means always.
    bool (*enabled)(const void *) noexcept = nullptr;
  };
  BLIT3D_VARIANT_BEGIN
  /// @brief No-HAL scene renderer. Shared sessions retain one renderer, while each view
  /// owns its selected instances and published scene independently.
  class Scene3D {
  public:
    /// @brief A view with its own renderer session and default limits.
    Scene3D();
    /// @brief A view with its own renderer session.
    /// @param config Budgets for the session and the view.
    explicit Scene3D(const Scene3DConfig &config);
    /// @brief A view sharing another view's renderer session.
    /// @param session The shared session.
    explicit Scene3D(std::shared_ptr<Scene3DSession> session);
    /// @brief Release this view; a shared renderer session lives on while other views hold it.
    ~Scene3D();
    Scene3D(const Scene3D &) = delete;
    Scene3D &operator=(const Scene3D &) = delete;

    /// @brief The renderer session, for sharing with another view.
    /// @return The session.
    std::shared_ptr<Scene3DSession> session() const noexcept;
    /// @brief The session's budgets.
    /// @return The config the session was created with.
    const Scene3DConfig &config() const noexcept;
    /// @brief `retained` may be an earlier retained_resources() from the same ProjectAssets
    /// generation: asset names it already resolved are reused without resolving
    /// their paths again, so travel to a preloaded scene is not filesystem-bound.
    /// Other names, and snapshots from another generation, use the normal lookups.
    /// Stages the scene; the live scene is unchanged until finish(true).
    /// @param document The scene or snapshot to stage.
    /// @param assets Asset service for the scene's project.
    /// @param error Receives the reason on failure.
    /// @param require_camera false lets authoring views stage scenes without a camera.
    /// @param catalogue The authored scene behind a snapshot, or null.
    /// @param retained Earlier retained_resources(), or empty.
    /// @return false, with nothing staged, on failure.
    bool prepare(const SceneDocument &document, std::shared_ptr<ProjectAssets> assets, SceneError &error,
                 bool require_camera = true, const SceneDocument *catalogue = nullptr,
                 std::shared_ptr<const void> retained = {});
    /// @brief Publish the staged scene, or drop it.
    /// @param success true to make the staged scene active.
    /// @param runtime The runtime that created the entities, for binding them; null in authoring views.
    void finish(bool success, const SceneRuntime *runtime = nullptr) noexcept;
    /// @brief Draw the active scene. Rendering never advances the simulation.
    /// @param surface The target.
    /// @param error Receives the reason on failure.
    /// @param navigation_camera An editor camera to use instead of the scene's, or null.
    /// @return false when nothing could be drawn.
    bool render(blit::Surface &surface, Error3D &error, const Camera3DValue *navigation_camera = nullptr);
    /// @brief Use interpolated poses when rendering and picking.
    /// @param sampler The callbacks; a default-constructed sampler turns sampling off.
    void set_render_transform_sampler(SceneTransformSampler3D sampler) noexcept;
    /// @brief Authoring-only transform preview; refuses runtime-bound worlds and performs no allocation/IO.
    /// @param document_index Object index in the document.
    /// @param value The pose to show.
    /// @param error Receives the reason on failure.
    /// @return false when the object cannot be previewed.
    bool preview_transform(uint32_t document_index, const Transform3DValue &value, Error3D &error) noexcept;
    /// @brief Resolve prepared/runtime local hierarchy poses without allocation. Output stays unchanged on failure.
    /// Runtime render samplers also apply here; simulation components and physics are never changed.
    /// @param document_index Object index in the document.
    /// @param output Receives the object's world transform.
    /// @return false for an unknown, dead or untransformed object.
    bool world_transform(uint32_t document_index, Affine3D &output) const noexcept;
    /// @brief The world transform of an object's parent; identity for a root object.
    /// @param document_index Object index in the document.
    /// @param output Receives the parent's world transform.
    /// @return false for an unknown, dead or untransformed object.
    bool parent_transform(uint32_t document_index, Affine3D &output) const noexcept;
    /// @brief The active scene's physics world.
    /// @return The world, or nullptr without an active scene or physics bodies.
    Physics3D *physics() noexcept;
    /// @brief The physics body created for an entity.
    /// @param entity A live entity of the active scene.
    /// @return The body handle, or an empty handle when the entity has none.
    PhysicsBody3D physics_body(Entity entity) const noexcept;
    /// @brief Same geometry/alpha as rendering. Miss returns false/None without changing output.
    /// @param camera The camera to cast from.
    /// @param x Screen x in pixels.
    /// @param y Screen y in pixels.
    /// @param width Screen width in pixels.
    /// @param height Screen height in pixels.
    /// @param hit Receives the nearest hit.
    /// @param error Receives the reason when picking failed.
    /// @return true on a hit.
    bool pick(const Camera3DValue &camera, float x, float y, uint16_t width, uint16_t height, ScenePick3D &hit,
              Error3D &error) const noexcept;
    /// @brief The four world-space corners of an object's sprite or UI billboard, as drawn for `camera`.
    /// @param document_index Object index in the document.
    /// @param kind Which billboard.
    /// @param camera The camera it faces.
    /// @param output Receives four corners.
    /// @return false when the object has no such billboard.
    bool billboard_corners(uint32_t document_index, SceneBillboardKind3D kind, const Camera3DValue &camera,
                           Vec3D *output) const noexcept;
    /// @brief Route a pointer to world-space UI panels through an explicit camera.
    /// @param camera The camera to cast from.
    /// @param x Pointer x in pixels.
    /// @param y Pointer y in pixels.
    /// @param width Viewport width in pixels.
    /// @param height Viewport height in pixels.
    /// @param down true while the button is held.
    /// @param error Receives the reason on failure.
    /// @return What the panel under the pointer did.
    Ui3DAction pointer(const Camera3DValue &camera, float x, float y, uint16_t width, uint16_t height, bool down,
                       Error3D &error);
    /// @brief Route a framebuffer pointer to world-space UI panels through the scene's one active camera.
    /// @param x Pointer x in framebuffer pixels.
    /// @param y Pointer y in framebuffer pixels.
    /// @param down true while the button is held.
    /// @param error Receives InvalidCamera when the scene does not have exactly one active camera.
    /// @return What the panel under the pointer did.
    Ui3DAction pointer(float x, float y, bool down, Error3D &error);
    /// @brief Send D-pad navigation to one panel.
    /// @param entity The panel's entity.
    /// @param dx Horizontal move: -1, 0 or 1.
    /// @param dy Vertical move: -1, 0 or 1.
    /// @param accept true to press the focused button.
    /// @param error Receives InvalidHandle when the entity has no panel.
    /// @return What the panel did.
    Ui3DAction navigate_ui(Entity entity, int dx, int dy, bool accept, Error3D &error);
    /// @brief Advance motion, sprite playback and physics to `simulation_time`.
    /// The first call after construction or reset_clock() only seeds the clock.
    /// @param simulation_time Milliseconds on a pause-aware clock.
    void update(uint32_t simulation_time);
    /// @brief Restart the simulation clock at `simulation_time` without advancing anything.
    /// @param simulation_time Milliseconds on the clock update() uses.
    void reset_clock(uint32_t simulation_time) noexcept;
    /// @brief Test whether a scene has been published.
    /// @return true after a successful finish().
    bool active() const noexcept;
    /// @brief Test whether the active scene draws anything.
    /// @return true when it has meshes, ropes or billboards.
    bool has_geometry() const noexcept;
    /// @brief Current counters.
    /// @return A copy of the stats.
    Scene3DStats stats() const noexcept;
    /// @brief The most recent prepare failure.
    /// @return The error; lives as long as this view.
    const SceneError &last_error() const noexcept;
    /// @brief Immutable CPU ownership for cached travel/preload, never renderer handles.
    /// @return The staged or active scene's resources, or empty.
    std::shared_ptr<const void> retained_resources() const noexcept;
    /// @brief Bytes retained_resources() holds.
    /// @return The size, counted against GameScene's cache budget.
    size_t retained_resource_bytes() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
  };
  BLIT3D_VARIANT_END
}
