---
title: Game loop and units
order: 50
summary: How init, update and render are called, and the units for time, distance and angles.
---

A game defines three global functions. The engine calls them; the game never calls them itself.

| Function | Called | Put here | Keep out |
| --- | --- | --- | --- |
| `void init()` | Once, before anything else | Screen mode, custom component pools, `game.open()`, loading assets | Work that must repeat |
| `void update(uint32_t time)` | Every 10 ms of game time | Input, movement, AI, collision, scoring, animation state | Drawing, reading files |
| `void render(uint32_t time)` | Once per displayed frame, 60 times a second by default | Clearing the screen, drawing the scene, then the HUD | Changing game state |

## Fixed updates

`update()` always advances the game by [[blit::update_interval_ms]] (10 ms), so the game runs at 100 updates per second whatever the display rate. The engine keeps a clock of game time and runs as many updates as have fallen due before each render:

- If rendering takes 30 ms, the next render is preceded by three updates in a row.
- If the display is faster than 100 Hz, some renders happen with no update in between.

The `time` argument of `update()` is the start of the 10 ms interval being simulated, in milliseconds. It is a timestamp, not a delta: the delta is always `update_interval_ms`. The `time` argument of `render()` is the current time.

Button edges (`blit::buttons.pressed` and `released`) are computed once per update. When several updates run back to back, a press appears in the first of them only, so a one-shot action fires exactly once.

## Speeds and positions

Store speeds per second and positions as `float`, and convert to a step per update:

```cpp
float ball_x = 160.0f;
float ball_speed = 90.0f; // pixels per second

void move_ball() {
  const float step_seconds = blit::update_interval_ms / 1000.0f;
  ball_x = ball_x + ball_speed * step_seconds;
}

void draw_ball() {
  blit::screen.pen = blit::Pen(255, 255, 255);
  blit::screen.circle(blit::Point(int(ball_x), 120), 4);
}
```

Fractions accumulate in the `float` and only become whole pixels when drawing. Moving by one whole pixel per update would instead give 100 pixels per second at best, with no way to go slower than that except by skipping updates.

## Units

| Quantity | Unit | Notes |
| --- | --- | --- |
| Time | Milliseconds, `uint32_t` | [[blit::now]] counts from startup. Wraps after about 49 days; compare with `now - start`, not `<`. |
| Screen coordinates | Pixels, origin at the top-left | x grows to the right, y grows down |
| World positions | World pixels, `float` | `Transform2D::x` and `y`; same axes as the screen |
| Camera | The world pixel shown at screen (0, 0) | Subtract it from a world position to get a screen position |
| Map cells | Whole cells, `blit::Point` | `GameScene::cell_at()` and `cell_center()` convert to and from world pixels |
| 2D rotation | Radians | `Transform2D::rotation` |
| Colours | 0 to 255 per channel | `blit::Pen(r, g, b)` or `blit::Pen(r, g, b, a)` |

The default screen modes are `lores` (160x120) and `hires` (320x240). [[blit::set_screen_mode]] also accepts another size on desktop builds.

## A typical update

With a [[sdk::GameScene]], call `game.update(time)` first. It runs the scene's own systems (screen UI input, effects, and 3D if attached) and tells you whether to skip your own logic this update:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

void run_rules(uint32_t time) {
  // Movement, collisions, scoring...
}

void update(uint32_t time) {
  sdk::GameSceneUpdate frame = game.update(time);
  if (frame.paused) {
    return; // a modal menu is open
  }
  if (frame.consumed) {
    return; // a menu used this update's input
  }
  run_rules(time);
}

void render(uint32_t time) {
  blit::screen.pen = blit::Pen(0, 0, 0);
  blit::screen.clear();
  game.draw(time);
  game.draw_ui();
}
```

## Timed events

Use the update `time` for anything that must happen after a delay. [[blit::PhaseTimer]] in `engine/phase_timer.hpp` times a phase without callbacks:

```cpp
#include "engine/phase_timer.hpp"

blit::PhaseTimer notice_timer;
bool notice_visible = false;

void show_notice(uint32_t time) {
  notice_visible = true;
  notice_timer.start(time);
}

void update_notice(uint32_t time) {
  if (notice_visible && notice_timer.after(2000, time)) {
    notice_visible = false;
  }
}
```

The render rate and smoothing between updates are covered in [Frame pacing and render settings](frame-pacing.md).
