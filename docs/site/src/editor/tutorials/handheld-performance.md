---
title: Make it run well on the handheld
nav_title: Run well on a handheld
order: 120
summary: Measure what a 3D scene costs, learn which effects take the most time, switch off the right things first, and choose a frame mode without code.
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

- **Use a Release build.** **Run** makes a Debug build. Your own code is slower in it, and so are the times. In the project folder, run:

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
| A [painted sky](../../start/3d-scenes.md#a-painted-sky) that fills the screen | 0.8 to 1.4 ms |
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
7. **Clouds.** In `Sky3D`, set the **Type** of the clouds to **None**.
8. **Still lights.** [Bake](lights-and-shadows.md#8-bake-the-light-that-never-moves) lamps that never change. Four point lights cost about 20% with **Gouraud** and 10% with **Flat**. Baked light costs nothing extra.

Two settings do more harm than you may expect:

- **3D Resolution** 640x480 has four times as many pixels. A test game fell from 54 to 19 frames per second. Stay at 320x240. For sharp text, use **File > Project Rendering > Sharp text and HUD (2x)**, which costs a little over 1 ms plus the larger HUD.
- `filter` **PixelArt** can add more than half to the drawing time. Use it on a few meshes you see up close.

## 6. Use both processor cores

The Miyoo Mini Plus has two cores. A 3D project made with **File > New Project...** already draws with both, so there is nothing to do. In a test scene this made the picture ready in 43% less time.

An older project, or one with its own build settings, may draw with one. See [Build settings for Linux handhelds](../../start/3d-performance.md#build-settings-for-linux-handhelds).

## 7. Choose a frame mode

If the picture is still too slow, change how it is made. Stop the game, save everything, and choose **File > Project Rendering > 3D Frame Mode**. The next **Run** uses it. You need no code.

| Mode | What it does | Use it when |
| --- | --- | --- |
| **Off** | Draws, then shows. The default. | The game is fast enough. |
| **Overlap** | Draws the next picture while the game does its other work. Everything appears one frame later. | Game code, HUD and drawing together take too long. |
| **Adaptive** | Works like **Off**, and like **Always** while the scene is too slow. | Only some places are slow. |
| **Always** | Moves the last picture to follow the camera while the next one is drawn. | The world is too heavy everywhere, and little in it moves. |

Try **Overlap** first: every picture is exact. In a test game it raised the rate from 55 to 60 frames per second. With it, the 3D time on the screen is only the time your game waits for the picture, so compare the frame rate instead.

**Always** and **Adaptive** can smear the edges of the picture, and moving meshes move in steps. [Choose a mode without code](../../start/3d-reprojection.md#choose-a-mode-without-code) explains what each mode costs.

If 60 is out of reach, a steady 30 looks better than a rate that jumps. Choose **File > Project Rendering**, set **Render target (FPS)** to `30`, turn on **Motion interpolation** and click **Save Rendering**.

## Common mistakes

| Problem | Fix |
| --- | --- |
| The times on the PC look too high. | You measured a Debug build. Build Release. |
| The frame rate does not change, whatever you switch off. | It is already at its limit of 60. Watch the 3D time. |
| A setting helped on the PC but not on the handheld. | The two are different. Trust the handheld. |
| The Release game starts with an error about the screen size. | Start it with `--panel 320x240`, or the size of your 3D Resolution. |
| You hid things behind a wall and nothing got faster. | Hidden things still cost time. Turn `visible` off, or use [rooms and doors](../rooms-portals.md). |
| It is fast at first and slow after a few minutes. | The times here are short tests. Play for longer on the handheld. |

## Where to go next

- [3D performance and pitfalls](../../start/3d-performance.md) has the full list with exact numbers, and `docs/3DPerformance.md` in the SDK shows how each was measured.
- `examples/amberwell-courtyard` and `examples/cold-circuit` are complete games that use these settings.
