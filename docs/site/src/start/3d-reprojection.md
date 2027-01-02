---
title: 3D reprojection
nav_title: Reprojection
order: 170
group: 3D games
summary: Show a 3D game at the display rate while the world renders slower: warp the newest rendered frame to the current camera, with characters drawn as overlays.
---

A software renderer on a handheld often cannot draw a whole 3D world in one display refresh. Reprojection can make camera motion smoother: a second thread renders the world into an image plus its depth, and the main thread moves its pixels to where the current camera would see them (a *warp*). Small gaps are filled and characters are drawn at their current pose. When too much information is missing, the quality gate waits for a fresh render instead of stretching the old pixels; that frame can take longer than a display refresh.

[[sdk::Reprojection3D]] does this for one [[sdk::Scene3D]]. It is in `reprojection_3d.hpp` and comes with every `blit_scene_game(... THREE_D ...)` game.

## When to use it

Reprojection assumes a **static world seen by a moving camera**. It fits overworld games: a walking camera over a map of buildings, trees and ground, with a few characters. It fits badly when much of the scene moves on its own (crowds, physics piles, animated water), because only the camera's motion is corrected; see [Artifacts](#artifacts-and-their-causes).

Pick a mode with [[sdk::ReprojectionSettings3D::mode]] or [[sdk::Reprojection3D::set_mode]]; the mode can change at any time.

| Mode | What it does | Use it when |
| --- | --- | --- |
| `Off` | Renders every frame on the main thread, exactly like [[sdk::Scene3D::render]]. Started in `Off`, it uses no thread and no extra memory. Switched to `Off` from another mode, the renderer stops copying depth, and the frames and the idle thread stay until [[sdk::Reprojection3D::stop]]. | The game already keeps up, or the scene moves too much for a warp. This is the default. |
| `Adaptive` | Renders natively while that keeps up, and warps while it does not. It watches the 75th percentile of the last 16 render times: above `adaptive_on_ms` (15.5 ms) it starts warping, below `adaptive_off_ms` (13.5 ms) it goes back, never twice within `adaptive_dwell_ms` (500 ms). | Frame cost varies by area: native rendering in light scenes, warping in heavy ones. |
| `Always` | Uses reprojection whenever its quality checks allow it; refreshes natively when they reject a warped frame. | The world is too heavy to render at the refresh rate anywhere you care about. |

On platforms without threads (the 32blit itself, web builds) [[sdk::Reprojection3D::available]] is `false` and every mode renders directly; those builds also ignore the project's guard band.

### Choose a mode without code

A game that draws with [[sdk::GameScene3D::render_or_report]], as every new 3D project does, needs no code for this. Choose **File > Project Rendering > 3D Frame Mode** in the editor. The next start of the game uses it.

| Mode | What you gain | What it costs |
| --- | --- | --- |
| **Off** | Controls respond at once. This is the default, also for new 3D projects. | The game waits while each picture is drawn. |
| **Overlap** | A second processor core draws the next picture while your game does its other work. The picture is exact. | Controls respond one frame later. On a device with one core you gain nothing. |
| **Always** | Turning and walking look smooth, even when drawing is slow. | Edges can smear, moving meshes move in steps, and it takes about 1 to 2 MB of memory and a part of every frame. |
| **Adaptive** | Like **Off** while the game is fast enough, and like **Always** while it is not. | The same as **Always** while it is active. |

