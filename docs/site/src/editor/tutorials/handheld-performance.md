---
title: Make it run well on the handheld
nav_title: Run well on a handheld
order: 120
summary: Measure what a 3D scene costs, learn which effects take the most time, switch off the right things first, and choose a frame mode.
---

In this tutorial you put numbers on the screen, find out what your scene spends its time on, and make it faster. A PC draws the courtyard without effort. The SDK draws 3D on the processor, and the processor of a Miyoo handheld is much slower, so what you choose matters there.

You will need:

- The project from [Your first 3D scene](first-3d-scene.md), with as many of the later tutorials as you like.
- To be sure of the result: the handheld itself.

## 1. Know your budget

To show 60 pictures per second, a game has 16.7 milliseconds (ms) for each one. At 30 per second it has 33.3 ms. Everything must fit in that time: drawing, game code, sound and the HUD.

## 2. Show the numbers

Add one line to the `#include` lines at the top of `game.cpp`:

```cpp chain=world3d
#include <cstdio>
```

Add this above `render()`, and replace `render()`:

```cpp chain=world3d
blit::FrameRateCounter frame_rate;
uint32_t draw_time_us = 0;

// Show the frame rate, the time the 3D picture takes, and how much is in it.
void show_costs() {
  frame_rate.frame(blit::now());
  blit::draw_fps(blit::screen, frame_rate, blit::Point(2, 2));

  const sdk::Scene3DStats stats = view->scene().stats();
  char line[80];
  std::snprintf(line, sizeof(line), "3D %u us  draws %u  triangles %u", unsigned(draw_time_us),
                unsigned(stats.active_draws), unsigned(stats.session.submitted_triangles));
  blit::screen.pen = blit::Pen(255, 255, 255);
  blit::screen.text(line, blit::minimal_font, blit::Point(2, 14));
}

void render(uint32_t time) {
  if(ready) {
    const uint32_t start = blit::now_us();
    view->render_or_report(blit::screen);
    draw_time_us = blit::us_diff(start, blit::now_us());
  } else {
    game.draw(time);
  }
  game.draw_ui();
  if(ready) {
    show_costs();
  }
}
```

Click **Run**. Two lines appear at the top left. 1000 us is 1 ms, so `3D 5200 us` means 5.2 ms.

<!-- shot: tut-handheld/costs.png | The running game with the two lines of numbers at the top left; project My World -->

- The **frame rate** tells you whether the game is fast enough. It stops at 60, so it cannot tell you how much time is left.
- The **3D time** tells you that. Watch it while you change things.

## 3. Measure the right way

- **Use a Release build.** **Run** makes a Debug build, which is much slower. In the project folder, run:

  ```text
  cmake --build build-windows --config Release --target game
  build-windows\Release\game.exe --panel 320x240
  ```

- **Measure on the handheld.** The PC shows you which of two scenes is slower. It does not tell you the speed on the handheld. The SDK's `32blit-linux/README.md` describes that build. There, `--fps` shows the frame rate without any code.
- **Change one thing at a time**, from the same place, looking the same way.
- **Look at the worst place**, not the best. Stand close to the fire, or look at the whole level.

## 4. What costs time

These times were measured on a Miyoo Mini Plus at 1 GHz with a 320x240 picture, and are rounded. Most used two drawing threads (step 6). Your scene will differ, so use them to compare, not to add up exactly.

| What | Extra time per frame |
| --- | --- |
| Sky without clouds | 0.2 ms |
| Sky with clouds | 0.6 ms |
| Fog | 0.5 ms |
| Rain / snow at full `amount` | 0.6 ms / 0.4 ms |
| Lens flare, while you see the sun | 0.6 ms |
| One small spot light | 0.5 ms |
| One spot light over more than half of the screen | 1.5 ms |
| 16 round shadows | 0.4 ms |
| An animated character of 1,000 vertices | 0.7 ms |
| Glow (`PostFx3D` bloom) with dark corners | 1.3 ms |
| A gold ball that fills over half of the screen, instead of a textured one | 1 ms |

The `keeper` has 421 vertices, so animating it costs about 0.3 ms. Particles have not been measured on a handheld yet. The estimate is 0.05 to 0.2 ms for an effect a few metres away, and up to 1.2 ms for smoke right in front of the camera.

One effect is cheap. Eight effects together are not: a third of your time can be gone before the first wall is drawn.

Effects that cover **many pixels** cost the most. The same fire is cheap far away and expensive close up.

## 5. What to switch off first

Go from top to bottom and stop when the game is fast enough. Measure after each step. The percentages are the processor time saved in one test scene with about 1,500 triangles.

