# 32blit SDK coding conventions

Use this when adding something that the Pong tutorial does not cover. These are conventions for writing game code against the SDK, not a complete API listing. Use the [Editor Guide](../editor/README.md) for UI steps, [Tools](Tools.md) for asset packing and the development CLI, and Doxygen for signatures and overloads. [Team Pong](../examples/team-pong/pong.cpp) is a small working reference.

## Game loop, input, and units

| Callback | Put here | Keep out |
|---|---|---|
| `init()` | Screen mode, custom component pools, `game.open()` | Work that must repeat each tick |
| `update(uint32_t time)` | Input, movement, AI, collision, scoring, animation state changes | Drawing or reopening asset files every tick |
| `render(uint32_t time)` | Clear, draw map layers, entities, then HUD | Advancing physics or scoring based on how often the screen redraws |

The SDK schedules updates every `blit::update_interval_ms` (**10 ms**). The callback's `time` is a timestamp in milliseconds, not a delta. If a speed is in pixels per second, multiply it by `blit::update_interval_ms / 1000.0f` per update. Keep positions as floats so fractional movement accumulates; convert to pixels at drawing time. In the examples, screen origin is top-left, x increases to the right, and y increases downward. Name tile coordinates `cell` and use world pixels for positions, dimensions, and offsets.

Native SDL wakes for fixed 10 ms updates and independent rendering deadlines (60 Hz by default). Late wakeups coalesce; `blit::tick` still performs elapsed fixed 10 ms updates, and missed render slots do not produce catch-up drawing. `[SLOW]` now means measured completed-frame work or an active user callback exceeds 16.6 ms; `[FROZEN]` requires an active user callback stalled for at least one second. Redraw acknowledgement, presentation and debugger polling are outside those work markers, so a pending wake token alone is not a slow/frozen condition. Callback timings are elapsed wall time, including preemption inside the callback, not thread CPU time. Title changes are sent only on status transitions.

```cpp
// From inside update(): separate held movement from a one-shot action.
const float update_seconds = blit::update_interval_ms / 1000.0f;
const int direction = blit::held_dpad().y;
paddle_y += direction * paddle_speed * update_seconds;
if (blit::button_just_pressed(blit::Button::A)) serve();
```

`paddle_y`, `paddle_speed`, and `serve()` are game-owned state and behavior. Use held input (`blit::button_held`, `blit::held_dpad`, `blit::held_direction`) for movement and newly pressed input (`blit::button_just_pressed`, `blit::pressed_dpad`) for actions such as serving or opening a menu. `blit::held_direction()` returns one `blit::Direction`, with left and right winning a diagonal. `blit::wrap_choice(current, delta, count)` moves a menu cursor and wraps at both ends.

For timed phases (a notice that disappears after two seconds, a battle intro), keep a `blit::PhaseTimer` from `engine/phase_timer.hpp`: call `start(time)` when the phase begins and test `after(2000, time)` each update. It needs no callbacks and stays correct when the millisecond clock wraps.

### Wall-clock time

For calendar time, include `32blit.hpp` and call `blit::get_wall_clock(int64_t &unix_seconds)`. On success it returns `true` and writes whole Unix seconds since 1970-01-01 00:00:00 UTC, without applying a local time zone. On failure it returns `false` and leaves the output unchanged. Always check the return value and choose a fallback appropriate to the game; don't substitute uptime for a date or time of day.

The SDL port reads the host system clock, which can jump when adjusted and is not affected by editor pause or stepping. The bundled STM32, Pico, and standalone Linux ports do not provide a wall clock through this API. Use `blit::now()` and the update timestamp for game timing instead.

This is an optional HAL capability added in firmware API 0.3. Existing apps remain compatible with updated firmware; new device builds require API 0.3 under the normal firmware version checks, even on devices where the clock is unavailable.

## Entities, components, and game rules

- An entity is a handle, not a pointer. Check the result of `world.create()` or `world.find()` and don’t retain component pointers across removal or scene reload. `world.get<T>()` returns `nullptr` when the entity does not have that component.
- Register a custom data type once using `SDK_COMPONENT`. Attach a `ComponentPool<T>` to the `World` before loading a scene that uses it. Budget capacity for both the world and its pools; do not assume registration creates storage.
- Use `world.each<A, B>(...)` for systems that need both components. Update fields inside the callback, but create, destroy, add, and remove after the query completes. Don’t depend on query order.
- Author repeatable values on a prefab. Instance overrides beat prefab values, which beat C++ defaults. Keep transient state such as score or current velocity in gameplay code unless you deliberately need to serialize it.
- `Transform2D` gives an entity's position, `Sprite` selects artwork and a clip, and `BoxCollider2D` gives its axis-aligned shape. `GameScene` draws sprites; game code decides what happens when two shapes overlap.

For example, put the type in `paddle.hpp` and register it in one `paddle.cpp`:

```cpp
// paddle.hpp
struct PaddleDrive {
  float speed = 170.0f; // pixels per second
  bool computer = false;
};

// paddle.cpp
#include "paddle.hpp"
#include "registry.hpp"
SDK_COMPONENT(PaddleDrive, speed, computer);
```

Compile that registration into both the game and the registry exporter (`blit_component_metadata`). Rebuild and refresh `registry.json` after adding or changing reflected fields; otherwise the editor may not offer the new type. See [Pong’s CMake setup](../examples/team-pong/CMakeLists.txt) for the complete wiring.

Use `char[sdk::path_field_size]` (`path` in the registry) for project-relative paths such as `Door.scene`. It holds up to 63 UTF-8 bytes, plus the terminator. Use `/` between nonempty components; absolute paths, `.` and `..` components, backslashes, colons and control characters are not allowed. Set an authored field to `""` to clear its path, including an inherited value. Use `char[sdk::string_field_size]` (`string`) for short text such as entity and clip names, which still hold up to 23 UTF-8 bytes.

## Playing a desktop scene

Include `game_scene.hpp` in a game built with `blit_scene_game`. This is a complete game that displays the startup scene; its empty `update()` is intentional because it has no gameplay rules:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

