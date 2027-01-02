---
title: Pong, step by step
nav_title: Pong
order: 37
summary: Read and change a small, complete game. A paddle that stops at the rails, a ball that bounces and never passes through a paddle, a computer player and the score.
---

This page explains the rules of Pong in the order you would write them. The finished game is in the SDK at `examples/team-pong`. Open that folder with **File > Open Project...** and click **Run** to play it: up and down move, <kbd>Z</kbd> serves and <kbd>X</kbd> starts again.

![Pong, waiting for the serve](../images/start/pong.png)

If you have not used the editor before, start with [Your first game](first-game/your-first-game.md). It shows every click. This page is about the code.

## The scene

`scenes/pong.scene` has three entities. The court is in the map `scenes/pong.map`.

| Entity | Position | Components |
| --- | --- | --- |
| `player` | 24, 120 | `Transform2D`, `Sprite`, `BoxCollider2D`, `PaddleDrive`, from the prefab `paddle` |
| `opponent` | 296, 120 | The same prefab, with its own `PaddleDrive` values |
| `ball` | 160, 120 | `Transform2D`, `Sprite`, `BoxCollider2D` |

Each box is centred on its entity. A paddle is 10 by 36 pixels, so its `offset_x` is -5 and its `offset_y` is -18. The rules below use these boxes, not the pictures. You can change the art or the size in the editor and the game still works.

## Open the scene

```cpp chain=pong
#include "32blit.hpp"
#include "game_scene.hpp"

#include <algorithm>

sdk::GameScene game;

// The inner edges of the top and bottom rail, in pixels.
const float court_top = 24.0f;
const float court_bottom = 216.0f;
// Seconds in one update.
const float tick_seconds = blit::update_interval_ms / 1000.0f;

void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  game.open();
}

void update(uint32_t time) {
  game.update(time);
}

void render(uint32_t time) {
  blit::screen.pen = blit::Pen(16, 25, 45);
  blit::screen.clear();
  game.draw(time);
}
```

## Keep a paddle between the rails

The edge of the paddle must stop at the rail, not its middle. The limits therefore come from the box: where can the entity be so that the top of the box is at the top rail, and where so that the bottom of the box is at the bottom rail?

```cpp chain=pong
// Move a paddle vertically without letting its collision box cross a rail.
void move_paddle(sdk::Transform2D &paddle, const sdk::BoxCollider2D &box, float distance) {
  const float top = court_top - box.offset_y;
  const float bottom = court_bottom - box.offset_y - box.height;
  paddle.y = std::clamp(paddle.y + distance, top, bottom);
}

// Move the player's paddle with the D-pad at 170 pixels per second.
void move_player() {
  sdk::Transform2D *paddle = game.position("player");
  const sdk::BoxCollider2D *box = game.collider("player");
  if(paddle == nullptr || box == nullptr) {
    return;
  }
  move_paddle(*paddle, *box, blit::held_dpad().y * 170.0f * tick_seconds);
}
```

`held_dpad().y` is -1 for up, 1 for down and 0 for neither. Pixels per second times the seconds in one update gives the distance for this update.

## Move the ball and bounce it off the rails

The ball has a speed in each direction. At a rail only the vertical speed changes its sign.

```cpp chain=pong
float ball_vx = -190.0f;
float ball_vy = 74.0f;

// Move the ball one update and bounce it off the top or bottom rail.
void advance_ball(sdk::Transform2D &ball, const sdk::BoxCollider2D &box) {
  ball.x += ball_vx * tick_seconds;
  ball.y += ball_vy * tick_seconds;

  const float top = court_top - box.offset_y;
  const float bottom = court_bottom - box.offset_y - box.height;
  if(ball.y < top && ball_vy < 0.0f) {
    ball.y = top;
    ball_vy = -ball_vy;
  }
  if(ball.y > bottom && ball_vy > 0.0f) {
    ball.y = bottom;
    ball_vy = -ball_vy;
  }
}
```

Two details matter here. The ball is put back exactly at the rail, so it never sits inside it. And it only turns round when it is moving towards the rail, so it cannot turn twice and get stuck.

## Return the ball from a paddle

The easy test is "do the two boxes overlap?". It fails when the ball is fast: in one update it can jump from one side of the paddle to the other and never overlap it.

Instead, compare the ball before and after its move. If its front edge was before the face of the paddle and is now past it, it hit the paddle during this update.

```cpp chain=pong
// Bounce the ball only if its leading edge crosses the face of a paddle.
bool return_hit(sdk::Transform2D &ball, const sdk::Box &before, const sdk::Box &next, const sdk::Box &paddle) {
  if(next.top >= paddle.bottom || next.bottom <= paddle.top) {
    return false;
  }

  if(ball_vx > 0.0f && before.right <= paddle.left && next.right >= paddle.left) {
    ball.x += paddle.left - next.right;
  } else if(ball_vx < 0.0f && before.left >= paddle.right && next.left <= paddle.right) {
    ball.x += paddle.right - next.left;
  } else {
    return false;
  }

  ball_vx = -ball_vx;
  // A centre hit flies straight; a hit near an end gives a steeper return.
  const float half_height = (paddle.bottom - paddle.top) / 2.0f;
  const float offset = (sdk::center_y(next) - sdk::center_y(paddle)) / half_height;
  ball_vy = std::clamp(offset, -1.0f, 1.0f) * 150.0f;
  return true;
}
```

