#pragma once

#include "32blit.hpp"
#include "collision_query.hpp"
#include "grid_step.hpp"
#include "screen_ui.hpp"
#include "tile_movement.hpp"
#include "engine/update_hooks.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace sdk {
  class GridNavigation;
  class ProjectAssets;
  class SceneDocument;
  class SceneRuntime;
  struct RenderSettings;
  struct SceneError;
  struct Transform3D;
  namespace detail { class MotionInterpolation; }
  /// @brief What a GameScene::sweep hit first.
  enum class SceneHitKind { None, Entity, Tile };

  /// @brief First contact found by GameScene::sweep.
  struct SceneSweepHit {
    /// @brief What was hit; None means the box moved the whole delta.
    SceneHitKind kind = SceneHitKind::None;
    /// @brief The entity hit, when kind is Entity.
    Entity entity{};
    /// @brief The map cell hit, when kind is Tile.
    blit::Point tile{};
    /// @brief Where along the move the contact happened, and its normal.
    BoxSweepHit contact{};
  };

  /// @brief What GameScene::update did during one update.
  struct GameSceneUpdate {
    /// @brief ID of the ScreenUi button activated this update, or empty. Valid until the next scene load.
    std::string_view activated;
    /// @brief ScreenUi used this update's input, so skip the game's own input handling.
    bool consumed = false;
    /// @brief A modal ScreenUi is open and the world is paused, so skip the game's simulation.
    bool paused = false;
    /// @brief A live effect edit was rejected; last_error() says why. Effects and attachments did not advance.
    bool effects_error = false;
  };

  /// @brief Desktop player for an editor-authored project. Keep it alive for the game loop.
  class GameScene {
  public:
    /// @brief Create the player and its World.
    /// @param capacity Most entities alive at once; also scales the scene reading budgets.
    explicit GameScene(uint16_t capacity = 256);
    /// @brief Budgets for authored ParticleEmitter2D/Vfx2D playback, reserved at load.
    struct EffectLimits {
      /// @brief Effect components that may play at once.
      uint16_t playback_slots = 16;
      /// @brief Bytes for prepared effect assets and playback state. The 8 MiB default suits
      /// desktop players; lower it on handhelds.
      size_t bytes = 8 * 1024 * 1024;
    };
    /// @brief Applied transactionally by the next load; independent of World capacity.
    /// @param limits The new budgets.
    void set_effect_limits(EffectLimits limits) noexcept { effect_limits_ = limits; }
    /// @brief Callbacks that let an attachment such as GameScene3D share scene loads.
    /// Every hook gets `context` first. A hook returning false cancels the load with `error` set.
    struct LoadHooks {
      /// @brief Passed unchanged to every hook; must outlive the attachment.
      void *context = nullptr;
      /// @brief Stage resources for a newly read scene before any entity changes; nothing may become visible yet.
      /// `retained` is what retain/preload kept for this scene when it is loaded from the travel cache, else empty.
      bool (*prepare)(void *, const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &,
                      std::shared_ptr<const void> retained) = nullptr;
      /// @brief Publish staged resources when the load succeeded (true), or drop them (false).
      void (*finish)(void *, bool, const SceneRuntime *) noexcept = nullptr;
      /// @brief Prepare CPU-side resources for preload_scene without touching the live scene;
      /// report what to keep in `retained` and its size in `bytes`.
      bool (*preload)(void *, const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &,
                      std::shared_ptr<const void> &retained, size_t &bytes) = nullptr;
      /// @brief Return already-prepared CPU ownership for the catalogue cache, without uploading twice.
      void (*retain)(void *, std::shared_ptr<const void> &retained, size_t &bytes) noexcept = nullptr;
      /// @brief As prepare, for a snapshot restore: `snapshot` holds the effective fields, `catalogue` the authored scene.
      bool (*prepare_restore)(void *, const SceneDocument &snapshot, const SceneDocument &catalogue,
                              std::shared_ptr<ProjectAssets>, SceneError &) = nullptr;
      /// @brief Enable the 3D built-ins and their larger reflection workspaces.
      bool three_d = false;
      /// @brief Advance the attachment once per GameScene::update while the world runs, after effects.
      void (*update)(void *, uint32_t time) = nullptr;
      /// @brief Hold the attachment's simulation clock while a modal ScreenUi pauses the world.
      void (*pause)(void *, uint32_t now) noexcept = nullptr;
      /// @brief Apply the project's render settings after a successful open, before on_loaded.
      void (*opened)(void *, const RenderSettings &) noexcept = nullptr;
      /// @brief Receive the project's render settings at the start of an open, before prepare. The open can still fail.
      void (*opening)(void *, const RenderSettings &) noexcept = nullptr;
    };
    /// @brief Attach before open; the hook context must outlive the attachment.
    /// @param hooks The callbacks.
    void set_load_hooks(LoadHooks hooks) noexcept { load_hooks_ = hooks; }
    /// @brief Callbacks for an attachment that cares about map seams, such as GameScene3D with a
    /// Reprojection3D. Seams are walks across connected maps (cross_map), where the view continues;
    /// travel() through doors is a cut and calls neither.
    struct SeamHooks {
      /// @brief Passed unchanged to every hook; must outlive the attachment.
      void *context = nullptr;
      /// @brief A step into a connected map loads it in `ms` milliseconds. GridWalker reports it
      /// every update of that step, through seam_ahead().
      void (*approaching)(void *context, uint32_t ms) noexcept = nullptr;
      /// @brief cross_map() just loaded the connected map.
      void (*crossed)(void *context) noexcept = nullptr;
    };
    /// @brief Attach seam callbacks; a default-constructed value detaches them.
    /// @param hooks The callbacks.
    void set_seam_hooks(SeamHooks hooks) noexcept { seam_hooks_ = hooks; }
    /// @brief Report that a step into a connected map loads it in `ms` milliseconds. GridWalker
    /// calls it for you; call it yourself only when you move an actor across seams another way.
    /// @param ms Milliseconds until cross_map() is called.
    void seam_ahead(uint32_t ms) noexcept {
      if(seam_hooks_.approaching) seam_hooks_.approaching(seam_hooks_.context, ms);
    }
    /// @brief The runtime that loads scenes into world, for saving and restoring.
    /// @return The runtime, or nullptr before the first open().
    SceneRuntime *scene_runtime() const noexcept;
    /// @brief The most recent load, travel or effect error.
    /// @return The error (empty message when none), or nullptr before the first open().
    ///   It lives as long as this GameScene and is overwritten by the next failure.
    const SceneError *last_error() const noexcept;
    /// @brief Stop motion interpolation sampling and release the loaded scene.
    ~GameScene();

    /// @brief Attach any game-defined component pools to world before calling open() in init().
    /// Loads startup_scene when supplied, otherwise the manifest scene; on_loaded runs after successful loads.
    /// A failed reload leaves the last playable scene and its assets intact.
    /// Successful opens apply project render_fps, motion_interpolation, frame_mode and mipmaps settings.
    /// Failed opens preserve the running rate and interpolation history, and log the error once
    /// as "file:line: message" through blit::log.
    /// @param on_loaded Called after every successful load, travel or restore; may be null.
    /// @param startup_scene Project-relative scene to load instead of the manifest's.
    /// @return true when a scene loaded.
    bool open(void (*on_loaded)() = nullptr, std::string_view startup_scene = {});
    /// @brief Retain validated scene assets/catalogues for fast travel. No entities are created.
    /// Travel to a retained scene reuses its validated 3D assets without resolving their paths again.
    /// @param scene Project-relative scene path.
    /// @return false, after logging why, if loading fails or the scene exceeds the configured cache budget.
    bool preload_scene(std::string_view scene);
    /// @brief Optional retention budget; active scenes and externally held effects are separate.
    /// Changing it clears retained scenes. Zero disables retention.
    /// @param bytes The budget; 2 MiB by default, enough for a few small scenes on a handheld.
    void set_scene_cache_budget(size_t bytes);
    /// @brief Estimated bytes held by retained scenes.
    /// @return The total counted against the cache budget.
    size_t cached_scene_bytes() const;
    /// @brief The asset service of the active scene.
    /// @return The service, or nullptr before a successful open().
    std::shared_ptr<ProjectAssets> project_assets() const;

    /// @brief Resolve a project-relative asset after open() (also valid in on_loaded).
    /// A missing file can still resolve; the caller decides whether it is required.
    /// @param project_relative Path relative to the project root.
    /// @return An absolute UTF-8 path, or an empty string if the path cannot be resolved.
    std::string project_asset_path(std::string_view project_relative) const;

    /// @brief Load a project-relative .scene after open(). Both actor and arrival must be
    /// destination entities with a matching runtime Name and a Transform2D.
    /// Sets the destination actor's x and y to the arrival's before on_loaded;
    /// other state is authored by the destination. Failure leaves the current scene intact
    /// and logs the error once.
    /// @param scene Project-relative scene path.
    /// @param actor Name of the travelling entity in both scenes.
    /// @param arrival Name of the arrival entity in the destination.
    /// @return true when the destination loaded.
    bool travel(std::string_view scene, std::string_view actor, std::string_view arrival);

    /// @brief Load another project-relative .scene without moving an actor, for example from a 3D scene to a 2D
    /// minigame and back. It works between 2D and 3D scenes; 3D scenes need a GameScene3D.
    ///
    /// The new scene starts as it was authored, also when it is the current scene or was visited before: keep what must
    /// survive, such as the player's position, in the game's own variables and put it back in on_loaded, which runs
    /// before this returns. Call it where travel() may be called, normally from update(), and return from update()
    /// afterwards: every entity handle and component pointer of the old scene is invalid, and this update's button
    /// presses are still set. They are cleared before the next update. Preloaded scenes and the render settings stay.
    /// Failure leaves the current scene running and logs the error once.
    /// @param scene Project-relative scene path.
    /// @return true when the scene loaded.
    bool change_scene(std::string_view scene);

    /// @brief Probe an actor's proposed step outside the active map without changing scenes.
    /// @param actor Name of the moving entity.
    /// @param world_point The proposed position, in the current map's world pixels.
    /// @return true when cross_map would succeed.
    bool can_cross_map(std::string_view actor, blit::Point world_point);

    /// @brief Move an actor into the connected scene containing `world_point` in the current map's coordinates.
    /// The point must be outside this map and inside a neighbor. Solid destination cells block entry.
    /// Translates the point into the new map before on_loaded. Failure leaves the current scene intact.
    /// @param actor Name of the moving entity.
    /// @param world_point The new position, in the current map's world pixels.
    /// @return true when the neighbour loaded.
    bool cross_map(std::string_view actor, blit::Point world_point);

    /// @brief Draw map layers and sprites together, larger layer numbers first.
    /// At equal numbers, tiles draw first and both types keep their usual order.
    /// Sprite::layer edits take effect on the next draw. Pass the engine timestamp in milliseconds.
    /// world_origin is the world pixel shown at screen (0, 0), even when clipped.
    /// Select the screen mode and clear the background in game code. On initial load
    /// failure this displays the diagnostic instead and returns false.
    /// @param time Engine timestamp in milliseconds.
    /// @param world_origin World pixel at screen (0, 0).
    /// @return false when no scene is loaded.
    bool draw(uint32_t time, blit::Point world_origin = {});
    /// @brief Draw the same scene into a caller-owned surface, with the same world coordinates.
    /// @param target The surface to draw on.
    /// @param time Engine timestamp in milliseconds.
    /// @param world_origin World pixel at the surface's (0, 0).
    /// @return false when no scene is loaded (the diagnostic is drawn instead).
    bool draw_to(blit::Surface &target, uint32_t time, blit::Point world_origin = {});

    /// @brief Run one update of the scene's own systems, in the right order.
    ///
    /// Routes this update's buttons and pointer to ScreenUi (D-pad moves, A accepts, MENU
    /// toggles), then either holds every clock while a modal ScreenUi pauses the world, or
    /// advances authored effects and any attachment such as GameScene3D. Call it first in
    /// update(), then run game code unless the result says to skip it. A rejected effect
    /// edit is logged once.
    /// @param time The time passed to update().
    /// @return What happened, including the activated ScreenUi button.
    GameSceneUpdate update(uint32_t time);

    /// @brief The steps of update(), for custom loops.
    /// Advance authored ParticleEmitter2D/Vfx2D once per simulation update.
    /// Playback allocates no memory; only assets named by the scene/prefabs may be selected live.
    /// False rejects a live invalid asset/over-budget edit before advancing any effect.
    /// Inspect last_error(), undo the edit or reload with larger limits, then resume.
    /// @param time The time passed to update().
    /// @return false when a live edit was rejected.
    bool update_effects(uint32_t time);
    /// @brief Pausing must reset the wall timestamp so Resume does not age effects through the pause.
    /// @param time The current time; effects resume from it.
    void reset_effects_clock(uint32_t time);
    /// @brief Bytes reserved for effect playback by the last load.
    /// @return The reservation, counted against EffectLimits::bytes.
    size_t effect_playback_bytes() const noexcept;
    /// @brief Count effect slots in use.
    /// @return Playback slots bound to an entity, at most EffectLimits::playback_slots.
    uint16_t active_effect_playbacks() const noexcept;
    /// @brief Opt-in render-only smoothing of the last two completed fixed updates.
    /// Enabling reserves bounded pose storage and one engine observer; false
    /// means either resource was unavailable. Simulation remains unchanged.
    /// @param enabled true to smooth rendering.
    /// @return false when enabling failed.
    bool set_motion_interpolation(bool enabled) noexcept;
    /// @brief Test whether render smoothing is on.
    /// @return true while interpolation is enabled.
    bool motion_interpolation() const noexcept { return bool(update_observer_); }
    /// @brief Call after a teleport or other discontinuity, or when resetting a paused clock.
    void reset_render_interpolation() noexcept;
    /// @brief Sample local poses for custom renderers; false leaves output unchanged.
    /// @param entity The entity to sample.
    /// @param render_time Render timestamp in milliseconds.
    /// @param output Receives the pose; the live Transform2D when interpolation is off.
    /// @return false when the entity has no Transform2D.
    bool sample_render_transform(Entity entity, uint32_t render_time, Transform2D &output) const noexcept;
    /// @brief 3D form of sample_render_transform.
    /// @param entity The entity to sample.
    /// @param render_time Render timestamp in milliseconds.
    /// @param output Receives the pose.
    /// @return false when the entity has no Transform3D.
    bool sample_render_transform(Entity entity, uint32_t render_time, Transform3D &output) const noexcept;

    /// @brief Find a named Camera2D and resolve its view's top-left using the current screen size.
    /// Uses the followed entity's Transform2D, or the camera's own if that is unavailable.
    /// With clamp_to_map, the camera stays in the map's bounds extended by its connected neighbors,
    /// and a map smaller than the view is centred on that axis.
    /// @param name Name of the Camera2D entity.
    /// @param origin Receives the world pixel at the view's top-left.
    /// @return false without changing origin if no view is available.
    bool camera_origin(std::string_view name, blit::Point &origin) const;
    /// @brief Use an explicit viewport size, for example when drawing to a pixel-art surface.
    /// @param name Name of the Camera2D entity.
    /// @param view Viewport size in pixels.
    /// @param origin Receives the world pixel at the view's top-left.
    /// @return false without changing origin if no view is available.
    bool camera_origin(std::string_view name, blit::Size view, blit::Point &origin) const;
    /// @brief Draw through the selected camera.
    /// @param time Engine timestamp in milliseconds.
    /// @param name Name of the Camera2D entity.
    /// @return false without drawing if no view is available.
    bool draw_from_camera(uint32_t time, std::string_view name);
    /// @brief Draw through a camera into a small pixel-art surface, then scale it up to fill the screen.
    ///
    /// The camera view is `work`'s size. Text and HUD drawn on the screen afterwards stay full resolution.
    /// @param time The time passed to render().
    /// @param name Name of the Camera2D entity.
    /// @param work A caller-owned surface, for example 160x120 for a 2x scale; reuse it every frame.
    /// @return false without drawing if no view is available.
    bool draw_from_camera_scaled(uint32_t time, std::string_view name, blit::Surface &work);

    /// @brief Route input to the scene's ScreenUi layouts, sized to blit::screen. Call once per
    /// update before world input: skip world input when `consumed`, and pause world
    /// simulation while `blocks_world`. The game decides what each activated ID does.
    /// update(uint32_t) calls this for you.
    /// @param input This update's navigation and pointer input.
    /// @return What the layouts did with it.
    ScreenUiResult update_ui(const ScreenUiInput &input);
    /// @brief The same, from this frame's SDK input: D-pad moves, A accepts, MENU toggles.
    /// @return What the layouts did with it.
    ScreenUiResult update_ui();
    /// @brief Draw visible ScreenUi layouts over whatever the target already holds.
    /// @param target The surface to draw on.
    void draw_ui(blit::Surface &target);
    /// @brief Draw visible ScreenUi layouts over blit::screen.
    void draw_ui() { draw_ui(blit::screen); }

    /// @brief The current map's size in world pixels.
    /// @return The size, or zero if the current scene has no map.
    blit::Size map_size() const;
    /// @brief The current map's tile size in pixels.
    /// @return The tile size, or 0 without a map.
    int tile_size() const;
    /// @brief Native logical cells and projection metadata; borrowed until scene replacement.
    /// @return The map, or nullptr without one.
    const blit::Map *tilemap() const noexcept;
    /// @brief Size of one logical map cell in world pixels.
    /// @return The cell size, or zero without a map.
    blit::Size map_cell_size() const;
    /// @brief Count the map's cells.
    /// @return Columns and rows of tiles in the current map, or zero without a map.
    blit::Size map_cells() const;
    /// @brief Find the map cell that contains a position.
    /// @param position A world position, such as an entity's Transform2D.
    /// @return The cell under the position; check it against map_cells() when it may be off the map.
    blit::Point cell_at(const Transform2D &position) const;
    /// @brief Find the middle of a map cell.
    /// @param cell A map cell.
    /// @return The cell's centre in world pixels, or (0, 0) without a map.
    blit::Point cell_center(blit::Point cell) const;
    /// @brief Size of one walk cell for grid_step() and GridWalker: a whole number of map cells
    /// on each axis, so a walk cell keeps the shape of non-square map cells.
    /// @param cell_size Walk cell width in pixels, a whole multiple of the map cell width; 0 for one map cell.
    /// @return The walk cell in world pixels, or zero without a map or for a width that is not a multiple.
    blit::Size walk_cell_size(int cell_size = 0) const;
    /// @brief Walk cells covering the map, for grid_step() bounds: map_cells() in walk cells.
    /// @param cell_size Walk cell width in pixels, as for walk_cell_size().
    /// @return Cells (0, 0) to (w - 1, h - 1), or an empty rectangle when walk_cell_size() is zero.
    blit::Rect walk_cells(int cell_size = 0) const;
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

    /// @brief Sweep x then y against the named tile property on any layer. Map edges block by default.
    /// The "solid" property respects per-cell overrides.
    /// A scene without a tilemap does not move the box; use direct transform edits for free motion.
    /// @param position The moving entity's transform; updated in place.
    /// @param shape Its collider.
    /// @param delta Requested movement in world pixels.
    /// @param property Tile property that blocks movement.
    /// @param block_edges true to treat the map edges as walls.
    /// @return Which axes were blocked.
    TileMoveResult move_against_tiles(Transform2D &position, const BoxCollider2D &shape,
                                     blit::Vec2 delta, std::string_view property = "solid",
                                     bool block_edges = true) const;

    /// @brief Find the shortest four-direction route between two cells of the current map.
    ///
    /// Cells whose tiles have `blocked_property` cannot be crossed. Call navigation.resize()
    /// with map_cells() after each load; searches then do not allocate.
    /// @param navigation Reusable search workspace sized to this map.
    /// @param from The starting cell.
    /// @param goal The cell to reach.
    /// @param blocked_property Tile property that blocks a cell, such as "solid".
    /// @return The route including both ends, or an empty route when the goal cannot be reached.
    ///   It belongs to `navigation` until its next search.
    const std::vector<blit::Point> &find_route(GridNavigation &navigation, blit::Point from, blit::Point goal,
                                               std::string_view blocked_property = "solid") const;

    /// @brief Advance a named tile-locked actor by one update over the current map.
    ///
    /// Works like sdk::grid_step with the actor's Transform2D and BoxCollider2D. A cell is
    /// blocked when any map tile inside it has `blocked_property`. GridWalker adds map seams.
    /// @param state The actor's stepping state; call grid_place() after loads.
    /// @param actor Name of the moving entity.
    /// @param requested The direction to step in, or blit::Direction::none.
    /// @param step_ms Milliseconds one step takes.
    /// @param cell_size Walk cell width in pixels; a multiple of the map cell width, or 0 for one
    ///   map cell. Each axis steps by its own size, see walk_cell_size().
    /// @param blocked_property Tile property that blocks a cell, such as "solid".
    /// @return What the step did; nothing when the actor, its collider or the map is missing.
    GridStepResult grid_step(GridStepState &state, std::string_view actor, blit::Direction requested,
                             int step_ms, int cell_size = 0, std::string_view blocked_property = "solid");

    /// @brief Return the first contact against current entity boxes or authored solid tiles.
    /// The mask selects entity categories only, and ignore excludes a live entity in this world.
    /// A tile wins an exact tie with an entity. Map edges are not solid.
    /// @param moving The box at its start, in world pixels.
    /// @param delta Requested movement.
    /// @param mask Entity collision categories to test.
    /// @param ignore An entity to skip, usually the mover.
    /// @param solid_tiles false to test entities only.
    /// @return The first contact, or kind None.
    SceneSweepHit sweep(Box moving, blit::Vec2 delta, CollisionMask mask = all_collision_categories,
                        Entity ignore = {}, bool solid_tiles = true);

    /// @brief sweep() an entity's own box, testing the entity categories its BoxCollider2D::mask
    /// selects and skipping the entity itself.
    /// @param mover A live entity with Transform2D and BoxCollider2D.
    /// @param delta Requested movement.
    /// @param solid_tiles false to test entities only.
    /// @return The first contact, or kind None when nothing is hit or the mover has no box.
    SceneSweepHit sweep(Entity mover, blit::Vec2 delta, bool solid_tiles = true);

    /// @brief A named entity's Transform2D. Reacquire after reload or structural world changes.
    /// @param name Entity name.
    /// @return The component, or nullptr.
    Transform2D *position(std::string_view name) { return world.get<Transform2D>(world.find(name)); }
    /// @brief A named entity's BoxCollider2D. Reacquire after reload or structural world changes.
    /// @param name Entity name.
    /// @return The component, or nullptr.
    const BoxCollider2D *collider(std::string_view name) const { return world.get<BoxCollider2D>(world.find(name)); }

    /// @brief The live entities of the current scene. Attach game pools before open().
    World world;

  private:
    EffectLimits effect_limits_{};
    struct Player;
    // 2 MiB holds the catalogues and CPU-side art of a few small scenes, so short hops between
    // neighbours do not reload, while staying well inside handheld RAM.
    size_t scene_cache_budget_ = 2 * 1024 * 1024;
    LoadHooks load_hooks_;
    SeamHooks seam_hooks_;
    std::unique_ptr<Player> player_;
    std::unique_ptr<detail::MotionInterpolation> interpolation_;
    blit::UpdateObserverHandle update_observer_{};
    static void after_update(void *, uint32_t interval_start, uint32_t step_ms) noexcept;
    bool camera_origin_at(std::string_view, blit::Size, uint32_t render_time, blit::Point &) const;
  };
}