// Open the starting scene in a 320 by 240 window.
void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  game.open();
}
// Run game rules each tick; the starter scene has none yet.
void update(uint32_t) {}
// Clear the background, then draw the scene and its current animation frames.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(20, 22, 30);
  blit::screen.clear();
  game.draw(time);
}
```

- `open()` reads `scene` from `blit-project.json`. It attaches the built-in component pools, expands includes/prefabs and loads the artwork. `open(start_round)` also calls `void start_round()` after each successful authored load, including a bridge `load_scene`. Attach any custom pool to `game.world` **in `init()`, before `open()`**. The default entity capacity is 256; pass a capacity to the constructor to change it.
- Look up scene entities only after `open()` succeeds, not before it. Cache an entity handle in the `on_loaded` callback when it must be rebound after reload, then fetch its component through `world.get<T>(handle)` during updates. Loading the scene does not update a component pointer obtained earlier.
- These APIs describe this SDK source checkout, including BTMP v3 and `ParticleEmitter2D`, not older installed test kits. Build the game, editor, generic preview player and exported registry from the same SDK revision. `game.scene_runtime()` is available in this checkout; use its active prefab catalogue only after `open()` succeeds. If an older header lacks an API, update the matching SDK/player rather than adding declarations by hand.
- Use the editor's **Run** for rules implemented in your C++ `update()`. **Preview** launches the generic saved-data preview and does not compile or execute the project's `game.cpp`; save/discard pending authoring drafts before launching it.
- `draw(time)` draws native map layers, sprites and authored effects in one world order. Larger layer values draw first; ties use map document order before entities, and each entity paints its Sprite, ParticleEmitter2D, then Vfx2D. New sprites/effects default to `0`, tile layers to `1`. Layer edits take effect on the next draw. A map is optional; failed reload preserves the previous world, art and effect state.
- `draw(time, camera)` takes a **projected pixel** origin: the point shown at screen `(0,0)`, even when clipped. Map art, sprites and effects use that same origin. Draw the HUD afterward in screen coordinates.
- `draw_from_camera(time, "camera")` selects a named `Camera2D`. It projects the followed Transform2D point (or the camera's own transform), then clamps to the signed projected map bounds by default; on an axis where the map is smaller than the view, the map is centred instead. `camera_origin(name, origin)` resolves without drawing; ordinary `draw(time)` never selects a camera automatically. For pixel art, `draw_from_camera_scaled(time, "camera", work)` draws into your small `work` surface and scales it up to fill the screen, so a HUD drawn afterwards stays sharp.
- `tilemap()` borrows the active native map until replacement. `map_size()` gives projected bounds size; use `tilemap()->pixel_bounds()` for its signed origin. `map_cell_size()` returns independent logical cell width/height; `tile_size()` is the legacy width convenience. `map_cells()` gives the map's columns and rows, `cell_at(position)` the cell under a Transform2D, and `cell_center(cell)` a cell's middle in world pixels (`sdk::grid_cell_center` and `sdk::grid_neighbour` do the same without a scene). `tile_has_property(cell,"solid")` takes signed **cell coordinates**, checks every layer's base native reference and honors overrides, including solid empty cells.
- `GridNavigation` (`grid_navigation.hpp`) finds a shortest four-direction route in **cell coordinates** (`blit::Point`). Size its workspace with `navigation.resize(cells.w, cells.h)` using `game.map_cells()` after each load, then call `game.find_route(navigation, start, goal)`, which avoids cells with the `solid` property (pass another property name if needed). The path includes both endpoints or is empty if unreachable; a new search or resize replaces it. Searches reuse the buffers. For custom walkability (for example clearance for larger actors), call `navigation.find(start, goal, walkable)` with your own function.
- `game.move_against_tiles(position, collider, blit::Vec2(dx, dy))` explicitly moves the box against the `solid` property across all map layers and blocks map edges. Pass a different property or `false` for `block_edges` when your game needs it. The result gives `moved`, `hit_x`, and `hit_y`; use the direction of the requested movement to distinguish a floor from a ceiling. The sweep stops at the first crossed solid face on each axis. It does not resolve initial overlaps or report actor contacts. For custom tile storage, include `tile_movement.hpp` and call `sdk::move_against_tiles` with a grid size and a cell predicate, as the platformer does.
- For an overworld hero, include `grid_walker.hpp` and keep one `sdk::GridWalker` per actor. Call `walker.place(game, "player")` from `on_loaded`, and `walker.update(game, "player", blit::held_direction())` each update. It steps one cell at a time against `solid` tiles, walks off the map edge into a connected map, and returns the actor to its cell if that map refuses it. Set `cell_size` for walk cells larger than the tiles (16 px cells over 8 px tiles are blocked by any solid tile inside), and `hold_until_released` so an actor that arrives beside a door does not walk straight back through it. `sdk::set_walk_clip(sprite, walker.state)` names the clip after the facing (`left`, `left_idle`, ...).
- Include `grid_step.hpp` for lower-level tile-locked movement. Keep a `GridStepState` per actor and call `grid_place()` after loading, travelling, or otherwise moving the actor outside the stepper. Call `game.grid_step(state, "hero", direction, step_ms)` each update, or `sdk::grid_step()` with your own grid size, walkability function, and elapsed milliseconds. A request starts at most one step, and a held direction can start another after landing. The step interpolates to an exact cell-centred position; a reversal cannot interrupt it. Blocked requests update `facing` without moving.
- `game.position("hero")` and `game.collider("hero")` return pointers, or `nullptr` if the name or component is missing. Fetch them when needed rather than storing them across reloads. `sdk::bounds(*position, *collider)` yields `{left, top, right, bottom}` in world pixels. `sdk::overlaps(a, b)` requires positive overlapping area; `sdk::center_y(a)` gives the vertical midpoint. No helper changes speed, scores, or positions for you. To visit every entity with a component without a callback, write `for (sdk::Entity e = game.world.first_with<PaddleDrive>(); e; e = game.world.next_with<PaddleDrive>(e))`.
- Doors are built in: put `Door` (destination `scene` and `arrival` marker) and a `BoxCollider2D` on each doorway. Include `door_tracker.hpp`, keep one `sdk::DoorTracker doors(game.world)`, call `doors.reset("player", door_mask)` from `on_loaded`, and after movement `if (const sdk::Door *door = doors.entered()) game.travel(door->scene, "player", door->arrival);`. Arriving inside a door does not fire it until the actor leaves and walks back in; a door without a scene or arrival is never reported. A project from before this that registers its own `Door` must delete it: a second component with the same name is refused, and `GameScene::open()` then fails with one logged error naming it.
- Include `overlap_tracker.hpp` and construct `sdk::OverlapTracker` with your `World` once for other contact rules. Call `update(actor, filter)` after movement: it returns `Enter` on the first overlapping sample, `Stay` on later samples, and `Exit` when contact ends (including removal). The optional filter selects candidate entities. Handle events after the query; an exit can refer to a stale handle, and the returned events are only valid until the next `update()` or `reset()`. This is not swept detection. To ignore overlaps already present at scene load, `reset()` and sample once without handling those initial events, as `DoorTracker` does.
- `BoxCollider2D::category` is an index from 0 to 31, not an event or a render layer. `BoxCollider2D::mask` is the set of categories that box detects (default: all). Build a query mask with `collision_bit(index)` and combine bits with `|`. `OverlapTracker::update(actor, mask)` and `sweep_entities(world, box, delta, mask, ignore)` filter targets before geometry; `OverlapTracker::update(actor)`, `sweep_entities(world, mover, delta)` and `GameScene::sweep(mover, delta)` use the actor's own mask. The observer's category doesn't have to agree. A category outside 0 to 31 matches no query.
- `game.sweep(box, delta, mask, ignore)` returns `None`, `Entity`, or `Tile`, a hit fraction of the requested travel in `[0, 1]`, and an entry normal. It checks solid tiles separately from the entity mask; pass `false` for `solid_tiles` to exclude them. Tiles win exact ties, map edges do not block, and an initial overlap returns fraction `0` with a zero normal. Neither movement nor damage happens automatically. Targets are sampled at their current positions, not swept along their own paths.
- `game.travel("scenes/shed.scene", "player", "from_garden")` explicitly loads the destination and sets the destination player’s `x` and `y` from the named arrival. Both names must resolve to destination entities with `Transform2D`. A failed travel keeps the current world and artwork; successful travel replaces entity handles and calls the scene-loaded callback after positioning the actor. Call it outside world queries. Colliders and game-defined components never initiate travel on their own.

## Named input actions

Include `input_actions.hpp` (every port builds it). Keep a `sdk::InputActions` map on the game thread, get a handle with `action("jump")` during setup, and call `update()` once at the start of each game update. Query `down(handle)` for held input or `pressed(handle)` / `released(handle)` for transitions. An action reads its fallback button until a key or controller binding replaces it; with several bindings it stays held until all are released. This doesn't change `blit::buttons`.

Actions are data first: author them in `assets/input.bindings` (the editor's **Input** panel adds, renames and deletes them) and name them in code only to read them. Call `load(path)` at startup; after `GameScene::open()`, use `game.project_asset_path("assets/input.bindings")` to locate the file under the active project or packaged data root. A successful load replaces the file's bindings and fallbacks without invalidating handles, and registers every action the file names, so `action("jump")` before or after the load reads the same action. A missing or invalid file logs an error, returns `false`, and leaves the map unchanged. Every port loads the file: fallback rows apply everywhere, so a device's button layout can be remapped without code, while key and gamepad rows apply only on the desktop SDL port (other ports skip them). `bind(handle, device, name)` adds a key or gamepad binding in code and returns `false` off the SDL port.

The format is one row per line; comments are whole lines starting with `#`:

```
# the 32blit button jump reads on every device
jump fallback A
# SDL scancode names (physical key positions); repeat the action to add an alternative
jump keyboard Space
jump keyboard Left Shift
# SDL controller button names, such as a or dpleft
jump gamepad a
# an action without a fallback button
photo fallback none
```

Fallback buttons are `blit::button_names` names (`DPAD_LEFT`, `A`, `MENU`, `L`, ...), case-sensitive; key and controller names are not. Each action has at most one fallback row; a second one, an unknown button or an unknown name rejects the whole file. Files without fallback rows load as before.

An action's fallback comes from the file's fallback row, otherwise from code, otherwise there is none. Code fallbacks are optional: `action("jump", blit::Button::A)` sets one, and so does `action(declared)` for an action declared in a `const sdk::InputActionInfo` table registered with `SDK_INPUT_ACTIONS(table)`. Without them, a game whose file cannot load reads no buttons, so keep code fallbacks if it must stay playable then. Compile such a table into the game and pass its source to `blit_component_metadata` too; `registry.json` then lists each declared action and its code fallback under `actions`, and the editor shows them next to the file's actions, marking where each fallback comes from and noting a file fallback that replaces a different code fallback.

`input_bindings.hpp` holds the names every tool shares: `blit::button_names` (next to the `Button` enum) for fallbacks, `sdk::parse_binding_line()` for rows, and `sdk::physical_names()` for the key and controller names SDL accepts. `load()` and the editor both use them, so a new `Button` needs only a new `button_names` entry.

Garden Walk is data first: `game.cpp` lists only the action names, and `assets/input.bindings` gives each its fallback button, keys and controller buttons. Change `route keyboard Z` to `route keyboard K`, or `route fallback A` to `route fallback Y` to remap the device button, then relaunch. No C++ changes are needed.

## Authored screen-space UI

Include `ui_screen.hpp` in a scene game. Load a `.ui.json` with `load("assets/menu.ui.json", game)` after opening the project. Like `AudioCues`, `Vfx`, `FontAsset` and `WorldUiPanel`, a failed load logs one error, keeps the previous content, and leaves the reason in `last_error()`. The file defines the canvas size, paint order, widget bounds, text, and optional initial button. The canvas is centered at its authored pixel size. Draw it with `draw(screen)` after the world so it doesn't scroll with the camera. `blit::draw_outline(screen, rect, pen, thickness)` draws a border inside `rect`; `blit::draw_frame(screen, rect, border, fill, thickness)` fills inside that border, for menu and dialogue panels. Both keep the screen's pen and clip.

Omit `font` to use `blit::minimal_font`, or set `"font": "assets/menu.font"` to use a packed 32blit font for all labels and buttons. The font path is relative to the project root, not to the layout; an invalid or missing font rejects the load and keeps the previous screen.

Set `"wrap": true` on a label or button to wrap to its inner width. Authored line breaks are preserved, and words wider than a line split at glyph boundaries. The runtime prepares line breaks when the layout loads. Text still clips to the widget rectangle; wrapping does not resize the widget or change focus navigation. Omit the option to keep authored lines as-is.

For custom drawing, include `font_asset.hpp` and keep a `sdk::FontAsset` alongside the code using it. Call `load("assets/menu.font", game)` after opening the project, then pass `asset.font()` to `screen.text`. Check the load result (`last_error()` holds the reason; the failure is also logged), and keep the asset alive and unchanged while using the returned font view. The loader reads raw `FONT` blobs from the 32blit toolchain, with nonzero cell dimensions and glyph slots covering space (`0x20`) through DEL (`0x7f`), not PNG or TTF source files.

Each widget has an optional integer `layer` (default `0`). Larger layers draw first, so lower layers appear in front. Within a layer, later widgets draw over earlier ones. Layer changes don't alter controller focus order.

The optional `style` object overrides `fill`, `border`, and `text` independently with `[red, green, blue, alpha]` arrays of integers from `0` to `255`. Omit a key to use the widget's default. Panels do not draw text, and the focused button outline takes precedence over its custom border.

When opening the menu, call `reset_focus()`. Pass directional and accept press edges to `navigate(dx, dy, accept)` while the menu is open. Only visible, enabled buttons can receive focus; an unavailable initial button falls back to the first eligible one in authored order. The SDK moves focus at most once, with horizontal input taking precedence, and returns the activated button ID. Your game decides whether to suspend gameplay, close the menu, or act on that ID. Garden Walk is a working example.

### Scene-authored menus (`ScreenUi`)

A scene can declare full-screen menus and HUDs itself with the built-in `ScreenUi` component, so the editor, **Preview** and custom games show the same thing without loading code:

```text
entity pause_menu
  ScreenUi asset=assets/ui/pause.ui.json layer=-10 dim=150 visible=false modal=true menu_toggles=true
```

`asset` names a `.ui.json` layout; `GameScene` validates and prepares every layout named by placements and prefabs before the scene loads, so a missing or invalid layout fails the load and keeps the previous scene. `visible` shows it, `layer` orders several layouts (smaller is nearer the front, as for `Sprite`), and `dim` (0–255) darkens everything already drawn behind it. Each update, call `game.update(time)` first; it routes this update's input to the layouts. Call `game.draw_ui()` last in `render`:

