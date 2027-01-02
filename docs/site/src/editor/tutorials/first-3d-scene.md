---
title: Your first 3D scene
order: 60
summary: Start an empty project, build a small courtyard with a floor, crates, a spinning gem and a character, light it, and walk around in it.
---

In this tutorial you build a small courtyard. It has a stone floor, two crates, a gem that turns by itself, a sun, and a character you can walk around with. Most of it is done in the editor. One file of code, which you can copy, reads the buttons.

The six tutorials after this one use the same project, so keep it.

You will need:

- The Windows desktop editor. 3D scenes are not available in the browser editor.
- CMake and a C++ compiler for **Run**; see [Building](../../start/building.md).
- The SDK's `examples` folder, for the models.

## 1. Create the project

1. Choose **File > New Project...**.
2. Type `My World` as the **Project name**, click **Create...** and pick a parent folder.

The editor opens the new project. Its startup scene, `scenes/main.scene`, is empty.

## 2. Turn on 3D

A new project builds a 2D game. A few small changes make it a 3D game. Do them before your first **Run**.

1. Choose **File > Project Rendering > 3D Resolution > 320x240**. This is the size of the 3D picture.
2. Choose **File > New > 3D Scene...**, type `world` as the name, keep the `scenes` folder and click **Create**. The scene opens with one entity, `camera`, and a grid that shows the ground.
3. In **Project Files**, click `CMakeLists.txt`. In the line that starts with `option(BLIT_SCENE_3D`, change `OFF` to `ON`:

   ```text
   option(BLIT_SCENE_3D "Enable registered 3D scenes in this game" ON)
   ```

4. In **Project Files**, click `blit-project.json` and change the startup scene:

   ```text
   "scene": "scenes/world.scene",
   ```

5. Choose **File > Save All**. Then open the project again with **File > Open Project...**, so that the editor also uses the new startup scene.

<!-- shot: tut-first3d/turn-on-3d.png | CMakeLists.txt in Documents with the option line set to ON, the empty 3D scene world.scene in Scene Viewport; project My World; Documents and Scene Viewport open -->

## 3. Add the models

The editor has no built-in cube or floor, so you take models from two examples.

1. In Windows Explorer, open the SDK's `examples/amberwell-courtyard/assets` folder. Copy everything in it into the `assets` folder of your project.
2. Do the same with everything in `examples/three-d-physics-workshop/assets`. Let Windows merge the folders. No file is replaced.
3. In **Project Files**, click **Refresh files**.

**Project Files** now shows `.mesh.json` files in `assets/mesh`, such as `keeper.mesh.json` and `box.mesh.json`.

To use your own models later, see [Import a model](import-model.md).

## 4. Lay the floor

1. Click `scenes/world.scene` in **Project Files** to show the scene.
2. Click **Scene tools...** above the view, open **Add mesh...** and choose `assets/mesh/pavement.mesh.json`. A plain, pale floor appears and is selected.
3. In the inspector, set **Position XYZ (metres)** to `0`, `0`, `0`. The editor placed the floor on its lowest point. Now its top is at height 0.
4. Under `MeshRenderer3D`, open **Material override** and choose `assets/material/paver.material.json`. The floor turns into paving stones.
5. Choose **Add Component > Collider3D**. Leave `shape` on **Box** and set `size_x` to `14`, `size_y` to `0.22`, `size_z` to `12` and `offset_y` to `-0.11`.

You cannot see the collider. It is the shape the character will stand on. Without it, the character falls.

## 5. Add a character

1. Click **Scene tools...**, open **Add mesh...** and choose `assets/mesh/keeper.mesh.json`.
2. Set **Position XYZ (metres)** to `0`, `0`, `0`.
3. Set **Material override** to `assets/material/cloth.material.json`.
4. Choose **Add Component > CharacterController3D**. Keep its values. They give the character a body 1.6 metres tall that can walk, climb low steps and slide along walls.

The character stands in the middle of the floor. In **Entities** it is called `keeper`. The code uses that name.

## 6. Add crates and a gem

Use **Scene tools... > Add mesh...** for each row, then set the values in the inspector:

| Mesh | **Position XYZ** | **Material override** | Component to add |
| --- | --- | --- | --- |
| `assets/mesh/box.mesh.json` | `3.5`, `0.5`, `-3` | `assets/material/orange.material.json` | `Collider3D` |
| `assets/mesh/box.mesh.json` | `-3.5`, `0.5`, `-3.5` | `assets/material/violet.material.json` | `Collider3D` |
| `assets/mesh/tetra.mesh.json` | `-1.5`, `1`, `-1.5` | `assets/material/gold.material.json` | `Motion3D` |

The second crate gets the key `box2`. A new `Collider3D` is a box of 1 metre, which fits the crates.

For the gem (`tetra`), also set **Scale XYZ** to `0.5`, `0.5`, `0.5`, and under `Motion3D` set `angular_y` to `90`. It will turn 90 degrees every second. You need no code for that.

Mistakes are easy to undo: <kbd>Ctrl</kbd>+<kbd>Z</kbd>.

## 7. Add the sun

The scene looks dull and flat, because it has no light yet.

1. Click **Scene tools...** and then **Add directional light from view**.
2. With the new `directional` entity selected, set **Rotation XYZ (degrees)** to `-45`, `30`, `0`.

The floor and the crates light up. Each crate has a bright side and a dark side. A directional light shines the same way everywhere, so its position does not matter.

<!-- shot: tut-first3d/scene-lit.png | The finished courtyard in the 3D view: paving, keeper, two crates, gem; directional selected in the inspector; project My World, scenes/world.scene; Scene Viewport and Entities open -->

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

Click **Run** on the menu bar. It saves everything first. The first build also compiles the SDK, which takes a minute or more. Later builds are much faster.

| Action | Button | Keyboard |
| --- | --- | --- |
| Walk | D-pad | Arrow keys or WASD |
| Turn the camera | X / Y | C / V |

You should see the character from behind, with the gem turning to the left. Walk into a crate: the character stops or slides along it. The character does not move its legs yet. That comes in [A character that walks, runs and aims](character-animation.md).

<!-- shot: tut-first3d/game-running.png | The running game at 320x240 doubled, keeper next to a crate, camera turned a little; project My World -->

> Warning: The floor has no walls around it. If you walk off the edge, the character falls. Click **Stop** and **Run** to start again, or add long crates around the edge.

## Common mistakes

| Problem | Fix |
| --- | --- |
| The scene does not load, or the log names an unknown component such as `Transform3D`. | `BLIT_SCENE_3D` is still `OFF`, or you ran the game before you changed it. Change it, click **Stop**, delete the `build-windows` folder in Windows Explorer and click **Run**. |
| The 3D components are gone from **Add Component**. | The same mistake: a 2D build writes a component list without them. Fix it as above, then open the project again. |
| The game shows an empty screen. | `blit-project.json` still names `scenes/main.scene`. |
| The character falls out of view. | The floor has no `Collider3D`, or its `offset_y` is not `-0.11`. |
| The character does not move. | Its key must be exactly `keeper`, and it needs `CharacterController3D`. |
| The scene looks dull and flat. | There is no directional light, or it points up. Its X rotation must be negative. |
| The floor has no stones. | Choose its **Material override**. |

## Where to go next

- Add more crates. Select one, click **...** at the top of the inspector and choose **Duplicate entity...**.
- Next tutorial: [Set the mood](set-the-mood.md).
- [3D scenes](../three-d.md) explains every button of the 3D view, and [3D scenes in code](../../start/3d-scenes.md) every component.