1. **Hidden insides.** Select each closed mesh, open **Advanced / all fields** and turn `double_sided` off. The fountain, the crates and the walls are closed. This saved 40%. If a face disappears, turn it on again for that mesh.
2. **Ground shadows.** Turn `cast_shadows` off on everything except the characters. Or use `RoundShadow3D` instead.
3. **Smooth lighting.** Set `lighting` to **Flat** on floors, walls and crates. This saved another 35%. Shapes with flat sides look almost the same.
4. **Glow.** Turn `bloom_enabled` off in `PostFx3D`.
5. **Large light pools.** Make the `angle` or the `range` of a spot light smaller. Keep all pools together under about 40% of the screen.
6. **Particles.** Lower `amount` first, then `size`.
7. **Clouds.** Set `clouds` to `0`.
8. **Still lights.** [Bake](lights-and-shadows.md#8-bake-the-light-that-never-moves) lamps that never change. Four point lights cost about 20% with **Gouraud** and 10% with **Flat**. Baked light costs nothing extra.

Two settings do more harm than you may expect:

- **3D Resolution** 640x480 has four times as many pixels. A test game fell from 54 to 19 frames per second. Stay at 320x240. For sharp text, use **File > Project Rendering > Sharp text and HUD (2x)**, which costs a little over 1 ms plus the larger HUD.
- `filter` **PixelArt** can add more than half to the drawing time. Use it on a few meshes you see up close.

## 6. Use both processor cores

The Miyoo Mini Plus has two cores. Let the renderer use both: add these lines to `CMakeLists.txt`, above `find_package`:

```text
set(BLIT3D_RENDER_THREADS 2 CACHE STRING "Blit3D native rendering threads (1 or 2)")
set(BLIT3D_BANDS 4 CACHE STRING "Blit3D rendering bands")
```

Then click **Stop** if the game runs, delete the `build-windows` folder in Windows Explorer and build again. CMake remembers the old values in that folder and would ignore the new ones.

In a test scene the picture was ready in 43% less time.

## 7. Choose a frame mode

If the picture is still too slow, change when it is drawn. You choose the mode in code. The editor has no setting for it.

| Mode | What it does | Use it when |
| --- | --- | --- |
| `Off` | Draws, then shows. The default. | The game is fast enough. |
| `Overlap` | Draws the next picture while the game does its other work. Everything appears one frame later. | Game code, HUD and drawing together take too long. |
| `Adaptive` | Draws normally, and moves the last picture to fit the camera while the scene is too slow. | Only some places are slow. |
| `Always` | Always does that when the quality is good enough. | The world is too heavy everywhere, and little in it moves. |

`Overlap` is the safe one to try first: every picture is real. In a test game it raised the rate from 55 to 60 frames per second. To use it, add:

```cpp chain=world3d
std::unique_ptr<sdk::Reprojection3D> frames;

// The game's camera at the time of this picture.
bool find_camera(uint32_t time, sdk::Camera3DValue &camera) {
  const sdk::Entity entity = game.world.find("camera");
  const sdk::Camera3D *lens = game.world.get<sdk::Camera3D>(entity);
  sdk::Transform3D pose;
  if(lens == nullptr || !game.sample_render_transform(entity, time, pose)) {
    return false;
  }
  return sdk::to_camera3d_value(pose, *lens, camera) == nullptr;
}

void draw_world(uint32_t time) {
  sdk::Camera3DValue camera;
  sdk::Error3D error = sdk::Error3D::None;
  if(!find_camera(time, camera) || !frames->render(blit::screen, camera, {}, error)) {
    view->render_or_report(blit::screen);
  }
}
```

Put `frames` below the line that declares `view`. Create it in `init()`:

```cpp chain=world3d
void init() {
  if(!sdk::set_screen_mode_3d()) {
    return;
  }
  view = std::make_unique<sdk::GameScene3D>(game);
  sdk::ReprojectionSettings3D settings;
  settings.mode = sdk::ReprojectionMode3D::Overlap;
  frames = std::make_unique<sdk::Reprojection3D>(view->scene(), settings);
  view->attach(frames.get());
  ready = game.open();
}
```

In `render()`, replace `view->render_or_report(blit::screen);` with `draw_world(time);`.

With `Overlap`, the 3D time on the screen is only the time your game waits for the picture. Compare the frame rate instead.

`Adaptive` and `Always` can smear the picture, and moving things need extra care. Read [3D reprojection](../../start/3d-reprojection.md) before you use them.

If 60 is out of reach, a steady 30 looks better than a rate that jumps. Choose **File > Project Rendering**, set **Render target (FPS)** to `30`, turn on **Motion interpolation** and click **Save Rendering**.

## Common mistakes

| Problem | Fix |
| --- | --- |
| The game is slow on the PC. | You measured a Debug build. Build Release. |
| The frame rate does not change, whatever you switch off. | It is already at its limit of 60. Watch the 3D time. |
| A setting helped on the PC but not on the handheld. | The two are different. Trust the handheld. |
| The Release game starts with an error about the screen size. | Start it with `--panel 320x240`, or the size of your 3D Resolution. |
| You hid things behind a wall and nothing got faster. | Hidden things still cost time. Turn `visible` off, or use [rooms and doors](../rooms-portals.md). |
| It is fast at first and slow after a few minutes. | The times here are short tests. Play for longer on the handheld. |

## Where to go next

- [3D performance and pitfalls](../../start/3d-performance.md) has the full list with exact numbers, and `docs/3DPerformance.md` in the SDK shows how each was measured.
- `examples/amberwell-courtyard` and `examples/cold-circuit` are complete games that use these settings.