- `menu_toggles` layouts show and hide with MENU, resetting focus when shown.
- The front visible `interactive` layout takes the pointer; a `modal` one also takes the D-pad and A, and consumes all input.
- The result's `activated` is a button ID for your game to act on, `consumed` means skip this frame's world input, and `paused` means a modal layout is visible: skip your simulation. `game.update(time)` already holds effects and the 3D clock while paused.

Edit `visible` and the other fields at runtime through `world.get<sdk::ScreenUi>(entity)`; switching `asset` works only between layouts the scene already names. The scene-game template (and so the generic preview player) routes input, pauses 3D behind modal layouts and logs activated IDs. For a custom loop, `update_ui()` and `update_ui(ScreenUiInput)` run only the input step, and the HAL-free `ScreenUiStack` provides the same behavior for tools and tests.

## Dialogue boxes

Include `dialogue_box.hpp` in a scene game and keep a `sdk::DialogueBox` for the conversation. Open it with a screen-space text rectangle, a 32blit font, and pages in speaking order:

```cpp
#include "32blit.hpp"
#include "dialogue_box.hpp"

sdk::DialogueBox dialogue;

bool start_conversation() {
  return dialogue.open({16, 176, 288, 48}, blit::minimal_font,
                       {"The garden is open.\nPlease close the gate behind you.",
                        "The path to the fountain starts just beyond it."});
}

bool update_dialogue(bool advance_pressed) {
  return advance_pressed && dialogue.advance() == sdk::DialogueBox::AdvanceResult::finished;
}

void draw_dialogue() {
  dialogue.draw(blit::screen, blit::Pen(255, 255, 255));
}
```

`open()` copies the text, preserves explicit line breaks, wraps at spaces when possible, and splits overlong words when necessary. Overflow goes onto additional display pages without scaling the font. Each authored page starts on a fresh display page. An invalid setup (such as no pages or a box too small for its text) leaves any current dialogue unchanged. The font's glyph data must stay valid while the box is open.

Use a fresh press edge to advance, not held input or the same press that opened the dialogue. Advancing past the last page returns `finished` and makes `active()` false. Call `close()` to dismiss it without advancing. Draw it after the world and after any panel artwork. Drawing only paints text, is clipped to the text rectangle and surface clip, and doesn't change the current page.

## Authored audio cues

A `.audio.json` file maps cue IDs to project-relative WAV paths. After `GameScene::open()`, call `AudioCues::load("assets/menu.audio.json", game)` from `audio_cues.hpp`. Short WAVs are preloaded as 22050 Hz signed mono PCM; `play("menu_focus")` replaces the previous cue on one shared voice without interrupting the synth. Check `last_error()` if a call fails. Game updates choose when to play sounds. SDL retains its supported WAV formats and conversion. Native output accepts unsigned PCM8 or signed PCM16LE, mono or stereo, at 8000–192000 Hz; stereo channels are averaged and rate conversion uses nearest-neighbour sampling during load. Each WAV input and the total prepared PCM are limited to 16 MiB. Native preparation needs no live device. The native backend must call `AudioCues::set_native_output_available(true)` after opening output and `false` before closing it; playback fails until output is available. Native playback and PCM generation must be serialized on the game thread. Cues bypass synth master volume.

## Authored visual effects

Each `.vfx.json` defines one named, one-shot effect. Save this example as `assets/fountain-pop.vfx.json` in Garden Walk, which already provides both sprite sheets and the audio descriptor:

```json
{
  "name": "Fountain Pop",
  "duration_ms": 700,
  "layers": [
    {"sprite": "assets/gardener", "cell": 0, "x": -6, "y": -7},
    {"sprite": "assets/fountain", "clip": "flow", "x": 0, "y": -12, "start_ms": 120, "clip_offset_ms": 180}
  ],
  "audio": "assets/menu.audio.json",
  "cues": [{"at_ms": 0, "cue": "menu_focus"}, {"at_ms": 350, "cue": "menu_confirm"}]
}
```

- `name` is a nonempty single-line label of at most 256 UTF-8 bytes. `duration_ms` is the effect's lifetime (1–3,600,000 ms).
- `layers` is optional and lists up to 64 sprites in paint order: the last layer draws on top. `sprite` is a project-relative `.sprite.json` stem, just like `Sprite.asset`. Each layer picks either a zero-based atlas `cell` or a named `clip`. A clip honors its existing frame durations and loop setting; a non-looping clip holds its last frame.
- `x` and `y` default to zero and locate the frame's top-left in whole pixels relative to the effect origin (−32,768 to 32,768). `start_ms` defaults to zero and must precede `duration_ms`. Once visible, the layer draws until the effect ends. For a `clip`, `clip_offset_ms` starts sampling partway through that animation; it defaults to zero (0–3,600,000 ms).
- `audio` is a project-relative `.audio.json` path; it is required only when `cues` has entries. Each of up to 256 timeline entries binds a `cue` ID to `at_ms` (0 through `duration_ms`, inclusive). Entries fire in time order, breaking ties by authored order. SDL and native output use one shared cue voice, so a new cue replaces the one still sounding.

Keep a `sdk::Vfx` from `vfx.hpp` as game state. Call `effect.load("assets/fountain-pop.vfx.json", game)` after `GameScene::open()` and check the return value and `last_error()`. Loading preloads and validates the referenced art and audio; a failed replacement leaves the previous effect loaded. Native effects can prepare audio without a live output device; playing their cues requires the backend to enable native audio output.

Call `effect.start(time, {world_x, world_y})` on a gameplay event and `effect.update(time)` on every update, using the engine's monotonic millisecond timestamp. Start fires zero-offset cues; subsequent updates fire each crossed cue once even if a frame was skipped. Call `effect.draw(blit::screen, camera_origin)` after drawing the scene with that same camera origin. Drawing and updating do not load files. Restart starts a new run at zero; `stop()` stops drawing and cancels pending cues without cutting off a cue that has already fired.

For a runtime smoke check, trigger the example at a visible world position on a press edge. The gardener appears immediately with the first cue, the fountain appears 120 ms later already sampling the second clip frame, and the second cue fires once at 350 ms. Both layers disappear at 700 ms. Trigger it again to check restart; call `stop()` before 350 ms to check that the second cue is canceled.

### Scene-authored emitters and compositions

The built-ins use the same `.vfx.json` descriptor, shared immutable images/recipes, and independent playback state:

```text
entity torch
  Transform2D x=80 y=60
  ParticleEmitter2D asset=assets/embers.vfx.json seed=42 layer=0 emitting=true
entity sparkle
  Transform2D x=100 y=60
  Vfx2D asset=assets/pop.vfx.json layer=-1 playing=false
```

Use a particle-containing composition for `ParticleEmitter2D`; there is no second particle file format. `emitting=false` cancels future births (including delayed layers) while existing particles drain. Setting it true again, or changing the seed while emitting, restarts that emitter. `Vfx2D.playing=false` stops the entire composition; a false-to-true edge restarts it. Natural completion releases its playback slot without repeatedly restarting a true component. Moving Transform2D moves normal sprite layers and future births, never previously born particles. The transform is logical map pixels; emitter speed/size/forces are presentation pixels, not projected collision motion. See [Particles](Particles.md) for all recipe fields and direct `blit::ParticleEmitter` code usage.

`game.update(time)` advances effects once per simulation update; drawing never advances them. While a modal ScreenUi pauses the world it holds the effects clock so Resume does not age them through the pause. A rejected live edit sets the result's `effects_error`, is logged once, and leaves `last_error()` set. Custom loops call `game.update_effects(time)` and `game.reset_effects_clock(time)` themselves. Engine timestamps may wrap normally.

Configure `game.set_effect_limits({16, 8 * 1024 * 1024})` before loading to choose the maximum simultaneous playback slots and retained playback-byte ceiling. Those are the defaults, **not** a World-sized emitter allocation or an unconditional 8 MiB allocation. Empty scenes allocate no effect pools. Dormant/finished components retain only trigger metadata and consume no active slot. Prepared slots reserve the maximum per-layer particle/layer/cue capacity across that scene and its prefab catalogue; recipes and images are shared. `effect_playback_bytes()` reports retained slot/binding capacity (excluding allocator bookkeeping and shared asset ownership), and `active_effect_playbacks()` reports occupied slots.

Scene load/restore rejects insufficient slot or byte limits before replacing the current world. Live spawns, asset edits or simultaneous starts that exceed the prepared bank make `update_effects` return false with `last_error()` **before advancing any effect**. No player is evicted, no recipe is silently reduced, and no files/pools are loaded during playback. Undo/remove the rejected edit or reload with suitable limits; reset the effects clock while handling a paused/rejected frame, then resume. A successful subsequent update clears that effects diagnostic. Live asset switches must select a descriptor already named by the scene or its prefabs; new paths require reload.

For code-owned independent compositions, prepare once with `Vfx::prepare(path, game.project_assets(), error)`, retain its `shared_ptr<const VfxAsset>`, and `load(prepared)` into each player before gameplay. A bounded reusable bank calls `reserve(catalogue)` per chosen slot during preparation, checks `reserve_byte_cost`/actual `playback_byte_cost`, and then rebinds prepared assets without frame-time allocation. Keep using `load(path,game)` for a single explicitly loaded game-owned effect.



## Saving progress

Use `progress_store.hpp` for game-owned payloads. `write_progress(filename, payload, error)` writes a complete replacement under the HAL save directory. `read_progress(filename, max_bytes, payload, error)` bounds the read and distinguishes `loaded`, `missing`, and `error`. Supply a single portable filename, not a path. These calls are synchronous; use them at checkpoints or in menus, not per frame. For named values, use `sdk::SaveRecord record("my-game", 1); record.set("checkpoint", "shed"); write_record("my-game.sav", record);` and `read_record(filename, record)`. Values may contain spaces, quotes and line breaks; numbers use `set(key, int)` and `number(key, value)`. A file from another game id or a newer version is an error, and `saved_version()` tells you which older version to migrate. Both functions log failures themselves.

Version and validate your payload before applying it. Garden Walk saves a stable checkpoint ID and maps it back to an authored scene and arrival marker with `GameScene::travel`. It does not save entity handles or coordinates. Moving the marker changes where the checkpoint restores without invalidating the saved ID; a missing destination leaves the current scene intact.

## Optional 3D rendering