Start with **Off**: it is the simplest to judge, and a PC rarely needs more. Try **Overlap** first when the game is too slow on a handheld with two cores. Use **Always** or **Adaptive** for a world that mostly stands still, together with a [guard band](#the-guard-band).

With **Always** and **Adaptive**, sprites keep moving in every frame if they are unlit, have no tint and use `Cutout`, which are the defaults of `Sprite3D`. Scenes with a `Rope3D` are always drawn directly, and so is a `Flat` camera in these two modes. What the player [holds in front of the camera](3d-held-items.md) stays still on the screen. Code can change the mode while the game runs with [[sdk::GameScene3D::set_frame_mode]]. For a ground edge, your own choice of sprites or other settings, make your own [[sdk::Reprojection3D]] as shown in [Setting it up](#setting-it-up); the project's setting is then ignored.

## What it achieved

Measured with the 3D port of a tile-based monster-collecting game on a Miyoo Mini Plus at 1 GHz (two Cortex-A7 cores, two render lanes), on its Town and Route maps, rendering 352x264 for a 320x240 screen (a 16-column [guard band](#the-guard-band)):

- Native rendering ran at about 28 to 47 frames per second.
- `Always` held 60 presented frames per second on both maps.
- The warp cost about 5 to 6 ms of the main thread per frame, with the NEON splat.
- Crossing a map seam cost one frame of about 58 ms, the same as with reprojection off.

Those numbers are that game, that device and that clock. Measure your own game before you rely on them.

Those measurements preceded the quality gate. They are not a promise of 60 presentations per second when fresh-frame fallback is needed, or of 60 newly rendered 3D frames per second.

Quality checks are a heuristic for visible reconstruction risk, not a reason to block every frame with small sampling gaps. They preserve ordinary warping when a candidate remains usable; a broad missing region can still require a slower fresh render. Neither raw hole count nor low native FPS alone proves that an image will visibly smear.

The broad-gap policy retained 59.7 presentations/s in two short 1 GHz Nearest moving-camera checks without requesting a quality refresh. The heavier Pixel Art case reached 27.0 presentations/s and refreshed selectively. This avoids the earlier over-sensitive policy that reduced even a visually acceptable Nearest case to near-native cadence; measure your own motion and scene before changing the tolerances.

## Setting it up

A game with a [[sdk::GameScene3D]] needs five things:

1. Build with a guard band: **File > Project Rendering > Guard band > 16 columns** in the editor, which saves `"guard_band": 16` in `render3d` in `blit-project.json`; see [The guard band](#the-guard-band).
2. Create the [[sdk::Reprojection3D]] after the `GameScene3D`, so it is destroyed first, and attach it with [[sdk::GameScene3D::attach]] so map seams reach it.
3. Each render, pass the camera of the presented screen and a filter that picks the characters.
4. After each load, tell it where the ground ends with [[sdk::Reprojection3D::set_ground]].
5. Fall back to `render_or_report()` if it fails.

```cpp
#include "scene_3d_game.hpp"

sdk::GameScene game;
sdk::GameScene3D *view = nullptr;
sdk::Reprojection3D *reprojection = nullptr;
// Pixels of the 2D map per world unit of the 3D scene, as the game authored it.
const float pixels_per_unit = 16;

// Characters are overlays: drawn at their current pose over the warped image.
bool is_character(const void *, sdk::Entity entity) noexcept {
  return game.world.get<sdk::Sprite3D>(entity) != nullptr;
}

// The ground is the plane y = 0 under the whole tilemap; past it the renderer shows only the background.
void on_loaded() {
  const blit::Size map = game.map_size();
  sdk::ReprojectionGround3D ground;
  ground.max_x = float(map.w) / pixels_per_unit;
  ground.max_z = float(map.h) / pixels_per_unit;
  reprojection->set_ground(ground);
}

void init() {
  if(!sdk::set_screen_mode_3d()) return;
  static sdk::GameScene3D scene(game);
  view = &scene;
  sdk::ReprojectionSettings3D settings;
  settings.mode = sdk::ReprojectionMode3D::Adaptive;
  static sdk::Reprojection3D frames(scene.scene(), settings);
  reprojection = &frames;
  scene.attach(&frames);
  game.open(on_loaded);
}

// The scene's camera entity at the render time.
bool screen_camera(uint32_t time, sdk::Camera3DValue &camera) {
  const sdk::Entity entity = game.world.find("camera");
  const auto *lens = game.world.get<sdk::Camera3D>(entity);
  sdk::Transform3D pose;
  if(!lens || !game.sample_render_transform(entity, time, pose)) return false;
  return sdk::to_camera3d_value(pose, *lens, camera) == nullptr;
}

void update(uint32_t time) {
  game.update(time);
}

void render(uint32_t time) {
  // set_screen_mode_3d() failed in init(): nothing to draw with.
  if(!reprojection) return;
  sdk::Camera3DValue camera;
  sdk::Error3D error = sdk::Error3D::None;
  if(!screen_camera(time, camera) || !reprojection->render(blit::screen, camera, {nullptr, is_character}, error))
    view->render_or_report(blit::screen);
  game.draw_ui();
}
```

[[sdk::Reprojection3D::render]] is [[sdk::Reprojection3D::begin_frame]] followed by [[sdk::Reprojection3D::frame]] (warp) or [[sdk::Reprojection3D::render_direct]] (native). Call the three yourself when you cull by hand: cull after `begin_frame()`, against [[sdk::Reprojection3D::render_camera]], because the render thread may render from slightly ahead of the screen camera.

The example `examples/three-d-sprite-workshop` wires it up this way: press JOYSTICK (key 3 in the desktop simulator) to cycle Off, Adaptive and Always, and HOME (key 1) to start a camera walk. The top-right corner shows the mode and the world renders per second. `examples/cold-circuit` is a complete first-person game that starts in Overlap, with a guard band; JOYSTICK turns it off and on.

## Characters are overlays

The rendered image is a snapshot. A character walking or animating in it would be shown where it stood when the frame was rendered, then smeared as the warp moves it like scenery. So characters are left out of the render and drawn after the warp, every frame, at their current pose: the [[sdk::SceneDynamicFilter3D]] you pass picks them, and [[sdk::Scene3D::record]] hands their sprites back as overlays.

- Any `Sprite3D` that moves or animates should be an overlay. A moving mesh cannot be one; keep moving meshes out of reprojected scenes, or accept that they move at the render rate.
- Overlays are drawn unlit and untinted, with alpha *cutout* (`alpha_cutoff`); alpha-blended sprites lose their blending. Leave a still, alpha-blended sprite in the rendered frame instead.
- Overlays are depth-tested as one flat card against the warped image, so scenery in front of a character still hides it.
- [[sdk::Reprojection3D::set_overlays]] turns them off for a comparison; characters then ghost.

## Seams, doors and cuts

A walk across a map seam ([[sdk::GameScene::cross_map]], which [[sdk::GridWalker]] uses) loads the next scene while the view continues. Two things keep it smooth, and [[sdk::GameScene3D::attach]] wires both:

- **Render hold.** While a GridWalker step heads into the next map, it reports the time to the load ([[sdk::Reprojection3D::scene_change_in]]). Once that is within two renders, one last render of the old scene is made ahead along the camera's motion and no other starts, so the load never waits for the render thread. Renders resume when the scene changes, or after 250 ms.
- **Bridge.** After the load ([[sdk::Reprojection3D::bridge_next_scene_change]]) the old scene's last frame keeps being warped, shifted by the seam, until the new scene's first render is ready.

A door ([[sdk::GameScene::travel]]) or any other cut is different: the old image is wrong for the new place. Reprojection notices the scene changed and waits for a fresh render of the new scene, like a native frame. A camera jump longer than `jump_distance` (4 world units) is treated the same way.

If you cross maps without GridWalker, call [[sdk::GameScene::seam_ahead]] each update of the step and the hooks still fire.

## The ground edge

Near a map's edge the camera sees past the ground, where the renderer draws only the background. When the camera moves toward that edge, the warp opens a gap at the screen's leading edge. Without help the fill stretches the last row of ground into it. [[sdk::Reprojection3D::set_ground]] tells it the ground plane and its extent: edge gaps whose view ray misses that area take the background colour instead. The colour is read from the rendered frame's background pixels, so it matches the renderer's clear colour after its colour pipeline. Set the ground after every load; [[sdk::Reprojection3D::clear_ground]] forgets it.

## Turning

While the camera turns, background renders aim ahead of it ([[sdk::ReprojectionSettings3D::predict_turns]], on by default), so the finished image already covers most of where the view has moved. The lead stays inside the guard band, so stopping or reversing does not open a gap at the edge. Without a guard band the setting has no effect. `lead_ms` does the same for walking.

## Quality-aware refresh

Both warping modes check raw gaps **before filling**. By default a fresh render is requested only when a candidate has **both** a span larger than 8 pixels of the 3D picture ([[sdk::ReprojectionSettings3D::max_fill_span_px]]) **and** unreliable missing coverage larger than 5% ([[sdk::ReprojectionSettings3D::max_missing_fraction]]). Known background and thin cross-neighbour cracks are excluded. This avoids treating many harmless small gaps, or one isolated long gap, as a broadly unreliable image.

A rejected candidate is replaced by a fresh current-camera render without look-ahead, followed by current dynamic overlays. Every following candidate is assessed independently: one rejection does not lock the game into native rendering or force another wait after the gaps become acceptable. A stationary old image is not rejected for its age. These limits are configurable heuristics, not a guarantee of artifact-free warping.

This exchanges some smoothness for correct newly rendered geometry in difficult areas. It does not invent hidden surfaces or remove pixel-rounding shimmer. Give the ground bounds after every load so known background is not mistaken for missing geometry.

Set either quality limit to 0 to use only the remaining criterion. Set **both** to 0 for unrestricted warping, useful for an A/B comparison but allowing large smears again. The environment helper exposes the settings as `SPS_REPROJ_MAX_FILL_PX` and `SPS_REPROJ_MAX_MISSING_FRACTION` (a fraction from 0 to 1).

A native backend that mixes audio or performs other essential work on the calling thread can supply [[sdk::ReprojectionSettings3D::wait_service]] ([[sdk::ReprojectionWaitService3D]]). It runs outside the queue lock during fresh-render waits, on the same thread that called `render()`. Use it only to service the backend; never advance simulation, mutate the scene, or re-enter rendering there. SDL's independent audio callback needs no hook. Without a service, waits block normally.

## Artifacts and their causes

| What you see | Why |
| --- | --- |
| Fine stripes (roof tiles, fences) shimmer by one pixel | Each pixel moves to the nearest pixel of the screen. Rounding puts some a pixel off, which shows on high-contrast stripes. |
| Smudged strips behind objects as the camera passes them | *Disocclusion*: the warp uncovers what the old frame never saw. Small gaps still borrow neighbouring pixels; large unreliable gaps trigger a [quality refresh](#quality-aware-refresh). |
| A character leaves ghost copies | It is not an overlay; see [Characters are overlays](#characters-are-overlays). |
| Moving scenery (doors, platforms, water) moves in steps | The warp assumes a static world. Only overlays move every frame; everything else moves at the render rate. |
| Shading on lit meshes lags the camera slightly | Lighting that changes with the view is baked into the rendered image; the warp moves the pixels, not the light. It catches up at the next render. Unlit meshes are unaffected. |
| Ground stretched past the map edge | No ground set; see [The ground edge](#the-ground-edge). |
| A slow frame on a door or a camera cut | Expected: there is no valid image to warp, so the frame waits for a render. |

`fill = false` leaves the gaps showing the old image. Set both quality limits to 0 as well when inspecting unrestricted gaps; otherwise a large gap triggers a fresh render instead.

## Costs

- **Memory**, allocated once when it first leaves Off: three frames of colour and depth at the render size, a key buffer at the screen size, the renderer's depth capture, and with a guard band a render-sized frame for native renders. At 352x264 for a 320x240 screen that is 1,115,136 bytes for the frames, 153,600 for the keys, 185,856 for the depth capture and 185,856 for the native frame; [[sdk::Scene3D]] keeps one more 185,856-byte frame for its own guard-band crop. About 1.8 MB in all. Without a guard band at 320x240 it is about 1.2 MB. An [output scale](resolution.md#output-scale) adds one render-sized frame here without a guard band, and nothing with one. Nothing is allocated per frame after that, on either thread. If the allocation fails, it logs the error once and renders directly from then on, in every mode.
- **Main thread**: recording the scene, the warp, the hole fill and the overlays. That was about 5 to 6 ms per frame on the Miyoo at 1 GHz with NEON. Builds without NEON use a scalar splat, which is slower.
- **Depth capture, on every rendered frame while the mode is active**: the renderer copies its depth for each band, which costs about 4.3 ns per rendered pixel - **350 to 420 us a frame** on a Miyoo Mini Plus at 1 GHz, **+3.5%** process CPU at 320x240 and **+5.3%** on a cheap 6.6 ms frame. It is charged whether or not a warp ever happens, and it scales with the render size, so a guard-banded 352x264 frame pays about +3.3% on top of the band's own +13.2%. It never changes the image.
- **Render thread**: the renderer's normal cost, shared with the warp on the same cores. The thread uses [[sdk::Scene3D::execute]], which the renderer session serialises with loads, so a load waits for a render in progress (the seam hold avoids that).
- **Scenes with `Rope3D`** cannot be recorded: their segments read the physics world while rendering. [[sdk::Scene3D::record]] fails with `InvalidHandle`; use `Off` there.

## The guard band

When the camera moves, the warp uncovers a strip at the screen edge it moves toward, and a frame the size of the screen has nothing there: the fill stretches the last pixels into it every frame, which shows as smearing along that edge. A *guard band* renders a frame larger than the screen, centred on it at the same pixel scale, so those pixels are real. Build with `"guard_band": 16` (or 32) in `render3d`, or `-DBLIT3D_GUARD_BAND=16`; [Guard band](resolution.md#guard-band) lists the sizes. The Miyoo measurements used 16. When `edge_px` in the trace is often above 0, the camera moves further between renders than the band covers: try 32, which measures **+9.0%** more renderer process CPU on a 1,480-triangle scene at 1 GHz (see [The guard band](#the-guard-band)). The 32blit and web builds of the same project ignore `render3d.guard_band` with a CMake warning, because they cannot run the render thread; passing `-DBLIT3D_GUARD_BAND` to them is an error.

In a guard-band build [[sdk::set_screen_mode_3d]] selects the screen size, [[sdk::Renderer3D::render_width]] is the larger frame, and [[sdk::Reprojection3D]] warps from the larger frame to the screen by default ([[sdk::ReprojectionSettings3D::screen_width]] 0 means [[sdk::Renderer3D::screen_width]]). Its `Off` mode and [[sdk::Scene3D::render]] both draw the screen's centre of the larger frame, so turning reprojection off shows the same view.

The band is not free: it is extra pixels the renderer draws on every rendered frame, and it is charged whether or not a warp ever happens. At a 1,480-triangle scene on a Miyoo Mini Plus at 1 GHz, 16 columns (352x264 for a 320x240 screen, 21% more pixels) costs **+11.3%** renderer process CPU and 32 columns (384x288, 44% more pixels) costs **+21.3%**; the procedural fixture gives +13.2% and +27.8%. Widening a band you already have, 16 to 32, is a further **+9.0%**. So turning reprojection on for a project that was built without a band pays that much before the warp costs anything, and the warp itself costs about 5 to 6 ms of the main thread. Reprojection still won its measurements - about 28 to 47 frames per second native against 60 presented - which is why it shipped.

## Overlapping frames instead

`ReprojectionMode3D::Overlap` uses the render thread without warping anything. While the game draws its HUD, presents and updates, the render thread already draws the 3D image recorded for this frame; the next frame shows it. On a dual-core handheld that uses the core that otherwise idles during the game's own work.

- **Every image is a real render**, pixel for pixel what `Off` would have drawn. Characters, moving meshes and alpha-blended sprites need no special handling, and the dynamic filter is ignored.
- **It is shown one frame later**, so controls respond one frame later than with `Off`. Anything you draw over the scene with [[sdk::Scene3D::world_to_screen]], such as a marker on an enemy, is one frame ahead of the image.
- **It helps when the game's own work takes long next to the render.** A game that already holds its frame rate gains only the delay.
- The first frame, and the first after a load, wait for their own render. No depth is captured.

Try it on the device with `SPS_REPROJ=overlap` before choosing it, and judge the controls by feel.

## Linux tuning

On Linux the settings `main_cpu`, `render_cpu`, `main_fifo_priority` and `render_nice` pin the threads to cores and raise the main thread to `SCHED_FIFO` while it warps, so the warp keeps its cadence against the render lanes. `render_nice` applies only to the render thread and the renderer's worker lanes, never to the game's audio or input threads. All are best effort and off by default. A device port tuned from a launch script can read them, and every other setting, from `SPS_REPROJ*` environment variables with [[sdk::reprojection_settings_from_environment]] (`reprojection_3d_environment.hpp`).

## Debugging with the trace

Set [[sdk::ReprojectionSettings3D::trace_frames]] to keep a record of that many frames (reserved up front), and write it as CSV with [[sdk::Reprojection3D::write_trace]] when the game exits. Each [[sdk::ReprojectionTraceRow3D]] holds:

- `kind`: `Direct` (0), `Warp` (1), `WarpAfterRender` (2), `WarpDraining` (3), `WarpAcrossSeam` (4), `QualityRefresh` (5) or `Overlapped` (6). Runs of 2 are loads, cuts or camera jumps; 5 means the warped candidate exceeded its quality limits.
- `record_us`, `wait_us`, `warp_us`, `fill_us`, `overlay_us`: where the main thread's time went.
- `draw_ns - source_record_ns`: how old the warped image was. Old images show more fill.
- `edge_px`: the widest gap at a screen edge before the fill. A large value means the camera outran the renders; a guard band or `lead_ms` helps.
- `native_ms`: the native render time at that frame: measured on native frames, estimated from the render thread's renders while warping. It is the adaptive input, to tune `adaptive_on_ms` and `adaptive_off_ms`, and the seam hold's render time.
- `missing_pixels` and `fill_span_px`: unreliable coverage and maximum gap of the candidate before filling or refreshing. A `QualityRefresh` row names the fresh displayed source; these two fields retain the rejected candidate's measurements.

[[sdk::Reprojection3D::render_rate]] gives the world renders per second live, for a HUD.
