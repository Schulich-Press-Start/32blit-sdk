---
title: Game scene
order: 70
summary: GameScene, project assets, effects (Vfx, ParticleEmitter2D, Vfx2D and disc layers), audio cues, dialogue, UiScreen and ScreenUi, Camera2D, saved progress and motion interpolation.
---

The Game scene module plays an editor project. [[sdk::GameScene]] loads the project's scenes, maps, sprites and effects into a [[sdk::World]], draws them, and runs the built-in systems each update. Your code adds the rules. The other classes on this page (effects, audio cues, dialogue, screen layouts, saves) load their data through an open `GameScene`.

Link the module with `blit_scene_game` in CMake (see [Building on Windows](../start/building.md#the-game-target)) and include `game_scene.hpp`.

| Header | Class |
| --- | --- |
| `game_scene.hpp` | [[sdk::GameScene]] |
| `vfx.hpp` | [[sdk::Vfx]], one effect played from code |
| `audio_cues.hpp` | [[sdk::AudioCues]] |
| `dialogue_box.hpp` | [[sdk::DialogueBox]] |
| `ui_screen.hpp` | [[sdk::UiScreen]], a menu layout driven from code |
| `progress_store.hpp` | [[sdk::SaveRecord]], `read_record`, `write_record` |
| `grid_walker.hpp`, `door_tracker.hpp`, `grid_navigation.hpp` | Movement helpers; see [World and scenes](world.md) |
| `scene_3d_game.hpp` | [[sdk::GameScene3D]], 3D scenes; see the [3D renderer](three_d.md) |
| `reprojection_3d.hpp` | [[sdk::Reprojection3D]], frames warped to the current camera; see [3D reprojection](../start/3d-reprojection.md) |

## GameScene

Keep one `GameScene` as a global. Open it in `init()`, update it first in `update()`, and draw it in `render()`:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;
bool scene_ready = false;

void on_scene_loaded() {
  blit::log("scene loaded, %d entities", int(game.world.size()));
}

void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  scene_ready = game.open(on_scene_loaded);
}

void update(uint32_t time) {
  sdk::GameSceneUpdate frame = game.update(time);
  if (!scene_ready || frame.paused || frame.consumed) {
    return;
  }
  // Game rules go here.
}

void render(uint32_t time) {
  blit::screen.pen = blit::Pen(20, 22, 30);
  blit::screen.clear();
  if (game.draw(time)) {
    game.draw_ui();
  }
}
```

### Opening and loading

- `open(on_loaded, startup_scene)` finds the project (see [Project layout](../start/project-layout.md#the-built-game)), reads `blit-project.json` and loads the startup scene with its map, tilesets and sprites. Both arguments are optional. It returns `false` and logs `file:line: message` when the scene cannot be loaded; `draw()` then shows that message on screen.
- `on_loaded` runs after every successful load: the first open, `travel()`, `cross_map()` and a restore. Look up entities and reset trackers there, because loading replaces every entity handle.
- Attach pools for your own components before `open()`. The constructor's argument sets the entity capacity (256 by default).
- `travel(scene, actor, arrival)` loads another scene and puts the entity named `actor` at the position of the entity named `arrival`. A failed travel keeps the current scene.
- `change_scene(scene)` loads another scene and moves nobody. Use it between 2D and 3D scenes, or to start the current scene again. A failed change keeps the current scene. See [Mix 2D and 3D scenes](../start/mixed-scenes.md).
- `preload_scene(scene)` reads and checks a scene and its art in advance, so a later `travel()` to it is fast. Retained scenes share a budget set with `set_scene_cache_budget()` (2 MiB by default).
- `last_error()` returns the most recent load, travel or effect error.

### What update does

`update(time)` runs the scene's own systems in order: it routes this update's buttons and pointer to visible `ScreenUi` layouts, then advances authored effects and any 3D attachment, unless a modal layout pauses the world. The returned [[sdk::GameSceneUpdate]] says what to skip:

| Field | Meaning |
| --- | --- |
| `activated` | The ID of a `ScreenUi` button activated this update, or empty |
| `consumed` | A layout used this update's input; skip your own input handling |
| `paused` | A modal layout is open; skip your simulation |
| `effects_error` | A live effect edit was rejected; see `last_error()` |

### Drawing

`draw(time, origin)` draws the map layers, sprites and effects in one order: larger `layer` values first, and at equal values tiles before sprites. `origin` is the world pixel shown at screen (0, 0); leave it out to draw from (0, 0). `draw_to(surface, time, origin)` draws into your own surface instead. Draw your HUD afterwards in screen coordinates.

### Looking things up

| Call | Returns |
| --- | --- |
| `position(name)`, `collider(name)` | The named entity's `Transform2D` or `BoxCollider2D`, or `nullptr` |
| `map_size()`, `map_cells()`, `map_cell_size()`, `tile_size()` | The current map's size in pixels and cells, and its cell size |
| `cell_at(position)`, `cell_center(cell)` | Convert between world positions and map cells |
| `tile_has_property(cell, name)` | Whether a cell's tiles have a property such as `solid` |
| `move_against_tiles()`, `sweep()`, `find_route()`, `grid_step()` | Movement against the map; see [World and scenes](world.md#moving-on-a-grid) |
| `tilemap()` | The loaded [[blit::Map]] for custom map queries |

These read the live scene. Call them when you need the value instead of keeping the result across loads.

## Camera2D

A [[sdk::Camera2D]] entity describes a view. It follows another entity (`follow`) or stays at its own `Transform2D`, and with `clamp_to_map` it stops at the map edges. `GameScene` never picks a camera by itself: draw through one by name.

```text
entity camera
  Transform2D x=160 y=120
  Camera2D follow=@player clamp_to_map=true
```

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

void render(uint32_t time) {
  blit::screen.pen = blit::Pen(0, 0, 0);
  blit::screen.clear();
  blit::Point origin;
  if (game.camera_origin("camera", origin)) {
    game.draw(time, origin);
  }
  // HUD in screen coordinates.
  blit::screen.pen = blit::Pen(255, 255, 255);
  blit::screen.text("Score 0", blit::minimal_font, blit::Point(4, 4));
}
```

- `camera_origin(name, origin)` computes the world pixel at the top-left of the view for the current screen size, centred on the followed entity. On an axis where the map is smaller than the screen, the map is centred.
- `draw_from_camera(time, name)` does both steps in one call.
- `draw_from_camera_scaled(time, name, work)` draws the view into a small surface of your own (for example 160x120) and scales it up to fill the screen, for chunky pixel art with a sharp HUD drawn on top.
- To place your own drawing in the world, subtract the origin from world positions.

## Project assets

Every path in a project is relative to the project root. Two calls give game code access to project files:

- `project_asset_path(path)` returns a full file path, for APIs that open files themselves, such as `InputActions::load()`.
- `project_assets()` returns the [[sdk::ProjectAssets]] service that `GameScene` uses to load images, sprites, JSON and text. It caches what it loads and refuses paths that leave the project. Its calls throw [[sdk::ProjectAssetError]] when a file is missing or invalid.

```cpp
#include "game_scene.hpp"
#include "project_assets.hpp"

sdk::GameScene game;
int level_count = 0;

bool load_level_list() {
  std::shared_ptr<sdk::ProjectAssets> assets = game.project_assets();
  if (!assets) {
    return false; // open() has not succeeded yet
  }
  try {
    std::shared_ptr<const nlohmann::json> levels = assets->json("assets/levels.json");
    level_count = int(levels->size());
    return true;
  } catch (const std::exception &error) {
    blit::log(blit::LogLevel::Error, "levels: %s", error.what());
    return false;
  }
}
```

Load assets in `init()` or `on_loaded`, never every frame. Sprites that your code assigns at runtime (rather than a scene) must be listed in `sprite_preloads` in `blit-project.json`, so they load with the scene.

## Effects

A `.vfx.json` file describes one effect: a duration, a list of layers and optional timed audio cues. A layer is a sprite (a fixed `cell` or a named `clip`), a particle emitter that draws that sprite per particle, or a disc layer. Create and preview effects in the editor's [VFX](../editor/vfx.md) panel.

### Disc layers

A disc layer has `particles` and `discs` instead of a sprite. Each particle draws one to four filled circles in order: each disc's radius is `scale` times the particle's current size (0 draws a single pixel), and its `alpha` (0 to 255) multiplies the particle's own alpha. Discs are the cheapest particles to draw.

```json
{
  "name": "Glow",
  "duration_ms": 2000,
  "layers": [
    {
      "discs": [{"scale": 2, "alpha": 60}, {"scale": 1, "alpha": 255}],
      "particles": {
        "capacity": 40,
        "rate": 20,
        "lifetime_ms": [600, 900],
        "speed": [10, 20],
        "color": [255, 220, 120, 255],
        "end_color": [255, 120, 40, 0]
      }
    }
  ]
}
```

The `particles` object holds the fields of [[blit::ParticleConfig]]; see [Particles](particles.md).

### Effects in a scene

Put a [[sdk::ParticleEmitter2D]] or [[sdk::Vfx2D]] on an entity with a `Transform2D`, and `GameScene` plays it at that position:

```text
entity torch
  Transform2D x=80 y=60
  ParticleEmitter2D asset=assets/vfx/embers.vfx.json seed=42 emitting=true
entity sparkle
  Transform2D x=100 y=60
  Vfx2D asset=assets/vfx/pop.vfx.json playing=false
```

- `ParticleEmitter2D` emits while `emitting` is true. Setting it to false stops new particles; the existing ones live out their lifetime.
- `Vfx2D` plays its effect once when `playing` changes from false to true. Set it from code to trigger the effect: `world.get<sdk::Vfx2D>(entity)->playing = true`.
- Moving the transform moves sprite layers and where new particles appear; particles already born stay where they are.
- `GameScene::update()` advances these effects; drawing never does. A modal `ScreenUi` pauses them.
- `set_effect_limits()` (before `open()`) sets how many effects may play at once (16 by default) and their memory budget. An effect started beyond the limit makes `update()` report `effects_error`.

### Effects from code

A [[sdk::Vfx]] plays one effect that your code controls, independent of scene loads:

```cpp
#include "game_scene.hpp"
#include "vfx.hpp"

sdk::GameScene game;
sdk::Vfx pop;

void load_effects() {
  if (!pop.load("assets/vfx/pop.vfx.json", game)) {
    blit::log(blit::LogLevel::Warning, "no pop effect: %s", pop.last_error().c_str());
  }
}

void play_pop(uint32_t time, blit::Point where) {
  pop.start(time, where);
}

void update_effects(uint32_t time) {
  pop.update(time);
}

void draw_effects(blit::Point camera) {
  pop.draw(blit::screen, camera);
}
```

Call `load()` after `open()`, `update()` every update, and `draw()` after the scene with the same camera origin. `start()` again restarts the effect; `stop()` ends it.

## Audio cues

An `.audio.json` file maps cue IDs to WAV files:

```json
{
  "menu_focus": "assets/menu-focus.wav",
  "menu_confirm": "assets/menu-confirm.wav"
}
```

[[sdk::AudioCues]] loads every WAV once and plays cues by ID:

```cpp
#include "game_scene.hpp"
#include "audio_cues.hpp"

sdk::GameScene game;
sdk::AudioCues sounds;
bool sounds_ready = false;

void load_sounds() {
  sounds_ready = sounds.load("assets/menu.audio.json", game);
}

void play_confirm() {
  if (sounds_ready) {
    sounds.play("menu_confirm");
  }
}
```

All cues share one channel: a new cue replaces the one still playing, without interrupting other audio. Keep cues short. A `.vfx.json` can also fire cues at set times through its `audio` and `cues` fields.

## Dialogue

[[sdk::DialogueBox]] lays out pages of text in a screen rectangle, wraps lines at spaces, and splits long pages over several boxes. Your game draws the panel behind it and decides when to advance:

```cpp
#include "game_scene.hpp"
#include "dialogue_box.hpp"

sdk::DialogueBox dialogue;

void start_talk() {
  dialogue.open(blit::Rect(16, 176, 288, 48), blit::minimal_font,
                {"The garden is open.", "Please close the gate behind you."});
}

void update_talk() {
  if (dialogue.active() && blit::button_just_pressed(blit::Button::A)) {
    dialogue.advance();
  }
}

void draw_talk() {
  if (!dialogue.active()) {
    return;
  }
  blit::screen.pen = blit::Pen(30, 40, 60);
  blit::screen.rectangle(blit::Rect(8, 168, 304, 64));
  dialogue.draw(blit::screen, blit::Pen(255, 255, 255));
}
```

`advance()` returns `next_page`, or `finished` after the last page, when the box closes. Use a fresh button press to advance, not the press that opened the dialogue. `close()` dismisses it at once.

## Screen layouts

A `.ui.json` file describes a screen layout: a canvas size, an optional font, and widgets of kind `panel`, `label` or `button`, each with an `id`, a rectangle and text. Design layouts in the editor. There are two ways to use one.

### ScreenUi: menus declared in the scene

Add a [[sdk::ScreenUi]] component to an entity, and `GameScene` handles the layout for you:

```text
entity pause_menu
  ScreenUi asset=assets/ui/pause.ui.json visible=false modal=true menu_toggles=true dim=150
```

- `menu_toggles` shows and hides the layout with the MENU button.
- A visible `modal` layout takes the D-pad and A, and `GameScene::update()` reports `paused` so your simulation can stop.
- `dim` (0 to 255) darkens what is drawn behind the layout. Smaller `layer` values draw nearer the front.
- When the player activates a button, `GameSceneUpdate::activated` holds its ID. Your code decides what it does.
- Draw the layouts with `draw_ui()` at the end of `render()`.

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

void hide_pause_menu() {
  sdk::ScreenUi *menu = game.world.get<sdk::ScreenUi>(game.world.find("pause_menu"));
  if (menu != nullptr) {
    menu->visible = false;
  }
}

void update(uint32_t time) {
  sdk::GameSceneUpdate frame = game.update(time);
  if (frame.activated == "resume") {
    hide_pause_menu();
  }
  if (frame.paused || frame.consumed) {
    return;
  }
}
```

### UiScreen: layouts driven from code

A [[sdk::UiScreen]] loads one layout that your code shows, navigates and draws:

```cpp
#include "game_scene.hpp"
#include "ui_screen.hpp"

sdk::GameScene game;
sdk::UiScreen menu;
bool menu_open = false;

void load_menu() {
  menu.load("assets/pause.ui.json", game);
}

void open_menu() {
  menu_open = true;
  menu.reset_focus();
}

void update_menu() {
  int dx = blit::pressed_dpad().x;
  int dy = blit::pressed_dpad().y;
  bool accept = blit::button_just_pressed(blit::Button::A);
  sdk::UiPointerResult result = menu.navigate(dx, dy, accept);
  if (result.activated == "resume") {
    menu_open = false;
  }
}

void draw_menu() {
  if (menu_open) {
    menu.draw(blit::screen);
  }
}
```

`navigate()` moves focus at most one step per call (horizontal wins over vertical) and returns the activated button ID. `pointer(x, y, down)` handles mouse or touch input in layout pixels. The layout is drawn centred and unscaled.

## Saving progress

`progress_store.hpp` saves named values with [[sdk::SaveRecord]], or raw bytes with `read_progress` and `write_progress`. Save IDs that mean something to your game, such as a checkpoint name, and restore them with `travel()`. See [Saving progress](../start/saving.md).

## Motion interpolation

With `"motion_interpolation": true` in `blit-project.json` (or `set_motion_interpolation(true)`), `GameScene` draws sprites and cameras between the positions of the last two updates, which makes movement smooth at any render rate. Call `reset_render_interpolation()` after teleporting an entity within a scene. For your own drawing, `sample_render_transform()` returns the interpolated pose. See [Frame pacing and render settings](../start/frame-pacing.md).