Load `libs/three_d` with `find_package(32BLIT CONFIG REQUIRED COMPONENTS ThreeD)` and link `Blit3D`. Include `three_d.hpp`; consumers remain C++17. Pip3D/PipCore headers, macros, shader patch and C++20 compilation stay private. Ordinary 2D package loads do not fetch or build these dependencies.

Call `sdk::set_screen_mode_3d()` in `init()` to select an RGB565 screen at the compiled render size; it logs and returns `false` if the port can't. Draw with `game3d.render_or_report(screen)`, which logs a render error once per change and draws its text (default at (8, 40)); `render(surface, error)` remains for custom handling. `GameScene::update(time)` now advances and pauses `GameScene3D` itself. `vec3d_math.hpp` provides `vec3d_dot/cross/subtract/normalize`, `camera_basis3d` and `Frustum3D(camera).intersects_box(min, max)` for culling.

See [3D performance engineering](3DPerformance.md) for retained optimization invariants, headless regression/benchmark commands, measurement interpretation and the vendor/device bring-up checklist.

Create an `sdk::Renderer3D` with explicit mesh/texture/instance capacities and a geometry/texture payload budget. Only one session may be active per process; a second factory call returns `Error3D::SessionActive`. Use it on one thread. Destroying the session releases its resources; `clear()` invalidates all resource and instance handles without releasing the session.

`create_mesh` copies triangle-list positions, normals, UVs and indices. `create_texture` copies SDK RGB565 pixels (red in the low five bits); dimensions must be powers of two, at most 2048. `Texture3DView::alpha` optionally supplies an independent 8-bit coverage plane for billboards, preserving opaque black and every RGB565 colour. Null coverage costs two bytes/texel; supplied coverage costs three. Same-size `update_texture` preserves the creation format and allocates nothing. Instances and billboards share textures; destroy both before their referenced texture. Empty mesh-instance texture handles select untextured geometry. Check every result and `Error3D`; stale/foreign handles and resource-in-use mutations are rejected without replacement.

Transforms use finite position, positive scale and a finite nonzero XYZW quaternion, normalized at assignment. Perspective cameras require a nonzero viewing direction, a nonparallel up vector, FOV 1–179 degrees, near plane at least 0.001 and far plane at least near + 0.1; invalid values are rejected rather than silently clamped. One directional light, four point-light slots and four spot-light slots (`set_spot_light`) are available; intensity zero disables a slot. Spot lights are added to finished opaque pixels from their depth, so they need no extra vertices, reach `Unlit` meshes and cast no shadows.

Ground shadows are opt-in: enable `Renderer3D::set_cast_shadows` on mesh instances and configure `set_directional_shadows` with `DirectionalShadow3DValue` (`enabled`, horizontal `plane_y`, `opacity`, RGB `color`). The directional light must point downward. Saved scenes use `MeshRenderer3D.cast_shadows` and directional `Light3D.cast_shadows`, `shadow_plane_y`, `shadow_opacity`; their default is off. Projection and screen clipping precede rasterization, and opaque foreground/cutout depth still occludes the projected footprint. Instance caches are prepared outside rendering and remain independent for shared/chunked meshes. These are horizontal-plane projections, not shadow maps: no point-light shadows, arbitrary receivers or Sprite3D casters.

Round shadows (`Renderer3D::set_round_shadows`, `RoundShadow3DValue`) are soft discs on a given surface, independent of lights and caster geometry. They are drawn after directional shadows and before cutout billboards, water, sky, fog, alpha billboards, particles and weather, with the same receiver depth test as directional shadows, so a disc stops at the edge of its surface, and they never write depth. Under reprojection they are part of the warped picture and move with the ground. Values are copied and stay until the next call; at most `Config3D::max_round_shadows`. `find_round_shadow3d` (`round_shadow_3d.hpp`) places one from a single downward query supplied by the caller. `RoundShadow3D` (`visible`, `radius`, `opacity`, `max_height`, `feet_y`, `collision_mask`) requires `Transform3D` and runs on the same function: one ray per visible component per drawn frame against the `Collider3D` table, skipping the entity's own collider and any collider the ray starts inside. No ground within `max_height` means no shadow. `ScenePacket3D::round_shadows` carries the placed values, so every `Reprojection3D` mode draws them.

A painted sky (`Renderer3D::create_sky_picture`, `Sky3DValue::picture`) is a panorama at infinite distance, drawn where no opaque mesh or cutout billboard wrote depth, before water. Its width is a power of two from 16 to 2048 and its height half of that, or a quarter for only the part above the horizon. The environment does not hold a reference: destroying the picture takes it out. `create_sky_picture` also stores average colours in `top`, `middle`, `horizon` and `ground`, which fog and water then use. `create_cloud_shape` turns the brightness of an image into a repeating 64x64 shape for `Sky3DValue::cloud_shape`, with the same rule for references.

`render(surface, error)` clears and draws a complete image into a caller-owned, two-byte-aligned RGB565 Surface with pixel stride 2, an even row stride and dimensions exactly matching `render_width()`/`render_height()`. It ignores the Surface clip and does not own the display HAL. Draw ordinary SDK text/HUD afterward. Meshes, textures, caches and instance slots are prepared outside the frame path; render does not load assets. The resource budget covers packed geometry/texture payload, not renderer buffers, instance caches, temporary packing storage or total RAM. With exceptions disabled, underlying STL heap exhaustion can still be fatal.

Choose one compile-time profile per executable: `BLIT3D_WIDTH/BLIT3D_HEIGHT` = 160/120, 320/240, 480/272 or 640/480, and `BLIT3D_BANDS` dividing the height with at least nine rows per band (the default eight bands suit all four). A project selects its profile with `"render3d": {"width": 480, "height": 272}` in `blit-project.json`; that saved choice overrides stale `-D`/cache values, while omitting it keeps the build default. Explicit choices launch the matching generic player from the platform's `preview_profiles["WxH"]` (no fallback to `preview_exe`), and the editor passes `--panel WxH`. A game that links `Blit3D` opens at its own screen size without the option: `libs/three_d/CMakeLists.txt` compiles that size into the game for the desktop runtime, and 320x240 stays the smallest default. The hash-pinned `RasterSafety498ceee4.cmake` copy fixes signed 16.16 edge-slope overflow in the mesh rasterizers at the larger widths. Larger profiles use more renderer memory outside the resource budget; physical-board frame rates remain unmeasured. Do not link differently configured vendor copies in one process. Sources are pinned in `libs/three_d/Dependencies.cmake`; standard `FETCHCONTENT_SOURCE_DIR_PIP3D`/`PIPCORE` overrides accept repository roots. The copied textured-lighting patch validates exact normalized source hashes and leaves vendor checkouts untouched.

Native desktop/Linux builds can opt into two internal rendering lanes with `-DBLIT3D_RENDER_THREADS=2`; the default is `1`. Use at least two bands to give both lanes work. A persistent worker renders disjoint bands with private renderer/instance scratch and read-only shared mesh/texture data; this costs additional scratch memory. Rendering still completes before `render` returns, and the game-facing API must still be called from one owner thread. Ordinary single-thread builds do not acquire a rendering-thread dependency.

Linux device builds may additionally select `-DBLIT3D_RENDER_WORKER_CPU=1` to pin the second lane once at startup. The default `-1` leaves placement to the OS. Choose an online CPU appropriate to the device; the option requires two rendering lanes, changes neither the caller's affinity nor simulation timing, and fails startup rather than silently ignoring an unavailable CPU. It is a backend deployment setting, not a saved scene property. Two allowed CPUs do not guarantee that the OS schedules two short-lived render tasks on different cores.

Native Linux diagnostic builds can use `-DBLIT3D_CPU_PROFILE=ON` and the runtime environment variable `BLIT3D_CPU_PROFILE=1` to collect aggregated renderer and scene-update wall/thread-CPU timings. Summaries are written to stderr at teardown, not per frame, and include counts and clock resolutions. Rendering lanes overlap: do not add their wall times to obtain frame time, and do not treat owner completion waiting as pure synchronization overhead. Regular builds leave this option off; diagnostic builds with the runtime switch unset do not read profiling clocks or print summaries.

`Renderer3D::set_render_options(instance, options, error)` selects per-instance mesh quality. `MeshRenderOptions3D` defaults match existing scenes; meshes sharing geometry can select different options without changing each other, including `vertex_colors=false`, which draws a coloured mesh through the uncoloured path, and `held_in_front`, which keeps the world from covering what a first-person player holds. Saved `MeshRenderer3D` fields expose the same choices through numeric scene values and named editor controls. `Renderer3D::set_ambient(level, error)` sets the ambient fill (0 to 2, default `default_ambient3d` = 0.65); saved scenes take it from the enabled directional `Light3D.ambient`.

| Option | Default | Alternatives and trade-off |
|---|---|---|
| `lighting` | `LightingMode3D::Gouraud` (2) | `Unlit` (0) skips light evaluation; `Flat` (1) evaluates face lighting instead of interpolating vertex lighting. Material tint and fog still apply. |
| `texture_mapping` | `TextureMapping3D::Perspective` (0) | `Affine` (1) interpolates screen-space UVs without perspective correction. Oblique surfaces can visibly warp. |
| `double_sided` | `true` | `false` enables backface culling. Use consistently wound meshes; intentionally two-sided sheets need the default. |
| `filter` | `TextureFilter3D::Nearest` (0) | `PixelArt` (1) blends only footprint-sized bands at texel boundaries, retaining crisp magnified texel interiors. Perspective and affine mapping both support it. |

These options do not enable shadows or change billboard alpha handling. Check the setter's result: invalid values leave the previous options active. Preparing geometry and instance scratch remains outside rendering.

`TextureFilter3D` also selects billboard filtering. Mesh textures repeat across whole-texture edges, including the filtered taps; mesh UV bounds do not define atlas rectangles. Atlas tiles need authored half-texel insets or suitable padding to avoid neighbouring tile colours. Billboard source rectangles instead clamp their taps to that rectangle. Pixel-art footprints are bounded to one texel per axis, not a full minification area filter.

Perspective nearest mesh sampling reconstructs UVs at each pixel centre, including near-clipped triangles and lightmap base/atlas coordinates. Moving an oblique surface no longer uses straight UV chords across 16-pixel spans. A constant-depth row keeps linear fixed-point stepping; affine mapping remains intentionally screen-linear. Negative UVs repeat from the texel below zero, and constant UVs stay constant. Nearest sampling can still shimmer when motion crosses a texel boundary; this correction is not temporal filtering and can cost more on oblique surfaces.