`offset` is 0 in the middle of the paddle, -1 at its top end and 1 at its bottom end. Multiplied by 150 it becomes the new vertical speed, so the player can aim.

## A computer player that can lose

The computer moves its paddle towards the ball, but no further than its speed allows in one update. At 92 pixels per second it is slower than the player and misses steep returns.

```cpp chain=pong
// Chase the ball without moving farther than the computer can travel in one update.
void move_computer(const sdk::Box &ball) {
  sdk::Transform2D *paddle = game.position("opponent");
  const sdk::BoxCollider2D *box = game.collider("opponent");
  if(paddle == nullptr || box == nullptr) {
    return;
  }
  const float step = 92.0f * tick_seconds;
  const float gap = sdk::center_y(ball) - sdk::center_y(sdk::bounds(*paddle, *box));
  move_paddle(*paddle, *box, std::clamp(gap, -step, step));
}
```

`std::clamp(gap, -step, step)` stops exactly at the ball's height when the ball is close. Without it the paddle would shake.

## Count the points

A point counts when the whole ball has left the court, so the test uses the far edge of its box.

```cpp chain=pong
int player_score = 0;
int computer_score = 0;

// Award a point when the whole ball has left the court, then put it back in the middle.
void check_goal(sdk::Transform2D &ball, const sdk::Box &box) {
  if(box.right < 0.0f) {
    computer_score += 1;
  } else if(box.left > 320.0f) {
    player_score += 1;
  } else {
    return;
  }
  ball.x = 160.0f;
  ball.y = 120.0f;
}
```

## Put the rules in order

The order in `update` matters. Move the ball first and keep its box from before the move. Then move the paddles and test the hits. Look for a goal last, because a hit may have brought the ball back.

```cpp chain=pong
// Test the ball against one paddle.
bool hits(const char *name, sdk::Transform2D &ball, const sdk::Box &before, const sdk::Box &next) {
  const sdk::Transform2D *paddle = game.position(name);
  const sdk::BoxCollider2D *box = game.collider(name);
  if(paddle == nullptr || box == nullptr) {
    return false;
  }
  return return_hit(ball, before, next, sdk::bounds(*paddle, *box));
}

void update(uint32_t time) {
  const sdk::GameSceneUpdate frame = game.update(time);
  sdk::Transform2D *ball = game.position("ball");
  const sdk::BoxCollider2D *box = game.collider("ball");
  if(frame.paused || ball == nullptr || box == nullptr) {
    return;
  }

  const sdk::Box before = sdk::bounds(*ball, *box);
  advance_ball(*ball, *box);
  const sdk::Box next = sdk::bounds(*ball, *box);

  move_player();
  move_computer(next);
  if(!hits("player", *ball, before, next)) {
    hits("opponent", *ball, before, next);
  }
  check_goal(*ball, sdk::bounds(*ball, *box));
}
```

`pong.cpp` in the example adds three things: the ball waits for a serve, <kbd>X</kbd> starts a new match, and `render` draws the score with `blit::screen.text`.

## Settings you can change in the editor

In the code above, the speeds 170 and 92 are fixed. The example keeps them in a component of its own, so they can be changed in the inspector. `paddle.hpp` has the data and `paddle.cpp` tells the SDK about it:

```cpp chain=pong
// paddle.hpp
struct PaddleDrive {
  // Pixels per second.
  float speed = 170.0f;
  bool computer = false;
};

// paddle.cpp, which also includes paddle.hpp
#include "registry.hpp"

SDK_COMPONENT(PaddleDrive, speed, computer);
```

`CMakeLists.txt` lists `paddle.cpp` twice: once in the game and once in `blit_component_metadata`, which writes the `registry.json` that the editor reads.

```cmake
blit_scene_game(team_pong SOURCES pong.cpp paddle.cpp)
blit_component_metadata(team_pong_registry "${CMAKE_CURRENT_SOURCE_DIR}/registry.json" paddle.cpp)
add_dependencies(team_pong team_pong_registry)
```

The game also needs storage for the component, made in `init()` before `game.open()`:

```cpp chain=pong
static sdk::ComponentPool<PaddleDrive> drives(game.world, game.world.capacity());
```

Now one loop over every entity with a `PaddleDrive` moves both paddles. See [Your own components](../api/world.md#your-own-components) and, for the editor side, [Custom components](../editor/entities.md#custom-components).

## Try it yourself

1. Select `opponent` in **Entities** and change **PaddleDrive > speed** to 150. Save and run. Can you still win?
2. Make a paddle taller: change `height` and `offset_y` of its `BoxCollider2D`. The rails and the return angle follow.
3. Add a second opponent from the prefab. It works without a change to the code, because the loop finds every paddle.
4. Play a sound when the ball is returned. See [Audio cues](../editor/audio.md).
