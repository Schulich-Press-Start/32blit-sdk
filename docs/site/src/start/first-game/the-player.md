---
title: The player
order: 30
summary: Import the player sprite with its idle and walk clips, place the player, bind the movement keys and write the code that moves it.
---

In this part you give the game its hero: a small character with an idle and a walk animation that you steer with the arrow keys and that cannot walk through the walls.

## Import the player sprite

`player.png` is a strip of four 16 x 16 frames: two idle frames (the character breathes) and two walk frames.

1. Open **Sprites** (dock **+** > **Sprites**) and click **+**.
2. Click `assets/player.png` in the list. Keep the suggested **Name and path**, `assets/sprite/player`, and click **Create draft**.
3. Click **Sheet settings**, set **Frame size (px)** to 16 by 16 and click **Apply grid**. The atlas shows four cells, numbered 0 to 3.
4. With cell 0 selected, type `idle` in **Name** under **Named clips** and click **Add clip**. Click cell 1 and click **Append picked cell**.
5. Select a frame of the clip, set **Duration (ms)** to `400`, press <kbd>Enter</kbd> and click **Set all**.
6. Click cell 2, type `walk` in **Name** and click **Add clip**. Click cell 3 and click **Append picked cell**. Set the durations to `150` and click **Set all**.
7. Save the sprite with <kbd>Ctrl</kbd>+<kbd>S</kbd> (**File > Save Sprite**).

![The player sprite with its idle and walk clips](../../images/start/first-game/player-sprite.png)

A clip is a named list of frames. The game picks a clip by name, so the code below only needs to know the words `idle` and `walk`. The first clip, `idle`, plays when a `Sprite` names no clip.

## Place the player

1. Click the `main.scene` tab in **Scene Viewport**. If the toolbar shows **Paint: on**, click it so it reads **Paint: off**.
2. In **Entities**, click **Add entity...**, type `player` and click **Create**.
3. Choose **Add Component > Transform2D** and set `x` to `160` and `y` to `120`, the middle of the arena.
4. Choose **Add Component > Sprite** and pick `assets/sprite/player` in **asset**. Leave **clip** empty. Set `offset_x` and `offset_y` to `-8`.
5. Choose **Add Component > BoxCollider2D** and set `offset_x` and `offset_y` to `-5`, and `width` and `height` to `10`. Leave **category** at `0`.
6. Save with <kbd>Ctrl</kbd>+<kbd>S</kbd>.

![The player entity in the arena, with its Transform2D, Sprite and BoxCollider2D](../../images/start/first-game/player-entity.png)

The offsets put the middle of the 16 x 16 frame on the entity's position, so `x` and `y` are the centre of the character. The collider is a little smaller than the art: the game feels fairer when a slime has to really touch the player.

## Bind the movement keys

The code reads four named actions instead of fixed keys. Create them in an input bindings file:

1. Choose **File > New > Input bindings...**, keep the path `assets/input.bindings` and click **Create**. The file opens in **Input**.
2. Click **+ Add action**, type `move_left`, choose `DPAD_LEFT` as the **Fallback button** and click **Add**.
3. Click **+ Key** in the **Keyboard** column and press <kbd>Left</kbd>. Click **+ Key** again and press <kbd>A</kbd>.
4. Click **+ Button** in the **Gamepad** column and press left on a controller's D-pad, which adds `dpleft`. Without a controller, add the line `move_left gamepad dpleft` to the file below in a text editor instead.
5. Do the same for `move_right` (`DPAD_RIGHT`, <kbd>Right</kbd>, <kbd>D</kbd> and `dpright`), `move_up` (`DPAD_UP`, <kbd>Up</kbd>, <kbd>W</kbd> and `dpup`) and `move_down` (`DPAD_DOWN`, <kbd>Down</kbd>, <kbd>S</kbd> and `dpdown`).
6. Click **Save**.

![The four movement actions in the Input panel](../../images/start/first-game/input-actions.png)

The fallback button is what the action reads on a 32blit handheld. On a PC the keyboard and gamepad rows apply instead, so without a gamepad row a controller would not move the player. The finished file is:

```text
# action device control - list an action again to add an alternative
move_left fallback DPAD_LEFT
move_left keyboard Left
move_left keyboard A
move_left gamepad dpleft
move_right fallback DPAD_RIGHT
move_right keyboard Right
move_right keyboard D
move_right gamepad dpright
move_up fallback DPAD_UP
move_up keyboard Up
move_up keyboard W
move_up gamepad dpup
move_down fallback DPAD_DOWN
move_down keyboard Down
move_down keyboard S
move_down gamepad dpdown
```

[Input actions](../input-actions.md) explains the file format.

## Write the player code

Open `game.cpp` in your code editor. It holds the generic code of a new project. Replace all of it with these lines:

```cpp chain=first-game
#include "game_scene.hpp"
#include "input_actions.hpp"

// The scene from the editor, with its map and entities.
sdk::GameScene game;
bool ready = false;

// The named actions from assets/input.bindings.
sdk::InputActions input;
sdk::InputActions::Handle move_left;
sdk::InputActions::Handle move_right;
sdk::InputActions::Handle move_up;
sdk::InputActions::Handle move_down;

// How fast the player walks, and how long one update lasts.
const float player_speed = 90.0f;
const float seconds_per_update = blit::update_interval_ms / 1000.0f;
```