`blit::set_render_rate(fps)` selects a rendering target from 1 to 240; `blit::render_rate()` reads the requested rate, not measured FPS. The default is 60. Invalid rates return false without changing it. Native Linux and SDL keep fixed 10 ms game updates independent of rendering; late rendering deadlines are skipped, not replayed in a catch-up burst. If a frame misses its next rendering slot, the deadline is rebased against actual start/completion times rather than adding a whole slot of sleep. The panel/presenter and CPU workload can still impose a lower effective rate. SDL's former fixed 20 ms render cadence is replaced by this target.

Accurate short native waits also require an OS with high-resolution timers. A coarse-timer kernel can limit the achieved rate even when rendering fits the frame budget; enabling `CONFIG_HIGH_RES_TIMERS` is an OS bring-up task. The SDK does not busy-spin a CPU to hide that limit.

Scene projects can save `"render_fps": 30` and `"motion_interpolation": true` in `blit-project.json`. `GameScene::open` applies those project settings; use the code setters after opening to override them. Changing saved settings takes effect on the next successful project open, not by silently changing an already running game.

`"frame_mode": "overlap"` (or `"always"`, `"adaptive"`) chooses how `GameScene3D::render_or_report` makes 3D frames; **File > Project Rendering > 3D Frame Mode** in the editor saves it. Without it, or with `"off"`, every frame is drawn directly. Code can change it at any time after opening with `GameScene3D::set_frame_mode`. A game that attaches its own `Reprojection3D` ignores the setting, and builds without threads and scenes with `Rope3D` draw directly in every mode.

`"mipmaps": true` or `false` sets `Config3D::mipmaps` for the renderer of a `GameScene3D` and wins over the session the game passes; **File > Project Rendering > Smooth distant textures (mipmaps)** saves it. Without the key the game's own choice stays, which is off by default. The renderer starts with the first scene and keeps the value, so a change needs a restart of the game; `LoadHooks::opening` delivers the settings before that.

`GameScene::set_motion_interpolation(true)` opts into bounded previous/current transform history; check its result because preparation or observer capacity can fail. The default is off. Interpolation samples completed fixed updates and draws derived 2D/3D poses without changing World components, collisions, physics or saved values. It adds up to one 10 ms update interval of visual history. Successful scene replacement resets history; call `reset_render_interpolation()` after a gameplay teleport or an explicit camera cut. It does not interpolate sprite clip frames or create a skeletal animation system.

A held image or a second presentation of the same pixels is not another motion frame. Pose interpolation still re-renders geometry for each new view; it cannot turn a 30 ms software frame into a 16.67 ms frame. Lower render targets reduce rendering work without deliberately reducing simulation speed, but an overloaded CPU can still delay update catch-up.


The 32blit (STM32) supports only the 160x120 and 320x240 profiles, and its toolchain rejects implicit float-to-double promotion and makes bare floating literals single precision. Blit3D's own sources therefore widen explicitly and keep double-precision constants in named `constexpr double` values; keep that pattern when editing them. `tools/check-3d-devices.sh` builds the bare example for the 32blit at both sizes and for the T113, and the `3D device builds` workflow runs it when 3D or device files change. The scene stack (`GameScene`, `Scene3D`, `ScreenUi`) needs a filesystem, so it builds for desktop and the T113 but not the 32blit.

`Physics498ceee4.cmake` also validates private physics copies: queued-force timing, nonphysical triggers, complete bounded contact capacity, synchronous stepping, zone replacement and timestep-correct buoyancy drag. The restitution correction fixes the native solver's bias sign and prevents relaxation from erasing rebound; quantitative impulse and all-five-shape bounce/rest regressions cover it. Vendor checkouts remain unchanged. MSVC Debug retains its normal runtime checks instead of forcing an incompatible `/O2` flag; use Release for performance measurements.


`libs/three_d/example` exercises the low-level renderer. Saved projects use `BlitScene3D` and the opt-in `BlitGameScene3D` adapter; `blit_scene_game(game THREE_D SOURCES game.cpp)` wires that adapter and native component registration without adding Pip3D to ordinary 2D game builds. The distributable player is built from `tools/scene-player` and supports saved 2D/3D scenes through the existing `--launch_path` option. Its localhost bridge is enabled in Release only by the explicit `BLIT_RELEASE_BRIDGE` preview-build option. Physical board performance remains unverified.

### Saved 3D project data

