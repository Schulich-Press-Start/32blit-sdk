---
title: Your first 3D scene
order: 60
summary: Start a 3D project, turn its floor into a small courtyard with crates, a spinning gem and a character, aim the sun, and walk around in it.
---

In this tutorial you build a small courtyard. It has a stone floor, two crates, a gem that turns by itself, a sun, and a character you can walk around with. Most of it is done in the editor. One file of code, which you can copy, reads the buttons.

The six tutorials after this one use the same project, so keep it.

You will need:

- The Windows desktop editor. 3D scenes are not available in the browser editor.
- CMake and a C++ compiler for **Run**; see [Building](../../start/building.md).
- The SDK's `examples` folder, for the character and the paving stones.

## 1. Create the project

1. Choose **File > New Project...**.
2. Choose **3D**.
3. Type `My World` as the **Name**.
4. **Path** is the folder that the project goes into. Keep it, or click **Browse for folder...** to choose another one.
5. Click **Create**.

The editor opens the new project and shows `scenes/main.scene`. It already has three entities: a `floor` of 12 by 12 metres, a `camera` and a `sun`.

Click **Run** on the menu bar to see it as a game. The first build also compiles the SDK, which takes a minute or more. Later builds are much faster. When you have seen the floor, click **Stop**.

<!-- shot: tut-first3d/new-project.png | The New Project dialog with 3D chosen and My World as the Name -->

<!-- shot: tut-first3d/starter-scene.png | The untouched main.scene of the new 3D project in Scene Viewport, floor selected; project My World; Entities open -->

## 2. Add the models

The editor makes simple shapes for you. The character and the paving stones come from an example.

1. In Windows Explorer, open the SDK's `examples/amberwell-courtyard/assets` folder. Copy everything in it into the `assets` folder of your project.
2. In **Project Files**, click **Refresh files**.

**Project Files** now shows `.mesh.json` files in `assets/mesh`, such as `keeper.mesh.json`.

To use your own models later, see [Import a model](import-model.md).

## 3. Pave the floor

1. In **Entities**, click `floor`.
2. Under `MeshRenderer3D`, open **Mesh** and choose `assets/mesh/pavement.mesh.json`.
3. Open **Material override** and choose `assets/material/paver.material.json`.
4. Open **Texture override** and choose **Material texture**. The floor turns into paving stones.
5. Under `Collider3D`, click **Fit to model**.

The collider is the shape the character stands on. Without it, the character falls. The new floor is a little wider than the old one, so the collider has to grow with it. The view shows the collider of the selected entity as an orange outline. [Set up collision](../collision.md) explains the other shapes.

## 4. Add a character

1. Click **Scene tools...** above the view, open **Add mesh...** and choose `assets/mesh/keeper.mesh.json`.
2. In the inspector, set **Position XYZ (metres)** to `0`, `0`, `0`.
3. Set **Material override** to `assets/material/cloth.material.json`.
4. Choose **Add Component > CharacterController3D** and click **Fit to model**. The character now has a body of its own size that can walk, climb low steps and slide along walls.

The character stands in the middle of the floor. In **Entities** it is called `keeper`. The code uses that name.

## 5. Add crates

1. Choose **Scene tools... > Add shape... > Cube**. A white cube stands on the floor.
2. Set **Position XYZ (metres)** to `3.5`, `0`, `-3`.
3. Under `MeshRenderer3D`, click the **Color** swatch and choose orange.
4. Add a second **Cube**. Set its position to `-3.5`, `0`, `-3.5` and its **Color** to violet.

Each cube is 1 metre wide and has a `Collider3D`, so the character cannot walk through it.

Mistakes are easy to undo: <kbd>Ctrl</kbd>+<kbd>Z</kbd>.

## 6. Add a spinning gem

1. Open **Scene tools... > Add shape...**. At the bottom of the list, turn off **Add a Collider3D**. Then click **Cube**.
2. Set its position to `-1.5`, `0.7`, `-1.5`, **Scale XYZ** to `0.5`, `0.5`, `0.5` and **Color** to yellow.
3. Choose **Add Component > Motion3D** and set `angular_y` to `90`.

The gem will turn 90 degrees every second. You need no code for that. It gets no collider, because an entity with a collider needs more than `Motion3D` to move.

The editor remembers the **Add a Collider3D** choice. Turn it on again before you add the next wall or crate.

## 7. Aim the sun

1. In **Entities**, click `sun`.
2. Set **Rotation XYZ (degrees)** to `-45`, `30`, `0`.

Watch the crates while you change the numbers: the bright and the dark sides move. The sun is a directional light. It shines the same way everywhere, so its position does not matter. A scene can have only one that is turned on.

<!-- shot: tut-first3d/scene-lit.png | The finished courtyard in the 3D view: paving, keeper, two crates, gem; sun selected in the inspector; project My World, scenes/main.scene; Scene Viewport and Entities open -->

## 8. Let the camera follow

1. In **Entities**, click `camera`.
2. Choose **Add Component > CameraRig3D**.
3. Set `mode` to **ThirdPersonOrbit**.
4. Set `target` to `@keeper`.
5. Set `pitch` to `-20`, so that the camera looks down a little.

The view in the editor does not change. It has its own camera. The game's camera moves when the game runs.

## 9. Write the walking code

Click `game.cpp` in **Project Files** and replace all of it with:

```cpp chain=world3d
#include "game_scene.hpp"
#include "scene_3d_game.hpp"
#include <cmath>
#include <memory>

sdk::GameScene game;
std::unique_ptr<sdk::GameScene3D> view;
bool ready = false;

// Metres per second.
const float walk_speed = 3.0f;
// Degrees per second.
const float turn_speed = 120.0f;
const float step_seconds = blit::update_interval_ms / 1000.0f;
const float degrees_to_radians = 0.0174533f;

// Start the 3D screen and load the startup scene.
void init() {
  if(!sdk::set_screen_mode_3d()) {
    return;
  }
  view = std::make_unique<sdk::GameScene3D>(game);
  ready = game.open();
}

// X and Y turn the camera around the character.
void turn_camera(sdk::CameraRig3D &rig) {
  if(blit::button_held(blit::Button::X)) {
    rig.yaw = rig.yaw + turn_speed * step_seconds;
  }
  if(blit::button_held(blit::Button::Y)) {
    rig.yaw = rig.yaw - turn_speed * step_seconds;
  }
}

// Turn the character to the direction it walks in. The model looks along -Z.
void face(sdk::Transform3D &pose, float x, float z) {
  const float half_angle = 0.5f * std::atan2(-x, -z);
  pose.rotation_x = 0;
  pose.rotation_y = std::sin(half_angle);
  pose.rotation_z = 0;
  pose.rotation_w = std::cos(half_angle);
}

// The D-pad walks the character. Up is away from the camera.
void move_character(sdk::Entity character, float camera_yaw) {
  const blit::Point pad = blit::held_dpad();
  const float angle = camera_yaw * degrees_to_radians;
  float x = std::cos(angle) * pad.x + std::sin(angle) * pad.y;
  float z = std::cos(angle) * pad.y - std::sin(angle) * pad.x;
  if(pad.x != 0 && pad.y != 0) {
    // Without this, walking diagonally would be faster.
    x = x * 0.7071f;
    z = z * 0.7071f;
  }

  sdk::Transform3D *pose = game.world.get<sdk::Transform3D>(character);
  if(pose != nullptr && (pad.x != 0 || pad.y != 0)) {
    face(*pose, x, z);
  }

  // Also call this while standing still, so that gravity works.
  sdk::CharacterMove3D move;
  move.velocity.x = x * walk_speed;
  move.velocity.z = z * walk_speed;
  sdk::CharacterStep3D result;
  view->scene().move_and_slide(character, move, step_seconds, result);
}

void update(uint32_t time) {
  if(!ready) {
    return;
  }
  const sdk::GameSceneUpdate frame = game.update(time);
  if(frame.paused || frame.consumed) {
    return;
  }
  sdk::CameraRig3D *rig = game.world.get<sdk::CameraRig3D>(game.world.find("camera"));
  if(rig == nullptr) {
    return;
  }
  turn_camera(*rig);
  move_character(game.world.find("keeper"), rig->yaw);
}

void render(uint32_t time) {
  if(ready) {
    view->render_or_report(blit::screen);
  } else {
    // Shows why the scene did not load.
    game.draw(time);
  }
  game.draw_ui();
}
```

`move_and_slide` does the hard part: it stops the character at crates, keeps it on the floor and lets it slide along walls.

## 10. Run it

Click **Run**. It saves everything first, then builds your code and starts the game.

| Action | Button | Keyboard |
| --- | --- | --- |
| Walk | D-pad | Arrow keys or WASD |
| Turn the camera | X / Y | C / V |

You should see the character from behind, with the gem turning to the left. Walk into a crate: the character stops or slides along it. The character does not move its legs yet. That comes in [A character that walks, runs and aims](character-animation.md).

<!-- shot: tut-first3d/game-running.png | The running game at 320x240 doubled, keeper next to a crate, camera turned a little; project My World -->

> Warning: The floor has no walls around it. If you walk off the edge, the character falls. Click **Stop** and **Run** to start again, or add walls: a **Cube** with a **Scale XYZ** of `14`, `1`, `0.3` is a long, low wall.

> Tip: Save often with **File > Save All**. If the editor or the computer stops before you saved, the editor offers your work back the next time; see [Safety copies](../interface.md#safety-copies).

## Common mistakes

| Problem | Fix |
| --- | --- |
| **Create** is grey in the New Project window. | Choose **3D** first. |
| You see a 3D scene in the editor, but the game cannot load it. | The project is a 2D game. Choose **File > 3D Game** and click **Run** again. |
| The character falls out of view. | The floor has no `Collider3D`. Add one and click **Fit to model**. |
| The character does not move. | Its key must be exactly `keeper`, and it needs `CharacterController3D`. |
| The scene looks dull and flat. | The sun points up, or it was deleted. Its X rotation must be negative. |
| The scene stops with an error after you add a light. | A scene can have only one directional light that is turned on. Delete the extra one. |
| The floor has no stones. | Choose its **Material override**, and set **Texture override** to **Material texture**. |
| The scene shows an error after you add `Motion3D` to the gem. | The gem has a `Collider3D`. Remove it. |

## Where to go next

- Add more crates. Select one, click **...** at the top of the inspector and choose **Duplicate entity...**.
- Add another scene, such as a 2D minigame, and switch to it from code with `change_scene`; see [Mix 2D and 3D scenes](../../start/mixed-scenes.md). **File > Startup Scene** chooses which scene opens first.
- Next tutorial: [Set the mood](set-the-mood.md).
- [3D scenes](../three-d.md) explains every button of the 3D view, and [3D scenes in code](../../start/3d-scenes.md) every component.