`sdk::GameScene` loads `blit-project.json`, the startup scene, its map and its sprites. `ready` remembers whether that worked. Each `Handle` will name one action, and `seconds_per_update` is 0.01: the SDK calls `update()` 100 times a second, so a speed in pixels per second times `seconds_per_update` is the distance to move in one update.

Add this function below the variables:

```cpp chain=first-game
// Register the four movement actions and read their keys from assets/input.bindings.
void register_actions() {
  move_left = input.action("move_left");
  move_right = input.action("move_right");
  move_up = input.action("move_up");
  move_down = input.action("move_down");
  input.load(game.project_asset_path("assets/input.bindings"));
}
```

It looks up each action by the name you typed in the **Input** panel and keeps the handle. `project_asset_path` turns the project-relative path into a file path that works both from the editor and in a shared build.

Add the function that reads the controls below it:

```cpp chain=first-game
// Turn the held movement actions into a direction of length 0 or 1.
blit::Vec2 read_direction() {
  blit::Vec2 direction(0.0f, 0.0f);
  if(input.down(move_left)) {
    direction.x = direction.x - 1.0f;
  }
  if(input.down(move_right)) {
    direction.x = direction.x + 1.0f;
  }
  if(input.down(move_up)) {
    direction.y = direction.y - 1.0f;
  }
  if(input.down(move_down)) {
    direction.y = direction.y + 1.0f;
  }
  if(direction.length() > 0.0f) {
    direction.normalize();
  }
  return direction;
}
```

`down()` is `true` while an action is held. Holding right and down gives (1, 1), which is longer than 1, so `normalize()` shortens it: without that, the player would walk faster diagonally.

Below it, add the function that picks the animation:

```cpp chain=first-game
// Play the walk clip while moving and the idle clip while standing, and face the way we walk.
void animate_player(blit::Vec2 direction) {
  sdk::Sprite *sprite = game.world.get<sdk::Sprite>(game.world.find("player"));
  if(sprite == nullptr) {
    return;
  }
  if(direction.length() > 0.0f) {
    sdk::set_text(sprite->clip, "walk");
  } else {
    sdk::set_text(sprite->clip, "idle");
  }
  if(direction.x < 0.0f) {
    sprite->flip_x = true;
  }
  if(direction.x > 0.0f) {
    sprite->flip_x = false;
  }
}
```

`game.world` holds the live entities. `find("player")` returns the entity whose key you typed in **Entities**, and `get<sdk::Sprite>` its `Sprite` component, the same fields you set in the inspector. `set_text` copies the clip name into the component's fixed-size text field. `flip_x` mirrors the frame, so the character faces left while walking left.

Then add the function that moves the player:

```cpp chain=first-game
// Move the player with the input actions. Solid tiles stop it.
void move_player() {
  sdk::Transform2D *position = game.position("player");
  const sdk::BoxCollider2D *shape = game.collider("player");
  if(position == nullptr || shape == nullptr) {
    return;
  }
  blit::Vec2 direction = read_direction();
  blit::Vec2 step = direction * (player_speed * seconds_per_update);
  game.move_against_tiles(*position, *shape, step);
  animate_player(direction);
}
```

`move_against_tiles` moves the collider by `step` but stops it at any tile with the `solid` property you set on the wall, so the player cannot leave the arena.

Finally, add the three functions every 32blit game has:

```cpp chain=first-game
// Choose the screen size, load the scene and set up the controls.
void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  ready = game.open();
  if(ready) {
    register_actions();
  }
}

// Called 100 times a second: read the controls, then run the game rules.
void update(uint32_t time) {
  input.update();
  sdk::GameSceneUpdate frame = game.update(time);
  if(!ready || frame.paused) {
    return;
  }
  move_player();
}

// Draw the arena and every sprite.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(0, 0, 0);
  blit::screen.clear();
  game.draw(time);
}
```

`init()` runs once at startup, `update()` runs every 10 ms and `render()` once per displayed frame. `input.update()` must come first in `update()`, so the actions read this update's keys. `game.update()` runs the scene's own systems; `frame.paused` is `true` while a menu pauses the game, which matters from the [heads up display](heads-up-display.md) on. `game.draw()` paints the map and then every sprite, using the time to pick each clip's frame.

## Play

Save `game.cpp`, choose **File > Save All** in the editor and click **Build & Run**. The first build configures CMake and compiles the SDK, which takes a few minutes; later builds take seconds. To watch progress or read compiler errors, open **Tools** (dock **+** > **Tools**) and choose **Build / Game Log**.

Walk around with the arrow keys or <kbd>W</kbd> <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd>. The character plays its walk clip while moving, breathes while standing, turns to face left and right, and stops at the walls. Close the game window when you are done.

![The player breathes while standing, walks left with the walk clip, stops at the wall, walks down, then walks diagonally up and to the right](../../images/start/first-game/player-running.gif)

| Problem | Fix |
| --- | --- |
| **Build & Run** is greyed out. | A file has unsaved changes. Choose **File > Save All**. |
| The player does not move. | The action names in `assets/input.bindings` must match the code exactly, for example `move_left`. Check the **Build / Game Log** for a message about the bindings file. |
| The player walks through the wall. | The wall tile needs `solid` ticked in the tileset, and the tileset must be saved. |
| The player is drawn down and to the right of where you placed it. | Set the `Sprite` offsets to `-8`. |

Next: [the enemy](the-enemy.md).