`.mesh.json` version 1 stores `vertices` as eight-number tuples `[x,y,z,nx,ny,nz,u,v]` and `primitives` as objects containing triangle-list `indices`, an optional group `name`, and an optional project-relative `material` path. Limits are 3–65535 vertices, 1–64 primitives and 196605 total indices; indices must be in range, geometry nondegenerate, and normals finite/nonzero. JSON carries float-valued coordinates, not a binary-endian or quantized interpretation. The renderer packs them into its existing owned geometry representation during preparation. An optional `colors` array holds exactly one `[r,g,b]` integer triple (0–255) per vertex, in vertex order; any other length or value is rejected. Each vertex colour multiplies the primitive's material colour: Gouraud lighting blends the corner colours across each face, while Flat and Unlit use each face's rounded corner average. Omit `colors` when unused; meshes without it load and render exactly as before (see [3D performance](3DPerformance.md#vertex-colours) for the cost).

A `.mesh.json` may add an optional `skin` array holding exactly one `[bone_a,weight_a,bone_b,weight_b]` integer row per vertex, in vertex order: bone slots 0–31 and weights in 256ths summing to exactly 255. The decoder stores the heavier bone first and collapses a repeated bone to one weight of 255, so a runtime blend needs neither sorting nor a weight sum, and an author may write either order. Bone slots number the bones of the `.skel.json` the rig loads from; a mesh with `skin` is otherwise a static mesh and loads unchanged.

`.skel.json` version 1 stores `bones` as 1–32 objects with optional `name`, optional `parent` (−1 or an earlier bone index, so skeletons are parent-first and cannot contain a cycle), an optional `rest` pose `[x,y,z,rx,ry,rz,rw,sx,sy,sz]` and an optional `inverse_bind` of twelve numbers read as a row-major 3×4 affine matrix (skeleton space into bound space) that must be invertible. `.anim3d.json` version 1 stores `clips`: 1–16 objects with a required unique `name` (1–63 bytes), optional `duration` (seconds, at least the last key) and 1–32 `tracks` of `{bone: 0–31, keys: 1–256 rows}`. A key row is `[time,x,y,z,rx,ry,rz,rw,sx,sy,sz]` with time seconds, non-negative and strictly increasing within a track. Pose rows use the `Transform3D` component's own order and normalise their quaternion on load, like mesh normals; matrices are row-major so they read against `Affine3D` without reordering. Limits: 1–32 bones, 1–16 clips, 1–32 tracks, 1–256 keys, and the same 16 MiB converted-asset ceiling as meshes. Both types load through `ProjectAssets::skeleton3d`/`animation3d` (weak-cached, counted by `stats()`) and are checked on save by `editor::check_three_d_descriptor`.

`.material.json` version 1 contains optional `color: [r,g,b]` integer channels (0–255) and optional `texture` PNG/JPEG path. Optional `reflection` (`None`, `Chrome`, `Gold`, `Copper`, `DarkSteel`, `Sky` or `Picture`), `reflection_picture` (a panorama image, required by `Picture`), `reflection_strength` (0 to 1) and `reflection_tint` (`[r,g,b]`) make it shiny. Empty texture means opaque untextured geometry. Textures must be power-of-two and at most 2048×2048. PNG alpha below 128 discards both colour and depth; opaque black is not a colour key. All render dependency paths are project-relative and fit the 63-byte Path field. Model import (`BlitModelImport`, editor and host only) reads OBJ/MTL, glTF 2.0/GLB (cgltf) and FBX (ufbx) into one source-mesh form and writes these descriptors with a single writer. OBJ importing preserves all groups/material runs, triangulates planar polygons, generates smoothing-aware missing normals and converts OBJ bottom-origin V to the descriptor's top-origin V; glTF and FBX bake node transforms into positions and normals (mirroring transforms keep counter-clockwise winding), group triangles by material, convert linear glTF colours to sRGB and get flat normals where none are stored. Vertex colours that are uniform per face become one tinted material per colour and submesh; only true gradients write the optional per-vertex `colors` stream. Unsupported transparency/maps/rendering features, skins, morph targets and animations produce diagnostics instead of failing or silently dropping geometry. `ModelImportOptions::transform` (`ModelImportTransform`: uniform `scale`, source `up` and `forward` axes) rotates positions and normals as a signed axis permutation and scales positions, in the shared writer for every format; a non-default transform is recorded as `transform` in the signed `.import.json` and repeated by reimport, and the default leaves output byte-identical.

3D coordinates are right-handed, Y-up, with one unit representing one metre. `Transform3D` exposes XYZ position, normalized XYZW rotation and positive XYZ scale. `MeshRenderer3D.mesh` selects the descriptor; its optional `material` overrides all primitives. `MeshRenderer3D` `r`/`g`/`b` tint the material colour, `textured` turns the texture off, `texture` switches to an image the scene loaded (an authored `texture` field or `Scene3D::preload_texture`, never a load during update), `vertex_colors` turns vertex colours off, and `reflection` with its picture, strength and tint makes the mesh mirror a prepared picture (a look the scene loaded, or `Scene3D::preload_reflection`); tint and texture changes reach `Renderer3D::set_material` only when they change. `Scene3D::update_texture` replaces a loaded texture's pixels in place. `Camera3D` uses its same-entity Transform's local −Z forward and +Y up. `Light3D.kind` is 0 for directional or 1 for point, with same-entity pose, RGB/intensity/range, enable flag and, on the directional light, the scene's `ambient` level. Native registrations and exported defaults come from `three_d_components.cpp`, not serialized registration IDs.

`Parent3D parent=@entity_key` makes `Transform3D` local to another live transformed entity. Parent-first affine composition preserves rotated, nonuniformly scaled and sheared visual hierarchies; meshes, cameras and lights use the composed world pose. Cycles, dead/foreign references and singular transforms are rejected. `Scene3D::world_transform` and `parent_transform` expose the resolved affine matrices without allocation. The editor's transform gizmos return local values through the parent basis; moving a parent also updates descendant rendering, picking and framing.

`Motion3D` is data-authored local translation (metres/sec) and local XYZ angular velocity (degrees/sec). `GameScene3D::update` advances motion, Sprite3D playback and physics on the same fixed 10 ms simulation endpoint clock; rendering advances none. Catch-up is bounded to 25 steps and discarded whole-step debt is reported in `Scene3DStats`. Pause freezes that clock; one Step advances 10 ms, and Resume does not add paused wall time. Successful load/restore resets sprite playback; changing a clip selects its first frame without advancing time.

`Lod3D` (`dist_1`/`dist_2` plus `mesh_1`/`mesh_2`) requires `MeshRenderer3D` with a mesh on the same entity: `mesh` is the nearest level, and each named path is the mesh drawn past its distance. All levels are loaded, uploaded and instantiated at prepare, so selecting a level during play submits a prepared instance - no file read, no allocation, no rebuilt instance. Selection is the count of swap points the camera-to-entity squared distance has passed, evaluated once per entity per frame (and once per guard-band render, and against the picking camera), and each draw records a bit mask of the levels it serves, so submission is one AND. Levels that name no path or repeat the level below are dropped, a level mesh with fewer primitives leaves the extra primitives to the nearer level, and levels consume `max_draws` and resource bytes at load whether or not they are ever drawn. `mesh_1`/`mesh_2` changes need reload/restore like `MeshRenderer3D::mesh`; `dist_1`/`dist_2` are live. Level mesh paths are scene references in `editor/project_references.cpp`. `Scene3D::pick` tests the selected level's mesh.

`Animator3D` (`skeleton`, `animations`, `clip`, `speed`, `loop`, `enabled`) requires `MeshRenderer3D` with a mesh on the same entity and deforms that mesh only: each kept `Lod3D` level draws its own mesh as authored, so a distant level stops deforming rather than paying the skinning bill at every distance. A primitive whose `.mesh.json` carries `skin` gets one dynamic mesh per primitive at prepare, created with that primitive's indices renumbered into the compact range of vertices it references, so one frame rewrites each asset vertex at most once; unskinned primitives of the same asset keep the shared static mesh and are bit-for-bit unchanged. Bone poses are local (parent-relative), the palette is `world(animated chain) * inverse_bind`, and authored inverse binds are copied and flagged at prepare so no frame inverts a matrix. Weight conversion out of the file's 256ths and every buffer the blend touches happen at prepare: `update()` allocates nothing. A rig whose clip time did not move since its last accepted write is skipped outright, so a paused or finished character costs nothing. Scene cost is bounded by `Scene3DConfig::max_skinned_vertices` (vertices, not characters, because cost follows vertices) and refused at prepare; `max_animators` bounds memory. `clip`, `speed`, `loop` and `enabled` are live; the two paths are reload, and adding or removing the component is a reload because the rig owns renderer handles.

`Animator3D` runs on `SkeletonPlayer3D` (`skeleton_3d.hpp`), the scene-free player for clocks, fades and the upper-body layer; extend that class rather than the scene. `fade_seconds` (0 by default, which cuts) applies to every change of `clip` and `upper_clip`. The outgoing clip keeps running; an interrupted fade continues from the pose on show, stored once at the interruption. `upper_clip` plays on `upper_bone` and its descendants, and a bone without a track in it follows the body. `Scene3D::animation_state` reports clocks and `ClipState3D::passed` for moments passed in the last update, from the incoming clip only. `Scene3D::restart_animation` starts the named clip again. A limp character does not fade, and a ragdoll that starts during a fade takes the blended pose and its speed.

`Ragdoll3D` (`limp`, `gravity`, `damping`, `friction`, `radius`, `rest_speed`, `max_seconds`, `collision_mask`, `impulse_radius`) requires `Animator3D` on the same entity and holds the authored tuning. `limp` is polled every fixed step and always matches the character: turning it on drops it, turning it off stands it up, and `start_ragdoll`/`stop_ragdoll` write it. Loading a scene with `limp` on drops the character on the first step. Without a free body the character keeps animating, `Scene3D::ragdoll_problem()` says why (`GameScene3D` logs it once), and it falls when a body is freed. The tuning is read at the moment of the drop. Scenes without the component poll nothing for it.

`Scene3D::start_ragdoll(entity, hit)` adds a push from code to that tuning (the defaults without a component); `start_ragdoll(entity, settings)` takes every value from code. Either replaces a rig's clip pose with a simulated body until `stop_ragdoll()` or the next load; `ragdoll_state()` reports `None`, `Moving` or `Resting`. Call it before changing `Animator3D::clip`. The body steps in `update()` after the solver and triggers, in world space, against the `Collider3D` table the queries use (filtered by `collision_mask`; the entity's own collider is skipped), and is taken back into the entity's space when the mesh is written. Storage for `Scene3DConfig::max_ragdolls` bodies (never more than there are rigs) is reserved at prepare; starting, stepping and stopping allocate nothing. A resting body is neither stepped nor skinned and does not wake. `Scene3DStats::moving_ragdolls` counts the bodies still being stepped. `RagdollBody3D` in `ragdoll_3d.hpp` is the same maths without a scene. [Amberwell Courtyard](../examples/amberwell-courtyard/README.md) and [Cold Circuit](../examples/cold-circuit/README.md) use it on two-legged and on hovering characters.

`ParticleEmitter3D` (`enabled`, `preset`, `loop`, `amount`, `size`, `speed`, `life`, `opacity`, `own_colors`, `r`/`g`/`b`, `end_r`/`end_g`/`end_b`, `seed`) requires `Transform3D` on the same entity. Each component owns a `ParticleEffect3D` whose pool is reserved at prepare for its settings (with `amount` at least 1); the sum may not exceed `Scene3DConfig::max_particles`. All fields are live. `enabled` is polled: turning it on starts a loop or plays a single effect once, and `Scene3D::burst_particles(entity)` plays it once from code, at the entity's current pose and without allocating. The simulation steps with the other fixed steps and depends only on the seed, the poses and the step count. `Scene3DStats::particles` and `dropped_particles` report live particles and births refused by a full pool; `session` reports what the last render drew. Particles are drawn with the alpha billboards, test depth without writing it, and are drawn over a warped frame instead of into its source. `Scene3D::preview_particles` plays them in authoring views.

`Vfx3D` (`asset`, `playing`, `copies`, `size`, `amount`, `speed`, `opacity`, `r`/`g`/`b`, `seed`) requires `Transform3D` on the same entity and plays a `.vfx3d.json` file. The file is shared; each of the `copies` owns its clock and particle pools, reserved at prepare for the larger of `amount` and 1. All copies count against `Scene3DConfig::max_particles` together with `ParticleEmitter3D`. Everything but `asset` and `copies` is live. `playing` is polled like `enabled` above. `Scene3D::play_effect`, `play_effect_at` and `play_effect_on` start one more copy from code without allocating and return an `EffectPlay3D`; with every copy busy the oldest play starts again. Only `size` scales an effect: entity and parent scale are ignored. An opaque mesh without glow is an ordinary lit instance; every other picture or mesh is drawn after the scene, sorted with the particles. Effect lights only take light slots the scene's own lights leave free. In a loop, particles finish their life in the next round; a 2D effect removes them at its end. `GameScene3D` loads the effects' `.audio.json` files with the scene and plays their cues.

`Zone3D` (axis-aligned half-extents, `always_visible`), `Portal3D` (two `@entity_key` zone references, opening `width`/`height`, `open`) and `ZoneMember3D` (one zone reference) describe a room graph used for whole-room submission culling; at most 64 zones per scene. Each submission resolves to exactly one zone: own `ZoneMember3D`, then same-entity `Zone3D`, then containment of its world position, else unzoned and always drawn. Placement is measured at prepare and re-measured when a zone box, a portal's endpoints or a member pin changes, never as an actor moves between rooms. Per frame the mask seeds the containing zone plus every `always_visible` zone and floods through open portals whose box and destination box intersect the view volume; an unreached zone's draws, rope segments and billboards are all declined. A camera inside no zone, or any unzoned submission, replaces the flood with the frustum's own answer so no visible seam appears. Zone order is a dense slot table in object order, and each zone's submissions are one contiguous run of the submission vectors, so declining a room costs one range test rather than a test per instance. `Scene3D::zone_visible(entity)` and `Scene3DStats.visible_zones`/`zone_count` publish the last frame's decision for game code; `Scene3D::zone_debug(const Camera3DValue *, ZoneDebug3D *, size_t)` reports the boxes the pass actually tested and its verdict for each, which is what the editor's wireframe overlay draws, so an authoring view can never show a room the renderer did not cull by. Point lights are collected every frame with no per-frame allocation and winnowed to the renderer's four forward slots by `intensity / (1 + d^2 / range^2)` at the nearest point of the light's influence sphere, ranked among lights whose zone was submitted and whose sphere the view volume reaches; more than four enabled point lights is legal, more than one enabled directional light is not.

Prepare validates CPU owners, builds all fallible software-renderer resources and reserves queues within the existing session before World replacement. Finish only publishes successful preparation; failed file, budget or World preflight leaves the prior World and render resources active. Effective snapshot fields and prefab catalogues are prepared on restore. Editor views share one session but use only their selected resources via `render_scene`, with independent navigation cameras and output textures. Runtime picking and UI capture use the published scene, never a staged replacement.

OBJ reimport ownership sidecars are version 2 and authenticated by a private per-user key outside the project (`%LOCALAPPDATA%/32blit-sdk/obj-import` or the POSIX XDG state directory). Same-user/workstation project copies retain reimport support. Foreign/unsigned sidecars or a lost key require importing to a new output; their metadata is never authority to overwrite/delete unrelated files. Reimport refuses externally changed generated outputs, pins publication directories/files, and retains recovery backups if a concurrent edit prevents rollback.

### Sprites and UI in a 3D world

`Sprite3D` is the asset-backed scene component; **billboard** describes its facing mode. It reuses the existing sprite descriptor stem, PNG sheet and named `clip`, with world-unit `width`/`height`, normalized pivot, flip, tint, lighting and opacity controls. Billboard mode 0 preserves the fixed affine pose (including parent shear), 1 stays upright on world Y, and 2 aligns with the camera. Pivot Y=0 places the origin at the feet; facing modes retain world axis scale lengths while overriding orientation. `Transform3D`/`Parent3D` still position sprites, and optional `Collider3D` remains independent of the picture.

`filter` chooses how sprite texels become screen pixels. `0` (nearest, the default) copies the nearest texel. In perspective a sprite's on-screen scale changes with depth and is rarely a whole number, so nearest sampling repeats some texel rows and columns and drops others, and which ones changes as the sprite moves: small details like eyes visibly shift between map positions. `1` (pixel-art footprint) keeps each texel solid and blends only the screen pixels that straddle a texel edge, so every texel keeps its proportional size at any depth, at the cost of softer edges. It reads at most four texels per pixel, with the same alpha cutout and blending. For pixel art that must stay crisp, such as characters, size the card so it covers a whole number of screen pixels per texel at its depth, move it by under half a pixel so its edges land on the pixel grid, and keep `0`: nearest sampling then copies every texel exactly, wherever the sprite is. The Crystal slice does this each frame for every character with a camera-facing card.

`GameScene::preload_scene` (and any scene already visited, within the cache budget) also retains the 3D assets that scene resolved. Travelling back to it reuses those validated assets instead of resolving every mesh and sprite path again, which on Windows took about 0.35 ms per asset: a 178-mesh map crossing dropped from about 80 ms to under 5 ms. A reload starts a new asset generation, and then every path is resolved and validated again.

`ProjectAssets::sprite3d` shares decoded sprite/image owners and immutable prepared clip timings. It pads ordinary rectangular/non-power-of-two sheets transparently to the renderer's texture dimensions, without resampling or changing cell numbering. RGB is quantized to the SDK's RGB565 texture/framebuffer; source 24-bit channel values are not guaranteed, while coverage is stored separately. Frame/clip validation is the same as 2D sprites. No decoding, texture uploads or allocations occur during sprite playback/render. Resource-path and component-structure changes use transactional preparation; valid visual dimensions/pivots, clip, flip, tint, facing and visibility can update live without rebuilding textures. Collider geometry remains a separate physics preparation boundary.

When compositing a dynamic RGBA sprite/UI layer, reset its pixel storage to transparent zero before repainting. `Surface::clear()` paints with source-over blending; a zero-alpha pen does not erase old pixels. Reuse the layer buffer and composite it onto the RGB565 scene after the 3D pass.

Blend 0 is an alpha cutout using `alpha_cutoff` (default 128); rejected pixels write neither colour nor depth. Blend 1 is straight 8-bit alpha compositing with RGB565 channel rounding and no alpha depth writes. Opaque meshes and cutouts share the same per-band depth buffer, followed by center-depth-sorted alpha billboards. Intersecting translucent surfaces have the usual object-sorting limitation, not order-independent transparency. The hash-pinned private billboard rasterizer adds coverage planes, atlas rectangles, safe spans and near/frustum clipping while reusing Pip3D's rasterization path; vendor sources remain untouched.

Screen-space menus/HUDs use `UiScreen::draw(surface)` or scene-authored [`ScreenUi`](#scene-authored-menus-screenui) **after** the 3D pass; a modal `ScreenUi` dims and pauses the 3D world behind it. `Ui3D` instead places an existing `.ui.json` on a world surface, rasterized at the layout's pixel dimensions. `WorldUiPanel` owns reusable RGBA/packed buffers and rerasterizes only when UI state changes; the shared `RGBA_RGBA` implementation uses straight-alpha source-over, including transparent destinations, masks and global opacity. Both file and decoded-JSON `UiScreen::load` use the same layout preparation. Layouts remain flat: existing paint order, enabled buttons and canvas bounds apply; no new widget hierarchy/schema is required.

`Scene3D::pointer` maps a camera ray to layout pixels, respecting mesh occlusion, sprite coverage and same-button press/release capture. `navigate_ui` preserves controller focus under a stationary cursor and returns an activation ID; the game decides what that ID does. `GameScene3D::pointer(blit::pointer)` uses native SDL framebuffer coordinates and handles short clicks and outside/focus-loss cancellation. Other HALs leave `PointerState` inactive unless they publish it. IDs belong to the loaded panel and expire on successful reload; decode an action before resetting the scene. Pointer errors are logged once per change.

The native editor uses the same geometry/coverage for picking and has Sprite3D/World UI asset controls, shared transform gizmos, per-field override reset, save/reopen and selected-scene **Preview**. That action launches saved data in the external generic player; **Run** runs custom C++. The original `examples/three-d-sprite-workshop` demonstrates sprites, depth, parenting, world-panel actions and a screen HUD. Browser authoring still builds and runs, but native 3D rendering and external preview are not browser features. Physical-board performance remains unmeasured.


### CPU physics and saved scene components

Include `physics_3d.hpp` and link `Blit3D` for an independent `Physics3D` world; no renderer session or display HAL is required. Configure bounded body/constraint/rope storage at creation. Bodies support box, sphere, Y capsule, polygonal Y cylinder and exact convex hulls (4–32 input points). Convex input is copied and centered while retaining the collider offset. Body poses describe the body origin; linear velocity describes its collider center of mass, and angular velocity is world radians/sec.

| Saved component | Meaning |
|---|---|
| `RigidBody3D` | Mode 0 static, 1 dynamic or 2 kinematic; mass, friction/restitution, damping, gravity scale, sleep, trigger and enable controls |
| `Collider3D` | Shape 0 box, 1 sphere, 2 capsule, 3 cylinder or 4 convex; full box dimensions, radius/half-height, local offset, optional convex mesh path, plus the 2D vocabulary's `category` (0-31) and `mask`: two bodies collide only when each mask has the other's category, and `raycast_3d(entity, ...)` and `sphere_cast_3d(entity, ...)` test the entity's own mask |
| `Velocity3D` | World linear metres/sec and angular radians/sec; dynamic input and published body velocity |
| `Joint3D` | Kind 0 Distance or 1 scalar Point; `a`/`b` entity references, body-local anchors, rest length, frequency and damping |
| `Rope3D` | Independent Verlet rope, at most 63 segments/64 nodes; fixed endpoints, solver/drag/floor controls and visualization radius, plus its own drawn appearance (`visible`, `cast_shadows`, `double_sided`, `lighting`, `r`/`g`/`b`) so a `MeshRenderer3D` on the same entity never styles it |
| `BuoyancyZone3D` | World-axis-aligned bounds and world-Y water surface; density and linear/angular drag |
| `CharacterController3D` | Kinematic capsule (`radius`, `height`, `step_height`, `max_slope_deg`, `gravity`, `collision_mask`, `snap_to_ground`) driven by `Scene3D::move_and_slide`; needs no `RigidBody3D` and composes with `Collider3D` |
| `TriggerVolume3D` | Box half-extents and `collision_mask` reported by the scene's per-step overlap pass; enter/stay/exit through `Scene3D::trigger_events()` |

Spatial queries (`Scene3D::raycast_3d`/`sphere_cast_3d`/`move_and_slide`, the `TriggerVolume3D` overlap pass and `CameraRig3D`'s wall test) read a collider table prepared with the scene: one slot per `Collider3D`, its measured volume, the world pose it was measured from, and its world-aligned bounds held separately as six floats. Prepare measures the whole table once; after that a step refreshes it only when a pose changed, and the refresh re-measures only the slots whose pose stamp no longer matches, so a level with one moving platform pays for one measure. Category and mask edits are live: queries see them at once and physics bodies from the next step; collider geometry, scale, shape or convex-hull path edits follow the physics rule below and require reload/restore, because the prepared physics body and the query volume must be built from the same authored shape. A query never reads an asset, a file, or the scene's `Object3D` records; its mask and bounds reject run over flat arrays, and the trigger pass keeps one row of 64-bit words per volume, allocated at prepare, so a step that changes no overlap allocates nothing. A convex `Collider3D` copies its hull's vertex positions into a scratch buffer sized at prepare to the widest hull the scene names.

Native registrars are in `physics_3d_components.cpp`; `THREE_D` scene games and the generic scene player register them automatically. A collider without `RigidBody3D` is static. Scene preparation constructs physics transactionally before replacing the active World. Update applies kinematic targets, steps bodies/ropes and publishes dynamic local `Transform3D` and world `Velocity3D`. Use `game3d.scene().physics()` and `physics_body(entity)` for body queries, impulses and queued forces/torques. Forces survive until the next fixed step and apply through its adaptive subdivisions, then clear.

Enabled dynamic bodies cannot also use `Motion3D`. Dynamic parents must have rigid/uniform-scale world bases; a physics body under a dynamic body needs `Joint3D`, not compound parenting. Supported static box/convex shear is baked into collider geometry. Nonuniform sphere/capsule scale is rejected rather than treated as an ellipsoid. Changing collider geometry/scale, resource paths or prepared physics structure requires reload/restore; scalar material/velocity/target edits can update live. Snapshots preserve reflected body poses and velocities; rope node state, force queues and solver caches are reconstructed, not serialized.

The native ceiling is 48 bodies, 24 constraints and eight buoyancy zones. Updates are synchronous and allocation-free after creation; concurrent/reentrant world updates are rejected because upstream EPA scratch is shared. Contacts include triggers and speculative manifolds. Raycasts normalize direction, but native capsule/cylinder rays test endpoint spheres and convex rays use oriented bounds. Point is a scalar zero-distance constraint, not a full ball joint. Ropes project nodes one-way, with no segment/self/thickness collision or body reaction. Approximate four-corner buoyancy skips spheres.

`Renderer3D::create_dynamic_mesh`/`update_dynamic_mesh` own a fixed-topology mesh whose positions and normals are rewritten in place. The rewrite path must not allocate, must not change `vertex_count`, `index_count` or texture coordinates, and must re-quantise against the box the new vertices occupy (`autoScale(extent*2)` plus `finalizeBounds` fed from the axis-aligned box the vertex pass already measured) rather than a bound frozen at load, and must not walk the quantised stream again for bounds (`getLocalExtents`/`ensureBounds` re-decodes every record twice); live instances and their shadow caches are invalidated by the update, not by the caller. Static `create_mesh` keeps the untouched vendor path so recorded rasteriser checksums stay byte-identical. A CPU skinning pass is only allowed to call `update_dynamic_mesh` once per mesh per frame, and its vertex budget must be priced on the slowest supported core before it is wired into a scene component.

The pinned published Pip3D revision has no general skeleton/skinning, skeletal animation clip or ragdoll implementation. A parented rigid visual hierarchy is not skeletal animation. See the original [Physics Workshop](../examples/three-d-physics-workshop/README.md) for a runnable saved scene and compiled velocity/reset controls. Browser 3D rendering and physical-board performance remain outside the verified native workflow.



## Assets and rendering

| File | Responsibility |
|---|---|
| `.scene` | Entities, prefabs, and authored component values |
| `.sprite.json` | PNG reference, rectangular frame grid, named clips, and frame times in milliseconds |
| `.tileset.json` | Native image pages/collections, rectangular art cells, spacing/margins/offsets, tile properties, animation and preserved metadata |
| `.map` + optional `.map.json` | BTMP native placements/projection/layer tree/tileset references; legacy tileset association, sparse solidity overrides and optional connections |
| `blit-project.json` | Startup scene path and optional per-scene sprite preloads, relative to the project root |

- Authoring paths are relative to the project root, **not** to the descriptor's folder. The player tries the editor project for project-local Play and Live Run and finds a standalone game's manifest in `data/` beside the executable. Keep that directory with the executable when distributing it.
- `Sprite.asset` is the project-relative descriptor path without `.sprite.json` (for example, `assets/hero`, up to 63 UTF-8 bytes). `GameScene` resolves descriptors, validates their frame grids and caches their PNG sheets at load time. Frame cells are **zero-based**. `Sprite.clip` remains a short name (up to 23 UTF-8 bytes). A blank clip selects the first named clip, or cell zero if none exist. Don't derive collision bounds from the current frame. Change either field from code with `sdk::set_text(sprite->clip, "walk")`, which refuses text that does not fit. Set `Sprite.visible` to false to hide a sprite; its collider and other components keep working, and the editor viewport hides it too.
- For sprites assigned by gameplay code rather than by a scene or prefab, add `"sprite_preloads": {"scenes/main.scene": ["assets/hero", "assets/hero_run"]}` to `blit-project.json` in the editor's **Documents**. Save and reload the scene. Use the exact stems you assign to `Sprite.asset`. The player loads only the destination scene's list alongside its authored sprites, reusing duplicate entries without creating entities. A missing or invalid preload resource aborts that scene load and preserves the previous scene.
- Native tile references are **32-bit and one-based** (`0` is empty), not byte-sized atlas indices. BTMP v3 carries cell dimensions, projection, ordered layers, sparse signed chunks and native tileset ranges. BTMP v1/v2 and existing single-image descriptors remain readable. Use shared Map geometry instead of hard-coding `/8` or duplicating isometric formulas.
- Give an optional native `.map` the scene's basename, or use the generated scene's `# blit-map project-relative.map` marker to select another native asset. Legacy `.map.json` selects its tileset; v3 map tileset ranges select project-relative native descriptors directly. PNG alpha and transparent RGB keys are prepared at load time. Save/reload to see data/image edits; scene games need no `assets.yml` or per-image CMake entries.
- To add editable entities around an import, create an authored root `.scene` that includes the generated `.scene`; leave generated files under importer ownership. Native association uses the root's explicit `# blit-map` marker or sibling `.map` first, otherwise inherits exactly one unique included native map. Multiple different included maps require an explicit root association and fail clearly rather than picking one silently. Map/tileset/page paths remain project-relative, not relative to the included source. Snapshot restore keeps the authored catalogue's association.
- Lower-level games can still use packed assets or construct a `SceneRuntime` directly. `SceneReader::prepare` can validate and stage resources after the parser resolves all included sources; commit them in `SceneReader::finish` only on a successful load. Report `SceneError` with its file and line.
- To preserve a native pixel-art scale, call `draw_from_camera_scaled(time, "camera", work)` with a reusable smaller surface; it scales `work` up to fill the screen. Draw text or HUD afterwards at display resolution. For other layouts, resolve `camera_origin(name, view_size, origin)` and call `draw_to(surface, time, origin)` yourself. Scene positions and collision remain in map pixels.

### Logical coordinates and projected map presentation

`Transform2D`, axis-aligned colliders, navigation and movement remain in **logical pixels**, with independent native cell width and height. Native projection handles orthogonal, isometric, staggered, hexagonal and oblique presentation. Use `Map::logical_to_world` / `world_to_logical` for projected entity/object coordinates, `cell_at` for exact projected picking, and `cell_rect` / `cell_center` / `visible_cells` for the shared cell geometry. Projected map bounds may start negative; map size alone is not a zero-origin rectangle.

Sprite feet are the original frame's logical bottom-center: project `(x + width/2, y + height)`, then subtract half width/full height to obtain the artwork's top-left. `map_sprite_origin` in `map_compositor.hpp` exposes this convention. Sprite art offsets are applied **after** projection; `clip_bottom` crops without moving the original anchor. Cameras project the Transform point itself, not an inferred sprite foot. Object art uses its authored alignment and rotation; imported object metadata does not automatically become game components or collision behavior.

`move_against_tiles` and tile sweeps use rectangular logical cells and sparse property queries, not projected diamonds/hexagons as axis-aligned walls. Infinite maps have no artificial edge walls; signed solid overrides can extend their collision query bounds without allocating empty cells. Grid helpers accept `Size` cell dimensions/signed cell bounds. These preserve logical four-direction rules, not automatic six-neighbor hex navigation or unchanged screen-direction controls: game code explicitly maps input/routes to logical movement.

`ProjectAssets::tilemap(path)` prepares and shares native pages, art rectangles, animations, image/tile objects and metadata outside drawing. `MapCompositor` applies inherited visibility/offset/parallax/tint/opacity and all 13 native blend modes, with a direct normal/untinted fast path. Styles composite each painted tile/object individually, so overlapping oversized art fades correctly; image/tint alpha remains distinct from layer/object opacity, including saturated additive blending. Rendering and repeated image brushes are bounded by visible output without allocating full-map or per-art framebuffers. `NativeMapData` and `NativeMapReader` in `native_map_data.hpp` expose the same preparation for browser/custom image providers, without native filesystem or 3D linkage. Tiled files are converted **one way on the host**; the runtime consumes native assets, not TMX/JSON. See [Native tilemaps](NativeTilemaps.md) and [Tiled compatibility](TiledCompatibility.md) for format limits, raster-baked features and the exact import boundary.

Rich blending and translucent styles use independent 8-bit premultiplied color math. On RGBA8 surfaces, the captured Tiled 1.12.2 brush/object reference paths agree within two byte levels per RGB channel and one per alpha channel; Qt itself differs between equivalent brush/object opacity paths. RGB565 and other display formats add their normal color quantization. This allowance does not relax geometry, tile/frame selection, texture phase, coverage, or the opaque integral fast path.

Prepared native map metadata/descriptors are JSON objects with a nesting limit of 64; descriptor and sidecar text is limited to 16 MiB. `NativeMapReader.image_budget` defaults to 256 MiB of decoded RGBA page payload per map (shared by native/browser preparation); `image_bytes` reports it, excluding allocator/Surface overhead. Invalid combined art offsets, undefined tile references, declared image load failures, unsafe project paths or resource limits reject preparation transactionally instead of clamping values or substituting blank images. Explicitly defined no-image tiles/animation frames retain their references, properties, timing and metadata, draw no pixels, and produce a preparation diagnostic; no missing-image editor marker is fabricated as game artwork. `has_tile(ref)` distinguishes those definitions from undefined holes.

Converted native `.map.json` sidecars can list `asset_files`, an array of project-relative runtime payloads referenced by typed metadata. Desktop builds stage those files even when they live outside `assets/`, `scenes/` or `generated/`; paths are revalidated against project containment, symlinks, nested projects and excluded build folders. Save/copy operations must preserve this dependency list. Binary `.map.props` tables and all generated native assets are staged too, so game code can query their flags and open a metadata property's resolved file from the packaged data root.


### Connected maps

Add a `connections` object to the `.map.json` sidecar to attach a neighboring map to an edge:

```json
{
  "tileset": "assets/terrain.tileset.json",
  "connections": {"west": {"scene": "scenes/route.scene", "offset_px": 0}}
}
```

Edges are `west`, `east`, `north`, and `south`. Edge connections require finite, zero-origin orthogonal maps on both ends; use marker-based `travel()` for projected/sparse maps instead of pretending projected edges form rectangular neighbors. `offset_px` shifts the neighbor down for east/west links or right for north/south links. Edges must overlap. Add the opposite link with negated offset for travel in both directions.

`GameScene` stages connected tilemaps with the active one and draws their visible portions, including animated tiles. Only the active scene's entities run and draw. A clamped scene camera can scroll into the neighboring map. A `GridWalker` crosses seams for you. For other movement, call `can_cross_map(actor, proposed_world_point)` before stepping outside to check the destination against the actor's collider; after movement reaches that point, call `cross_map(actor, proposed_world_point)`. That loads the destination scene and translates the actor's position before the load callback. This does not change movement or collision-query boundaries automatically. Use ordinary marker-based `travel()` for doors and other teleports.

### Tile solidity and animation

An optional `.map.json` field overrides solidity by position, independently of art or render layer:

```json
{
  "tileset": "assets/terrain.tileset.json",
  "solid_overrides": [{"x": 3, "y": 4, "solid": false}, {"x": 6, "y": 2, "solid": true}]
}
```

Coordinates are signed cells. Finite-map overrides must be in bounds; infinite-map overrides may extend beyond stored chunks. Each coordinate appears at most once. An omitted cell inherits `solid` from any layer; `false` clears it and `true` can block an empty cell. Property queries, movement and tile-inclusive sweeps honor the same overrides; other properties are unchanged. Existing BTMP v1/v2 maps can use this sidecar field unchanged.

An optional `.tileset.json` field animates all placements of a base tile ID:

```json
{
  "image": "assets/terrain.png",
  "animations": [
    {"name": "water", "cell": 7, "frames": [{"cell": 7, "duration_ms": 120}, {"cell": 8, "duration_ms": 160}]}
  ]
}
```

Names and base cell IDs must be unique within the tileset. Base and frame IDs are one-based and must exist in the PNG. Each clip loops through 1–1024 frames of 1–60000 ms each. All placements share the same phase (`GameScene::draw` uses its time argument; the editor uses its preview clock). The drawn frame keeps the placement's transform; a frame never triggers another tile animation. Collision and other tile properties still read the original base ID, not the displayed frame.

## Adding something beyond Pong

- **Animated enemy:** Author `Transform2D` + `Sprite` on a prefab. Add a game-defined `Patrol` component for speed and range. In `update`, move matching entities and change facing; in `render`, draw their sprite. Platformer is the larger reference for moving actors.
- **Pickup or trigger:** Author a `Transform2D` + `BoxCollider2D` and a custom marker component. In `update`, test overlap and award the pickup or fire an event. Queue the removal until after the world query. A trigger does not have to be solid or have a sprite.
- **Another level:** Author a `.scene` and matching map and tileset, then decide in game code when to load it. Creating a file in the editor does not switch the game's active scene automatically.
