# SDK modules index

Before you add a helper to a game, an example or the SDK, look here. Every entry exists because games or the SDK used to hand-write it, sometimes six times over. Signatures and contracts are in the headers' `/// @brief` comments; usage is in [docs/SDKConventions.md](../SDKConventions.md). If an entry is close but not quite right, extend it (an overload or an option) with a test. Don't write a near copy.

## Engine (`32blit/`)

| I need… | Use | Header |
|---|---|---|
| The fixed update step | `blit::update_interval_ms` (10). Never write `0.01f` or `10` | `engine/engine.hpp` |
| Logging that shows coloured in the editor's Game Log | `blit::log(fmt, ...)` or `blit::log(blit::LogLevel::Warning, fmt, ...)` | `engine/engine.hpp` |
| Held vs newly pressed input | `button_held`, `button_just_pressed`, `held_dpad`, `pressed_dpad`, `held_direction`, `wrap_choice` | `engine/input.hpp` |
| A timed phase without callbacks | `blit::PhaseTimer` (`start(time)`, `after(ms, time)`; wrap-safe) | `engine/phase_timer.hpp` |
| Render-rate limits | `blit::set_render_rate`, `blit::max_render_rate` | `engine/render_timing.hpp` |
| Code that runs around each update | `add_update_observer`, `remove_update_observer`, `blit::max_update_observers` | `engine/update_hooks.hpp` |
| An FPS readout | `blit::FrameRateCounter` + `blit::draw_fps` (pass real monotonic ms) | `engine/fps.hpp` |
| Particles with no allocation after setup | `blit::ParticleEmitter` (`reserve`/`prepare` first) | `engine/particle.hpp` |
| Panel borders | `blit::draw_outline`, `blit::draw_frame` | `graphics/surface.hpp` |
| Rolling averages and timing probes | `RunningAverage`, `Profiler` / `ProfilerProbe` | `engine/running_average.hpp`, `engine/profiler.hpp` |

## World and scenes (`libs/world/`)

| I need… | Use | Header |
|---|---|---|
| Entities and components | `sdk::World` (`create`, `find`, `get<T>`, `each<A,B>`), `ComponentPool<T>`; construction allocates, create and destroy never do | `world.hpp` |
| To visit every entity with a component, without a lambda | `for (Entity e = world.first_with<T>(); e; e = world.next_with<T>(e))` | `world.hpp` |
| A reflected component | `SDK_COMPONENT(Type, fields...)` in one `.cpp`, then refresh `registry.json` (skill `add-component-field`) | `registry.hpp` |
| To copy text into a fixed char field | `sdk::set_text(field, text)` | `registry.hpp` |
| A built-in default, for reset buttons | `builtin_defaults.hpp` | `builtin_defaults.hpp` |
| To read a scene object's fields including its prefab | `SceneDocument::prefab_of`, `SceneDocument::for_each_field` | `scene.hpp` |
| Collision categories and masks | `CollisionMask`, `collision_bit`, `sweep_entities`, `BoxCollider2D::category/mask` | `collision_query.hpp` |
| Enter/Stay/Exit contact events | `sdk::OverlapTracker` | `overlap_tracker.hpp` |
| Doors between scenes | built-in `Door` + `sdk::DoorTracker` | `door_tracker.hpp` |
| Grid stepping, routes, pathfinding | `grid_step` / `GridStepState`, `grid_neighbour`, `grid_cell_center`, `GridNavigation`, `trace_route` | `grid_step.hpp`, `grid_navigation.hpp`, `grid_route.hpp` |
| Box movement against solid tiles | `sdk::move_against_tiles` | `tile_movement.hpp` |
| Tile property bits | `sdk::TileProps` | `tile_props.hpp` |
| Named input actions with fallbacks | `sdk::InputActions`, `SDK_INPUT_ACTIONS`, `input.bindings` files | `input_actions.hpp`, `input_bindings.hpp` |
| Render settings from `blit-project.json` | `render_settings.hpp`, `render_profile.hpp` | (same) |

## Game scene (`libs/game_scene/`)

