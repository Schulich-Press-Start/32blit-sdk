---
title: Frame pacing and render settings
order: 60
summary: The render rate, the render_fps and motion_interpolation project settings, smoothing motion between updates, and measuring the frame rate.
---

Updates and rendering run on separate schedules. Updates always run every 10 ms of game time (see [Game loop and units](game-loop.md)). Rendering runs at a target rate that you choose, 60 frames per second by default.

## The render rate

| Call | Does |
| --- | --- |
| [[blit::set_render_rate]] | Sets the target from 1 to [[blit::max_render_rate]] (240) frames per second. Returns `false` and keeps the old rate for other values. |
| [[blit::render_rate]] | Returns the current target. |

The rate is a target, not a promise. The port waits for each render deadline; when a frame runs late it does not queue the missed frames, it simply renders the next one as soon as it can. Updates still run for all the game time that passed, so a slow render makes the game look less smooth but never slows the game down.

A render rate above 100 frames per second shows some frames without an update in between. Without motion interpolation (below) those frames repeat the previous picture.

## Project render settings

A scene game reads two settings from `blit-project.json`:

| Key | Values | Default |
| --- | --- | --- |
| `render_fps` | Whole number from 1 to 240 | 60 |
| `motion_interpolation` | `true` or `false` | `false` |

```json
{
  "scene": "scenes/main.scene",
  "render_fps": 120,
  "motion_interpolation": true
}
```

`GameScene::open()` applies both when it loads a scene successfully. A value of the wrong type or out of range makes `open()` fail and log the reason. In the editor, choose **File > Project Rendering**, enter the **Render target (FPS)**, tick **Motion interpolation** and click **Save Rendering**. Restart the game to apply new values.

## Motion interpolation

With motion interpolation on, `GameScene` remembers each entity's `Transform2D` (and `Transform3D`) after the last two updates and draws sprites and cameras at a position between them, matching how far the render time is into the current update interval. Movement then looks smooth at any render rate, at the cost of drawing up to one update (10 ms) behind the simulation.

It changes only drawing. Your game code, collisions and saved state always see the real positions.

Turn it on or off from code with [[GameScene::set_motion_interpolation]]. It reserves a snapshot for every entity slot, so it can fail (and return `false`) when memory is short.

Every successful scene load restarts the interpolation history. When you move an entity by a large jump inside the same scene (a teleport or a respawn), call [[GameScene::reset_render_interpolation]] afterwards so it does not appear to slide across the screen:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

void respawn_player(float x, float y) {
  sdk::Transform2D *player = game.position("player");
  if (player == nullptr) {
    return;
  }
  player->x = x;
  player->y = y;
  game.reset_render_interpolation();
}
```

### Drawing your own objects smoothly

`GameScene::draw()` already interpolates the things it draws. For something you draw yourself, ask for the interpolated pose with [[GameScene::sample_render_transform]]. When interpolation is off it returns the live `Transform2D`:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

void draw_marker(uint32_t time, blit::Point camera) {
  sdk::Entity player = game.world.find("player");
  sdk::Transform2D pose;
  if (!game.sample_render_transform(player, time, pose)) {
    return;
  }
  blit::screen.pen = blit::Pen(255, 220, 100);
  blit::screen.circle(blit::Point(int(pose.x) - camera.x, int(pose.y) - camera.y - 12), 2);
}
```

Without a `GameScene`, [[blit::fixed_update_alpha]] (in `engine/update_hooks.hpp`) returns how far a render time is into the interval after the last update, from 0 to 1. Keep the previous and current positions yourself and blend them with that value.

## Measuring the frame rate

[[blit::FrameRateCounter]] counts completed renders over one-second windows, and [[blit::draw_fps]] draws its result:

```cpp
blit::FrameRateCounter frame_counter;

void draw_frame_rate() {
  frame_counter.frame(blit::now());
  blit::draw_fps(blit::screen, frame_counter, blit::Point(2, 2));
}
```

Call it at the end of `render()`.

On the desktop, the window title shows `[SLOW]` while the work of a frame (or a single call into your code) takes longer than 16.6 ms, and `[FROZEN]` when one call into your code has been running for a second or more. Use the [[blit::Profiler]] to find out which part is slow.

## 3D render size

The 3D renderer draws at a size fixed when the game is built: 160x120, 320x240, 480x272 or 640x480. A project chooses it with `"render3d": {"width": 480, "height": 272}` in `blit-project.json` (the editor's **File > Project Rendering > 3D Resolution**). See the [3D renderer](../api/three_d.md) page.
