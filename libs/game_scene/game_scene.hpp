#pragma once

#include "32blit.hpp"
#include "collision_query.hpp"
#include "screen_ui.hpp"
#include "tile_movement.hpp"
#include "engine/update_hooks.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace sdk {
  class ProjectAssets;
  class SceneDocument;
  class SceneRuntime;
  struct SceneError;
  struct Transform3D;
  namespace detail { class MotionInterpolation; }
  enum class SceneHitKind { None, Entity, Tile };

  struct SceneSweepHit {
    SceneHitKind kind = SceneHitKind::None;
    Entity entity{};
    blit::Point tile{};
    BoxSweepHit contact{};
  };

  /// Desktop player for an editor-authored project. Keep it alive for the game loop.
  class GameScene {
  public:
    explicit GameScene(uint16_t capacity = 256);
    struct EffectLimits {
      uint16_t playback_slots = 16;
      size_t bytes = 8 * 1024 * 1024;
    };
    /// Applied transactionally by the next load; independent of World capacity.
    void set_effect_limits(EffectLimits limits) noexcept { effect_limits_ = limits; }
    struct LoadHooks {
      void *context = nullptr;
      /// `retained` is what retain/preload kept for this scene when it is loaded from the travel cache, else empty.
      bool (*prepare)(void *, const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &,
                      std::shared_ptr<const void> retained) = nullptr;
      void (*finish)(void *, bool, const SceneRuntime *) noexcept = nullptr;
      bool (*preload)(void *, const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &,
                      std::shared_ptr<const void> &retained, size_t &bytes) = nullptr;
      /// Return already-prepared CPU ownership for the catalogue cache, without uploading twice.
      void (*retain)(void *, std::shared_ptr<const void> &retained, size_t &bytes) noexcept = nullptr;
      bool (*prepare_restore)(void *, const SceneDocument &snapshot, const SceneDocument &catalogue,
                              std::shared_ptr<ProjectAssets>, SceneError &) = nullptr;
      /// Enable the 3D built-ins and their larger reflection workspaces.
      bool three_d = false;
    };
    /// Attach before open; the hook context must outlive the attachment.
    void set_load_hooks(LoadHooks hooks) noexcept { load_hooks_ = hooks; }
    SceneRuntime *scene_runtime() const noexcept;
    const SceneError *last_error() const noexcept;
    ~GameScene();

    /// Attach any game-defined component pools to world before calling open() in init().
    /// Loads startup_scene when supplied, otherwise the manifest scene; on_loaded runs after successful loads.
    /// A failed reload leaves the last playable scene and its assets intact.
    /// Successful opens apply project render_fps and motion_interpolation settings.
    /// Failed opens preserve the running rate and interpolation history.
    bool open(void (*on_loaded)() = nullptr, std::string_view startup_scene = {});
    /// Retain validated scene assets/catalogues for fast travel. No entities are created.
    /// Travel to a retained scene reuses its validated 3D assets without resolving their paths again.
    /// Returns false if loading fails or the scene exceeds the configured cache budget.
    bool preload_scene(std::string_view scene);
    /// Optional retention budget; active scenes and externally held effects are separate.
    /// Changing it clears retained scenes. Zero disables retention.
    void set_scene_cache_budget(size_t bytes);
    size_t cached_scene_bytes() const;
    std::shared_ptr<ProjectAssets> project_assets() const;

    /// Resolve a project-relative asset after open() (also valid in on_loaded).
    /// Returns an absolute UTF-8 path, or an empty string if the path cannot be resolved.
    /// A missing file can still resolve; the caller decides whether it is required.
    std::string project_asset_path(std::string_view project_relative) const;

    /// Load a project-relative .scene after open(). Both actor and arrival must be
    /// destination entities with a matching runtime Name and a Transform2D.
    /// Sets the destination actor's x and y to the arrival's before on_loaded;
    /// other state is authored by the destination. Failure leaves the current scene intact.
    bool travel(std::string_view scene, std::string_view actor, std::string_view arrival);

    /// Probe an actor's proposed step outside the active map without changing scenes.
    bool can_cross_map(const char *actor, blit::Point world_point);

    /// Move an actor into the connected scene containing `world_point` in the current map's coordinates.
    /// The point must be outside this map and inside a neighbor. Solid destination cells block entry.
    /// Translates the point into the new map before on_loaded. Failure leaves the current scene intact.
    bool cross_map(std::string_view actor, blit::Point world_point);

    /// Draw map layers and sprites together, larger layer numbers first.
    /// At equal numbers, tiles draw first and both types keep their usual order.
    /// Sprite::layer edits take effect on the next draw. Pass the engine timestamp in milliseconds.
    /// world_origin is the world pixel shown at screen (0, 0), even when clipped.
    /// Select the screen mode and clear the background in game code. On initial load
    /// failure this displays the diagnostic instead and returns false.
    bool draw(uint32_t time, blit::Point world_origin = {});
    /// Draw the same scene into a caller-owned surface, with the same world coordinates.
    bool draw_to(blit::Surface &target, uint32_t time, blit::Point world_origin = {});

    /// Advance authored ParticleEmitter2D/Vfx2D once per simulation update.
    /// Playback allocates no memory; only assets named by the scene/prefabs may be selected live.
    /// False rejects a live invalid asset/over-budget edit before advancing any effect.
    /// Inspect last_error(), undo the edit or reload with larger limits, then resume.
    bool update_effects(uint32_t time);
    /// Pausing must reset the wall timestamp so Resume does not age effects through the pause.
    void reset_effects_clock(uint32_t time);
    size_t effect_playback_bytes() const noexcept;
    uint16_t active_effect_playbacks() const noexcept;
    /// Opt-in render-only smoothing of the last two completed fixed updates.
    /// Enabling reserves bounded pose storage and one engine observer; false
    /// means either resource was unavailable. Simulation remains unchanged.
    bool set_motion_interpolation(bool enabled) noexcept;
    bool motion_interpolation() const noexcept { return bool(update_observer_); }
    /// Call after a teleport or other discontinuity, or when resetting a paused clock.
    void reset_render_interpolation() noexcept;
    /// Sample local poses for custom renderers; false leaves output unchanged.
    bool sample_render_transform(Entity, uint32_t render_time, Transform2D &output) const noexcept;
    bool sample_render_transform(Entity, uint32_t render_time, Transform3D &output) const noexcept;

    /// Find a named Camera2D and resolve its view's top-left using the current screen size.
    /// Uses the followed entity's Transform2D, or the camera's own if that is unavailable.
    /// With clamp_to_map, the camera stays in the map's bounds extended by its connected neighbors.
    /// Returns false without changing origin if no view is available.
    bool camera_origin(const char *name, blit::Point &origin) const;
    /// Use an explicit viewport size, for example when drawing to a pixel-art surface.
    bool camera_origin(const char *name, blit::Size view, blit::Point &origin) const;
    /// Draw through the selected camera. Returns false without drawing if no view is available.
    bool draw_from_camera(uint32_t time, const char *name);

    /// Route input to the scene's ScreenUi layouts, sized to blit::screen. Call once per
    /// update before world input: skip world input when `consumed`, and pause world
    /// simulation while `blocks_world`. The game decides what each activated ID does.
    ScreenUiResult update_ui(const ScreenUiInput &input);
    /// The same, from this frame's SDK input: D-pad moves, A accepts, MENU toggles.
    ScreenUiResult update_ui();
    /// Draw visible ScreenUi layouts over whatever the target already holds.
    void draw_ui(blit::Surface &target);
    void draw_ui() { draw_ui(blit::screen); }

    /// Return zero size (or zero cell size) if the current scene has no map.
    blit::Size map_size() const;
    int tile_size() const;
    /// Native logical cells and projection metadata; borrowed until scene replacement.
    const blit::Map *tilemap() const noexcept;
    blit::Size map_cell_size() const;
    /// @brief Test a tile property by name.
    /// True if any layer's base atlas cell has the property, except a per-cell solid override wins for "solid".
    /// Outside the map is false; an empty in-bounds cell can be explicitly solid.
    /// @param cell Map cell.
    /// @param name Tileset property name, such as "solid".
    /// @return true when the cell has the property.
    bool tile_has_property(blit::Point cell, std::string_view name) const;
    /// @brief Look up a property's bit once, for loops that test many cells.
    /// The bit stays valid until the next scene load.
    /// @param name Tileset property name, such as "solid".
    /// @return A single-bit mask, or 0 when the current map declares no such property.
    uint32_t tile_property_bit(std::string_view name) const;
    /// @brief Test a tile property by the bit tile_property_bit returned; same rules as the name form.
    /// @param cell Map cell.
    /// @param bit Property bit from tile_property_bit for the current scene.
    /// @return true when the cell has the property.
    bool tile_has_property(blit::Point cell, uint32_t bit) const;

    /// Sweep x then y against the named tile property on any layer. Map edges block by default.
    /// The "solid" property respects per-cell overrides.
    /// A scene without a tilemap does not move the box; use direct transform edits for free motion.
    TileMoveResult move_against_tiles(Transform2D &position, const BoxCollider2D &shape,
                                     blit::Vec2 delta, std::string_view property = "solid",
                                     bool block_edges = true) const;

    /// Return the first contact against current entity boxes or authored solid tiles.
    /// The mask selects entity categories only, and ignore excludes a live entity in this world.
    /// A tile wins an exact tie with an entity. Map edges are not solid.
    SceneSweepHit sweep(Box moving, blit::Vec2 delta, CollisionMask mask = all_collision_categories,
                        Entity ignore = {}, bool solid_tiles = true);

    /// Named components, or nullptr. Reacquire after reload or structural world changes.
    Transform2D *position(const char *name) { return world.get<Transform2D>(world.find(name)); }
    const BoxCollider2D *collider(const char *name) const { return world.get<BoxCollider2D>(world.find(name)); }

    World world;

  private:
    EffectLimits effect_limits_{};
    struct Player;
    size_t scene_cache_budget_ = 2 * 1024 * 1024;
    LoadHooks load_hooks_;
    std::unique_ptr<Player> player_;
    std::unique_ptr<detail::MotionInterpolation> interpolation_;
    blit::UpdateObserverHandle update_observer_{};
    static void after_update(void *, uint32_t interval_start, uint32_t step_ms) noexcept;
    bool camera_origin_at(const char *, blit::Size, uint32_t render_time, blit::Point &) const;
  };

  inline bool button_down(blit::Button button) { return (blit::buttons.state & button) != 0; }
  inline bool button_pressed(blit::Button button) { return (blit::buttons.pressed & button) != 0; }
}
