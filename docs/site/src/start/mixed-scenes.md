---
title: Mix 2D and 3D scenes
order: 165
group: 3D games
summary: Put a 2D minigame into a 3D game: make both scenes, switch between them with a button, and keep the player's position.
---

A 3D game can have 2D scenes. This page builds the usual example: you walk through a 3D room, press a button, play a 2D minigame, and come back to the same place in the room.

A 2D game cannot show 3D scenes, so the project must be a 3D game. If it is not, choose **File > 3D Game**.

## Make the scenes

1. Make a project with **File > New Project...** and choose **3D**. Its `scenes/main.scene` is the room.
2. Add something to walk with: choose **Scene tools... > Add shape... > Cube**. In **Entities**, rename it to `hero`.
3. Choose **File > New > 2D Scene...** and name it `minigame`.
4. In the new scene, click **Add entity...** and make an entity called `view`. Give it a `Transform2D` and a `Camera2D`.
5. Add sprites, or make a map with **File > New > Tilemap...** and save it as `minigame.map` beside the scene.

The editor shows each scene in its own way. A scene file does not say whether it is 2D or 3D: the editor looks at its components. A new, empty scene is 2D, and becomes 3D with its first 3D component.

## Switch between them

[[sdk::GameScene::change_scene]] loads another scene. This is the whole `game.cpp`:

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"

sdk::GameScene game;
sdk::GameScene3D *view = nullptr;
bool ready = false;

// What the room must remember while the minigame runs.
bool has_position = false;
sdk::Transform3D hero_position;

// Runs after every load, also when the minigame ends.
void on_loaded() {
  sdk::Transform3D *hero = game.world.get<sdk::Transform3D>(game.world.find("hero"));
  if(hero != nullptr && has_position) {
    *hero = hero_position;
  }
}

void init() {
  if(!sdk::set_screen_mode_3d()) {
    return;
  }
  static sdk::GameScene3D scene(game);
  view = &scene;
  ready = game.open(on_loaded);
}

void update_room() {
  sdk::Transform3D *hero = game.world.get<sdk::Transform3D>(game.world.find("hero"));
  if(hero == nullptr) {
    return;
  }
  hero->x = hero->x + blit::held_dpad().x * 0.03f;
  if(blit::button_just_pressed(blit::Button::A)) {
    hero_position = *hero;
    has_position = true;
    game.change_scene("scenes/minigame.scene");
  }
}

void update_minigame() {
  if(blit::button_just_pressed(blit::Button::B)) {
    game.change_scene("scenes/main.scene");
  }
}

void update(uint32_t time) {
  if(!ready) {
    return;
  }
  const sdk::GameSceneUpdate frame = game.update(time);
  if(frame.paused || frame.consumed) {
    return;
  }
  // Each scene has one entity that the other does not have.
  if(game.world.find("hero")) {
    update_room();
  } else {
    update_minigame();
  }
}

void render(uint32_t time) {
  blit::screen.pen = blit::Pen(16, 25, 45);
  blit::screen.clear();
  if(!ready) {
    // Shows why the scene did not load.
    game.draw(time);
    return;
  }
  view->render_or_report(blit::screen);
  // Only the minigame has a Camera2D.
  game.draw_from_camera(time, "view");
  game.draw_ui();
}
```

Press <kbd>Z</kbd> (button A) in the room to start the minigame, and <kbd>X</kbd> (button B) to come back. The cube is where you left it.

A `Door` does not work here. It uses `travel()`, which places an actor by its `Transform2D`, so both scenes must be 2D.

## What stays and what you must keep

`change_scene` removes every entity of the old scene. When you come back, the room starts as you saved it in the editor.

| What | What happens |
| --- | --- |
| Positions, opened doors, defeated enemies, score in a component | Gone. Keep what you need in your own variables and put it back in `on_loaded`, as `hero_position` does above. |
| Your own variables in `game.cpp` | Stay. |
| Entity handles and component pointers | No longer valid. Look entities up again. |
| Sounds of `AudioEmitter3D`, physics, particles, sky, weather and post effects | End with the scene. |
| Scenes loaded with `preload_scene()`, the render settings and the frame mode | Stay. |

- Leave `update()` soon after `change_scene()`. The button is still pressed for the rest of that update. In the next update it no longer counts as just pressed, but [[blit::button_held]] is still true while the player holds it.
- If the new scene cannot be loaded, `change_scene` returns `false`, writes the reason to the log, and the old scene keeps running.
- Loading takes a moment. Call `game.preload_scene("scenes/minigame.scene")` after the room has loaded to make the switch faster.

## Screen size

The whole game has one screen size, the **3D Resolution** of the project. A 2D scene is not enlarged or shrunk, so a larger screen shows more of the map:

| 3D Resolution | What a 2D scene shows |
| --- | --- |
| 160x120 | 160 x 120 pixels of the map |
| 320x240 | 320 x 240 pixels, as in a new 2D project |
| 320x240 with **Sharp text and HUD (2x)** | 640 x 480 pixels, so sprites look half as large |

The frame in the editor's 2D view has the same size as the game's screen.

## 2D and 3D in one scene

One scene can hold both. The 3D picture is drawn first, and the map and sprites lie on top of it. Empty map cells let the 3D picture through.