| I need… | Use | Header |
|---|---|---|
| To load and play a scene | `sdk::GameScene`: `open()`, then `update(time)` first in `update()` (returns `GameSceneUpdate`: activated, consumed, paused, effects error), `draw(time)` / `draw_from_camera`, `draw_ui()` last | `game_scene.hpp` |
| Scene travel, sweeps and tile queries | `travel`, `sweep`, `move_against_tiles`, `grid_step`, `find_route`, `map_cells`, `cell_at`, `cell_center`, `tile_has_property` | `game_scene.hpp` |
| An overworld walker | `sdk::GridWalker` (`place`, `update`), `sdk::set_walk_clip` | `grid_walker.hpp` |
| To load an asset | `load("assets/x", game)` + `last_error()`: the one convention for `UiScreen`, `AudioCues`, `Vfx`, `FontAsset` and `WorldUiPanel`; failures log themselves | each header |
| Menus and HUDs | `UiScreen`, the scene-authored `ScreenUi` component | `ui_screen.hpp`, `screen_ui.hpp` |
| Dialogue | `sdk::DialogueBox` | `dialogue_box.hpp` |
| Saves | `sdk::SaveRecord` + `write_record` / `read_record` (versioned); `write_progress` / `read_progress` for raw bytes | `progress_store.hpp` |
| To keep a path inside the project | `sdk::resolve_project_path`, `ProjectAssets::path` (never another `inside()` check) | `project_path.hpp`, `project_assets.hpp` |
| 3D in a scene game | `GameScene3D`, `sdk::set_screen_mode_3d()`, `render_or_report(screen)` | `scene_3d_game.hpp` |
| A 3D world shown at the display rate while it renders slower | `sdk::Reprojection3D` (`begin_frame`, `frame`/`render_direct`, `set_ground`), attached with `GameScene3D::attach` for map seams; `Scene3D::record`/`execute` for render-thread packets | `reprojection_3d.hpp` |

## 3D (`libs/three_d/`)

| I need… | Use | Header |
|---|---|---|
| The renderer | `sdk::Renderer3D` (one session per process, capacities fixed at creation) | `three_d.hpp` |
| A limp body outside a scene | `sdk::RagdollBody3D` (`start`, `step`, `motion`); in a scene use the `Ragdoll3D` component, and `Scene3D::start_ragdoll` to add a hit (see `collapse()` in `examples/amberwell-courtyard`) | `ragdoll_3d.hpp` |
| A 3D picture at twice its size, doubled or with softened edges | `sdk::upscale3d` and `UpscaleFilter3D`; scenes do it with `render3d.output_scale` 2 and `Scene3D::set_upscale_filter` | `upscale_3d.hpp` |
| Vector maths and culling | `vec3d_dot`, `vec3d_cross`, `vec3d_subtract`, `vec3d_normalize`, `camera_basis3d`, `Frustum3D` | `vec3d_math.hpp` |

Read [three-d.md](three-d.md) before touching anything private (Pip3D, PipCore or the hash-pinned overlays).

## Test support

| I need… | Use | Where |
|---|---|---|
| GoogleTest | `TEST(Suite, behaviour)` in `libs/world/tests`, `libs/game_scene/tests` and others | each `tests/CMakeLists.txt` |
| To count heap allocations (no-alloc tests) | `allocation_guard.hpp` + `check.hpp` (`CHECK`) | `libs/tests/support/` |
| A stub engine API for SDK tests | `api_stub.hpp` | `libs/tests/support/` |
| Editor tests | `editor/tests/check.hpp` (`CHECK`, `throws`, `TemporaryFolder`), registered with `editor_test(Name SOURCES ...)` as `Editor.Name` | `editor/tests/`, `editor/CMakeLists.txt` |

## Rules that apply to every SDK change

- **C++17 in public headers.** No exceptions in `libs/world` (device toolchains use `-fno-exceptions`; `blit_world_no_exceptions` compiles it that way).
- **Nothing per frame that belongs at load.** No allocation, file access or parsing in `render()`, `draw*()` or per-tick `update()`: prepare and reserve at load time and prove it with an allocation-guard test.
- **No double maths in hot loops.** Use `float` and integer ticks; make any `double` explicit (`-Wdouble-promotion`).
- **No lambdas required of game code.** Add a named overload or an iterator (`first_with`/`next_with`).
- **Document every public declaration** with `/// @brief` (and `@param` / `@return`) on the line above. Add a short why-comment for each magic number, or better, a named constant.
