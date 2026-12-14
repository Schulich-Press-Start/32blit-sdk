---
title: The main game scene
order: 50
summary: Spawn slimes from the prefab at random edges, place coins, detect touches with collision masks, keep the score and end the game.
---

Now the parts come together. In this part the code creates slimes and coins from the prefabs while the game runs, notices when the player touches one, counts coins and ends the round when a slime gets the player.

## Variables

The code uses two more SDK headers. Add them below the two `#include` lines at the top of `game.cpp`:

```cpp chain=first-game
#include "overlap_tracker.hpp"
#include "scene.hpp"
```

`overlap_tracker.hpp` reports which boxes the player touches, and `scene.hpp` declares `sdk::SceneRuntime`, which creates entities from prefabs.

Add these variables at the end of the variables:

```cpp chain=first-game
// Reports the boxes the player starts or stops touching.
sdk::OverlapTracker touches(game.world);

// The coin in the arena, the score and whether a round is running.
sdk::Entity coin;
int score = 0;
bool playing = false;

// The time update() received last, and when the next slime appears, in milliseconds.
uint32_t game_time = 0;
uint32_t next_slime_time = 0;
const uint32_t slime_interval_ms = 600;
```

An `sdk::OverlapTracker` watches one entity and remembers what it touched in the previous update, so it can tell a new touch from one that continues.

All timers in this game use one clock: the `time` that the SDK passes to `update()`, which `update()` copies into `game_time`. It is the simulation clock and moves forward in fixed 10 ms steps, one per update. Do not mix it with `blit::now()`, which is the wall clock: comparing a time from one with a time from the other gives wrong answers.

## Spawn slimes

Add these functions above `init()`. First, a small helper for random numbers:

```cpp chain=first-game
// A random number between low and high.
float random_between(float low, float high) {
  float fraction = (blit::random() % 10001) / 10000.0f;
  return low + (high - low) * fraction;
}
```

`blit::random()` returns a random whole number; the remainder after dividing by 10001 is between 0 and 10000, so `fraction` is between 0 and 1.

Then a function that picks where a slime starts:

```cpp chain=first-game
// A random point just outside one of the four edges of the arena.
blit::Vec2 random_edge_point() {
  blit::Size size = game.map_size();
  float width = static_cast<float>(size.w);
  float height = static_cast<float>(size.h);
  int edge = blit::random() % 4;
  if(edge == 0) {
    return blit::Vec2(random_between(0.0f, width), -8.0f);
  }
  if(edge == 1) {
    return blit::Vec2(random_between(0.0f, width), height + 8.0f);
  }
  if(edge == 2) {
    return blit::Vec2(-8.0f, random_between(0.0f, height));
  }
  return blit::Vec2(width + 8.0f, random_between(0.0f, height));
}
```

`map_size()` gives whole numbers; `static_cast<float>` turns them into `float` values, the type `random_between` and `blit::Vec2` use.

And the function that creates a slime:

```cpp chain=first-game
// Create a slime from the slime prefab at an edge and send it across the arena.
void spawn_slime() {
  if(slime_count == max_slimes) {
    return;
  }
  blit::Vec2 start = random_edge_point();
  sdk::SceneError error;
  sdk::Entity entity = game.scene_runtime()->spawn("slime", start.x, start.y, error);
  if(!entity) {
    blit::log("%s", error.message);
    return;
  }
  blit::Size size = game.map_size();
  blit::Vec2 target(random_between(64.0f, size.w - 64.0f), random_between(48.0f, size.h - 48.0f));
  blit::Vec2 direction = target - start;
  direction.normalize();
  slimes[slime_count].entity = entity;
  slimes[slime_count].velocity = direction * random_between(40.0f, 90.0f);
  slime_count = slime_count + 1;
  sdk::Sprite *sprite = game.world.get<sdk::Sprite>(entity);
  if(direction.x < 0.0f) {
    sprite->flip_x = true;
  }
}
```

`game.scene_runtime()->spawn("slime", x, y, error)` creates a new entity with every component of the `slime` prefab and a `Transform2D` at (`x`, `y`). It returns the new entity, or an invalid handle (which tests as `false`) with the reason in `error`, for example when the prefab name is misspelled. The slime then aims at a random point in the middle part of the arena, at a random speed between 40 and 90 pixels per second, and faces the way it goes.

Add one more function, which creates a slime every 600 ms:

```cpp chain=first-game
// Create a slime every slime_interval_ms milliseconds of game time.
void spawn_slimes_over_time() {
  if(game_time >= next_slime_time) {
    spawn_slime();
    next_slime_time = game_time + slime_interval_ms;
  }
}
```

## Place coins

Add this function above `init()`:

```cpp chain=first-game
// Put the coin on a random tile inside the walls.
void spawn_coin() {
  blit::Size cells = game.map_cells();
  int column = 2 + blit::random() % (cells.w - 4);
  int row = 2 + blit::random() % (cells.h - 4);
  blit::Point centre = game.cell_center(blit::Point(column, row));
  float x = static_cast<float>(centre.x);
  float y = static_cast<float>(centre.y);
  sdk::SceneError error;
  coin = game.scene_runtime()->spawn("coin", x, y, error);
}
```

`map_cells()` is the size of the map in tiles (20 x 15) and `cell_center` the middle of one tile in pixels. Keeping two tiles away from each edge keeps the coin off the walls and away from the corners.

## Collect coins and end the game

Add these two functions above `init()`:

```cpp chain=first-game
// The player picked up the coin: score a point and place a new coin.
void collect_coin() {
  game.world.destroy(coin);
  score = score + 1;
  blit::log("Score: %d", score);
  spawn_coin();
}

// A slime touched the player: stop the round.
void game_over() {
  playing = false;
  remove_all_slimes();
  blit::log("Game over with %d coins", score);
}
```

Until the next part adds a score display, the score goes to the log: open **Tools > Build / Game Log** to read it.

## React to touches

Add the function that decides what a touch means, above `init()`:

```cpp chain=first-game
// Called when the player starts touching another box. Its category says what it is.
void on_player_touched(sdk::Entity other) {
  const sdk::BoxCollider2D *shape = game.world.get<sdk::BoxCollider2D>(other);
  if(shape == nullptr || !playing) {
    return;
  }
  uint32_t category = shape->category;
  if(category == coin_category) {
    collect_coin();
  }
  if(category == enemy_category) {
    game_over();
  }
}
```

The category is copied into a variable before anything else happens. `collect_coin()` destroys and creates entities, and that moves components around inside the world, so after it `shape` may point at another entity's box. A component pointer is only good until the next entity is created or destroyed.

Then the function that finds the touches:

```cpp chain=first-game
// Find the Enemy and Coin boxes the player started touching in this update.
void check_touches() {
  sdk::CollisionMask mask = sdk::collision_bit(enemy_category) | sdk::collision_bit(coin_category);
  const std::vector<sdk::OverlapEvent> &events = touches.update(game.world.find("player"), mask);
  for(size_t i = 0; i < events.size(); i++) {
    if(events[i].phase == sdk::OverlapPhase::Enter) {
      on_player_touched(events[i].other);
    }
  }
}
```

This is where categories and masks meet. A **mask** is a set of categories, one bit per category: `collision_bit(1) | collision_bit(2)` selects Enemy and Coin. `touches.update(player, mask)` compares the player's box with every box in those categories and returns a list of events. `Enter` means the touch started in this update (`Stay` and `Exit` follow while it lasts and when it ends). For each new touch, `on_player_touched` runs: it is the game's overlap callback. A box in a category outside the mask, such as another Player box, is never reported.

The mask could live in the scene instead. In the player's **BoxCollider2D**, tick only **Enemy** and **Coin** under **mask**, then call `touches.update(game.world.find("player"))` without a mask: the tracker uses the player box's own mask. This game keeps the mask in code, where you can read it next to the categories it tests.

## Start a round

Add this function above `init()`:

```cpp chain=first-game
// Start a new round: no slimes, no score, the player in the middle and one coin.
void new_game() {
  remove_all_slimes();
  game.world.destroy(coin);
  score = 0;
  sdk::Transform2D *position = game.position("player");
  blit::Size size = game.map_size();
  position->x = size.w / 2.0f;
  position->y = size.h / 2.0f;
  spawn_coin();
  next_slime_time = game_time + 1000;
  playing = true;
}
```

The first slime comes one second after the start.

Replace `init()` so that a round starts as soon as the game has loaded:

```cpp chain=first-game
// Choose the screen size, load the scene, set up the controls and start a round.
void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  ready = game.open();
  if(ready) {
    register_actions();
    new_game();
  }
}
```

Replace `update()` so that it runs the new rules while a round is running:

```cpp chain=first-game
// Called 100 times a second: move everything, create slimes, then check for touches.
void update(uint32_t time) {
  game_time = time;
  input.update();
  sdk::GameSceneUpdate frame = game.update(time);
  if(!ready || frame.paused || !playing) {
    return;
  }
  move_player();
  move_slimes();
  spawn_slimes_over_time();
  check_touches();
}
```

The order matters: everything moves first, then `check_touches` looks at where things ended up.

## Play

Save, click **Build & Run** and play. Slimes slide in from all four sides, a coin spins in the arena, and walking into the coin moves it somewhere else and logs the new score. When a slime touches you, everything stops and the log says how many coins you got. To play again, close the game and click **Build & Run** again: the next part adds a menu for that.

![Slimes spawn at the edges and slide across the arena while the player collects coins](../../images/start/first-game/main-running.gif)

![The scores and the game over line in the Build / Game Log](../../images/start/first-game/main-log.png)

Next: the [heads up display](heads-up-display.md).
