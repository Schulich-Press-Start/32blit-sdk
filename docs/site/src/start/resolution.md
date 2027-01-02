---
title: Resolution and scaling
order: 65
summary: Choosing the 2D screen size and the 3D render size, which of them can change while the game runs, and how each port fits the finished frame to its window or panel.
---

A game draws into `blit::screen`, a framebuffer whose size the game chooses. The port then fits that framebuffer to the real window or panel. This page covers both steps for 2D and 3D games.

## 2D screen size

[[blit::set_screen_mode]] chooses the screen layout and, optionally, its size and pixel format:

| Call | Screen |
| --- | --- |
| `set_screen_mode(blit::ScreenMode::lores)` | 160x120 |
| `set_screen_mode(blit::ScreenMode::hires)` | 320x240 |
| `set_screen_mode(blit::ScreenMode::hires_palette)` | 320x240 with an 8-bit palette (`PixelFormat::P`) |
| `set_screen_mode(blit::ScreenMode::hires, blit::Size(480, 272))` | Any other size, where the port allows it |
| `set_screen_mode(blit::ScreenMode::hires, blit::PixelFormat::RGB565, blit::Size(400, 240))` | Size and pixel format; returns `false` if the port cannot provide them |

Which sizes each port accepts:

| Port | Sizes |
| --- | --- |
| 32blit handheld | 160x120 and 320x240 only. |
| Desktop simulator (SDL) | Any size from 96x96 up to the emulated panel (see [Desktop simulator](#desktop-simulator-sdl)). |
| `32blit-linux` (Linux handhelds) | Any size from 96x96 up to the display's native size. |
| Browser (Emscripten) | 160x120 and 320x240. |

A size the port does not accept leaves the current screen unchanged. Use the overload that returns `bool` when you ask for a non-default size, and fall back to 320x240 if it fails.

### Changing the size while the game runs

A game can call `set_screen_mode` at any time, not only in `init()`, for example from an options menu. The SDL simulator and `32blit-linux` keep one framebuffer large enough for the biggest accepted size, use the new size from the frame being drawn, fit it to the panel again and clear the old borders. `32blit-linux/test-games/screen-sizes` switches between six sizes while it runs.

Call it from `update()` or at the start of `render()`, never in the middle of drawing a frame, and redraw everything afterwards: the new framebuffer does not keep the old picture. `blit::screen` is replaced, so read its size again from `blit::screen.bounds`.

```cpp
#include "32blit.hpp"

bool large_screen = false;

// Called from an options menu. Falls back to 320x240 if the port cannot show 400x240.
void toggle_screen_size() {
  large_screen = !large_screen;
  if(large_screen && blit::set_screen_mode(blit::ScreenMode::hires, blit::PixelFormat::RGB, blit::Size(400, 240))) {
    return;
  }
  large_screen = false;
  blit::set_screen_mode(blit::ScreenMode::hires);
}
```

Game code that lays out a HUD or a camera from fixed numbers breaks when the size changes; compute positions from `blit::screen.bounds.w` and `blit::screen.bounds.h`.

## 3D render size

The 3D renderer draws at one size, chosen when the game is built: 160x120, 320x240, 480x272 or 640x480, set by the CMake variables `BLIT3D_WIDTH` and `BLIT3D_HEIGHT`. An editor project saves its choice as `render3d` in `blit-project.json` (**File > Project Rendering > 3D Resolution**; see [Project Rendering](../editor/projects.md#project-rendering)), and that choice overrides the CMake values when the project is built.

**A game cannot change its 3D render size while it runs.** [[sdk::Renderer3D::render_width]] and [[sdk::Renderer3D::render_height]] return the compiled size, and [[sdk::Renderer3D::render]] rejects a surface of any other size with `InvalidSurface`. To offer a choice of 3D size, ship a separate build per size.

Only the editor contains the renderer at all four sizes, built with `BLIT3D_RENDER_VARIANTS`, so that **View > Viewport resolution** can switch its views; see [Viewport resolution](../editor/projects.md#viewport-resolution). Games never set that option.

[[sdk::set_screen_mode_3d]] sets the screen to an RGB565 framebuffer of exactly the compiled screen size ([[sdk::Renderer3D::screen_width]] by [[sdk::Renderer3D::screen_height]]), which is the render size unless the build has a [guard band](#guard-band) or an [output scale](#output-scale). Call it in `init()`. It returns `false`, and logs the size it wanted, when the port cannot show that size, for example 480x272 on the 32blit handheld or on a desktop simulator started with a smaller `--panel`. Lay out a 3D game's HUD from the screen size, not the render size.

A 3D game can still switch to another 2D screen mode for a menu or a cutscene, and back with `set_screen_mode_3d()` before it renders 3D again.

```cpp
#include "three_d.hpp"

bool showing_map = false;

// Show a 2D map screen at 320x240, then return to the 3D view.
void set_map_screen(bool show) {
  showing_map = show;
  if(show) {
    blit::set_screen_mode(blit::ScreenMode::hires);
  } else {
    sdk::set_screen_mode_3d();
  }
}
```

### Guard band

A game that uses [3D reprojection](3d-reprojection.md) can render a frame slightly larger than its screen, so the warp has real pixels at the screen edge it moves toward instead of filling them. That margin is the *guard band*. It is set when the game is built, in columns added on each side of the screen; the rows added at the top and bottom are three quarters of that:

| `guard_band` | 160x120 screen | 320x240 screen | 480x272 screen | 640x480 screen |
| --- | --- | --- | --- | --- |
| 0 (default) | 160x120 | 320x240 | 480x272 | 640x480 |
| 16 | 192x144 | 352x264 | 512x296 | 672x504 |
| 32 | 224x168 | 384x288 | 544x320 | 704x528 |

Choose it in the editor with **File > Project Rendering > Guard band** (see [Project Rendering](../editor/projects.md#project-rendering)), which saves `"guard_band": 16` inside `render3d` in `blit-project.json`, next to `width` and `height`. A project without `render3d` can pass `-DBLIT3D_GUARD_BAND=16` to CMake instead. A guard band needs the reprojection render thread, which the 32blit handheld and web (Emscripten) builds do not have: their builds of the same project ignore `render3d.guard_band` with a CMake warning and render exactly the screen, and passing `-DBLIT3D_GUARD_BAND` to them is an error. The editor's own views never have one.

With a guard band, [[sdk::Renderer3D::render_width]] and [[sdk::Renderer3D::render_height]] give the larger frame and the screen keeps the profile's size. [[sdk::Scene3D::render]] (and so `GameScene3D::render_or_report`) accepts a screen-sized surface: it renders the wider frame at the same pixels per world unit and copies its centre to the screen, so the screen shows the same view as a build without the band. The cost is the larger render, 21% more pixels at 16 columns for 320x240, plus one more render-sized frame of memory. Measured on a 1,480-triangle scene on a Miyoo Mini Plus at 1 GHz, that is **+11.3%** renderer process CPU at 16 columns and **+21.3%** at 32; it is charged on every rendered frame, even in `Off` mode, so a project that turns reprojection on later pays it whether or not a warp runs. The Miyoo measurements of reprojection's `Always` mode used 352x264 for a 320x240 screen.

### Output scale

A handheld with a 640x480 panel shows a 320x240 game doubled, text and HUD included. With an *output scale* of 2 the game's screen is 640x480 while the 3D picture is still rendered at 320x240: the SDK enlarges the finished picture into the screen once, and everything the game draws afterwards has the panel's full resolution.

| `output_scale` | 160x120 3D | 320x240 3D | 480x272 or 640x480 3D |
| --- | --- | --- | --- |
| 1 (default) | 160x120 screen | 320x240 screen | the same size |
| 2 | 320x240 screen | 640x480 screen | not available |

Turn it on in the editor with **File > Project Rendering > Sharp text and HUD (2x)**, which saves it in `blit-project.json` next to the size, `"render3d": {"width": 320, "height": 240, "output_scale": 2}`, or pass `-DBLIT3D_OUTPUT_SCALE=2` to CMake in a project without `render3d`. The 32blit handheld and the web page have no 640x480 screen: their builds of a 320x240 project ignore the saved setting with a CMake warning. On the desktop, the game opens with a 640x480 panel.

**Use it when** the game has text or a detailed HUD and the panel is at least twice the 3D size. Leave it at 1 when the HUD is pixel art at the 3D resolution, or when the frame time has no room: see the cost below.

What changes in the game:

- [[sdk::Renderer3D::screen_width]] and [[sdk::Renderer3D::screen_height]] give the screen, 640x480. [[sdk::Renderer3D::render_width]] and [[sdk::Renderer3D::render_height]] stay the 3D size. [[sdk::Renderer3D::output_scale]] is the factor between them.
- Draw the scene first and the HUD after it. Fixed positions written for 320x240 end up in the top-left quarter; compute them from the screen size, or multiply them by `output_scale()`.
- **HUD art and fonts need double-size versions to gain anything.** An 8-pixel font drawn as before is sharp but half as tall on the panel; an image drawn at twice its size looks the same as without the setting.
- Screen coordinates are screen pixels everywhere: `blit::pointer`, [[sdk::Scene3D::world_to_screen]], [[sdk::Scene3D::pick]] and [[sdk::Scene3D::pointer]]. A speed in pixels, such as mouse look, needs dividing by the scale.
- Post effects and the sprites [3D reprojection](3d-reprojection.md) draws over a warp belong to the 3D picture, so they are drawn at the 3D size and enlarged with it.
- A game that calls [[sdk::Renderer3D::render]] itself, without a scene, renders to a surface of the render size and enlarges it with [[sdk::upscale3d]].

#### Smoothing edges

[[sdk::Scene3D::set_upscale_filter]] chooses how the picture is enlarged, at any time:

| Filter | Result |
| --- | --- |
| `Nearest` (default) | Every 3D pixel becomes an exact 2x2 block, the same picture the panel's own doubling gives. |
| `Edges` | The corners of stair steps along strong edges are blended. Flat areas, dithered gradients, single pixels and one-pixel lines stay exact. |

`Edges` softens silhouettes; it adds no detail and is not a replacement for rendering at a higher size. Offer it as an option:

```cpp
#include "scene_3d_game.hpp"

// Called from an options menu.
void toggle_smooth_edges(sdk::GameScene3D &view) {
  const bool smooth = view.scene().upscale_filter() == sdk::UpscaleFilter3D::Edges;
  view.scene().set_upscale_filter(smooth ? sdk::UpscaleFilter3D::Nearest : sdk::UpscaleFilter3D::Edges);
}
```

#### Memory and cost

- **Memory** at 320x240: one more 150 KiB frame, and a second one when the game uses reprojection. A build with a guard band already has both and needs no more. The screen itself takes 600 KiB instead of 150 KiB; the desktop simulator and `32blit-linux` reserve it for their panel either way.
- **Enlarging** happens once per presented frame, on the thread that draws. On a Miyoo Mini Plus at 1 GHz, 320x240 to 640x480 takes about 1.2 ms with `Nearest` and 1.9 to 2.5 ms with `Edges`. It replaces the copy that a guard band or `Overlap` makes anyway.
- **The HUD** covers four times the pixels: filled boxes, images and text at double size cost about four times as much to draw.
- **Presenting** can cost more as well. `32blit-linux` converts every screen pixel to the panel's format, and now has four times as many of them instead of repeating each one.

In a whole game the cost is small but not free. `examples/cold-circuit`, which ships with an output scale of 2, presented 57.7 frames per second instead of 59.3 while walking and shooting on that device, and 59.4 instead of 59.7 while turning (`Overlap`, 60 FPS cap, measured with the faster billboard drawing). In `Off` mode it was 56.1 instead of 59.1, and 58.8 instead of 59.7.

Nothing is allocated per frame. Measure the enlargement alone on a device with `blit_upscale_3d_bench` (see `docs/3DPerformance.md`).

## Fitting the frame to the display

Each port scales the finished framebuffer to its window or panel. None of them changes the game's own pixels: scaling happens after `render()`.

### Desktop simulator (SDL)

- The emulated panel is 320x240 by default. A 3D game with a larger screen opens with a panel of that size, so you can start it with a double-click. `--panel WxH` chooses another panel, for example `game.exe --panel 480x272` to see a 2D game on a 16:9 handheld. The game's screen must fit inside the panel.
- The screen is drawn on the panel at the largest whole-number scale that fits, centred with black borders. A 320x240 screen fills a 320x240 panel; on a 480x272 panel it shows at 1x with borders, and on a 640x480 panel at 2x.
- The window opens at about twice the panel size (adjusted for the display's scaling on Windows) and can be resized or made full screen with `--fullscreen`. The panel is scaled into the window by whole numbers too, so pixels stay square and sharp.

### Linux handhelds (`32blit-linux`)

- The panel is the display's native mode. The game's screen is shown at the largest whole-number scale that fits, centred with black borders (letterboxed). On a 480x272 panel, 160x120 shows at 2x and 320x240 at 1x. On a 640x480 panel, 320x240 shows at 2x and fills the screen.
- `--display auto|drm|fbdev` chooses DRM/KMS (page flips, no tearing) or the framebuffer device.
- `--scaler auto|on|off` chooses, with DRM, whether the display engine or the CPU does the enlargement. The display engine saves CPU work (four times fewer written pixels at 2x) but may smooth the pixels; `auto` uses it only when it offers sharp nearest-neighbour scaling.

See `32blit-linux/README.md` in the SDK for every option.

### Example: Miyoo Mini Plus

The Miyoo Mini Plus has a 640x480 panel. A 3D game built at 320x240 is shown at 2x and fills the panel, so the renderer draws a quarter of the panel's pixels. All the Miyoo measurements in `docs/3DPerformance.md` use this setup. The measured builds presented frames through a device-specific helper that does the 2x enlargement and rotation; that helper is not part of the SDK, but the fit is the same whole-number 2x that `32blit-linux` uses on a 640x480 panel.

## Choosing a 3D size

Smaller sizes cost less memory and less time. The framebuffer alone is two bytes per pixel; the renderer's depth and band buffers come on top and also grow with the size.

| Render size | Pixels | Relative to 320x240 | RGB565 framebuffer | Fits a 640x480 panel at |
| --- | ---: | ---: | ---: | --- |
| 160x120 | 19,200 | 0.25x | 37.5 KiB | 4x |
| 320x240 | 76,800 | 1x | 150 KiB | 2x |
| 480x272 | 130,560 | 1.7x | 255 KiB | 1x, with borders |
| 640x480 | 307,200 | 4x | 600 KiB | 1x |

Choose 640x480 only for simple scenes. A private test game with animated characters and effects ran at 53.7 fps at 320x240 on a Miyoo Mini Plus at 1 GHz and at 18.6 fps at 640x480, with gaps in the sound. Other sizes have not been measured. At 320x240 on the same device, a private test game's Town scene ran at 54.3 fps and its Route scene at 31.8 fps with textures, shadows and Gouraud lighting; textured triangle filling took about half the frame time. See [3D performance and pitfalls](3d-performance.md) for these numbers and their scope. Pixel-filling work grows with the pixel count, but triangle setup and scene work do not, so another size will not scale exactly with the "Relative" column; measure it on the device.

The 32blit handheld supports only 160x120 and 320x240. For a Linux handheld, pick the size whose whole-number scale fills the panel: 320x240 for a 640x480 panel, 480x272 for a 480x272 panel.
