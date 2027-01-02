---
title: Example projects
order: 35
summary: The example games in the SDK, what each one shows, and how to play them.
---

The `examples` folder of the SDK has complete projects with their source code and art. To try one:

1. In the editor, choose **File > Open Project...** and pick the example's folder, such as `examples/garden-walk`.
2. Click **Run**. The first build takes a minute or more.

To change an example, copy its folder first and set `32BLIT_DIR` to the SDK folder before you start the editor; see [Building on Windows](building.md). The keys below are the ones on a desktop keyboard. On a handheld, <kbd>Z</kbd> is the **A** button, <kbd>X</kbd> is **B**, <kbd>C</kbd> is **X** and <kbd>V</kbd> is **Y**.

## 2D games

| Project | What it is | What to learn from it |
| --- | --- | --- |
| `first-game` | Slime Dodge, an arcade game | The finished version of [Your first game](first-game/your-first-game.md): prefabs, collisions, a menu, sound and a saved high score |
| `team-pong` | Pong against the computer | Game rules in short functions, and a component of its own. [Pong, step by step](pong.md) explains it. |
| `garden-walk` | A small top-down world | Walking tile by tile, a scrolling camera, doors and joined maps, named input actions, a pause menu and checkpoints. See [below](#garden-walk). |
| `tower-defense` | Build towers beside a path | A grid cursor, and a path read from the tile map |
| `particle-gallery` | Smoke, sparks and rain | 2D effects made in the [VFX panel](../editor/vfx.md) |
| `pong-starter` | An empty window | The smallest game: one C++ file without a scene or editor files. It has no manifest, so build it with CMake. |

![Pong: two paddles and a ball waiting for the serve](../images/start/pong.png)

| Project | Controls |
| --- | --- |
| `first-game` | Arrows move and choose in the menu, <kbd>Z</kbd> accepts |
| `team-pong` | Up and down move, <kbd>Z</kbd> serves, <kbd>X</kbd> starts again |
| `garden-walk` | Arrows or WASD move, <kbd>Z</kbd> acts, <kbd>Esc</kbd> pauses |
| `tower-defense` | Arrows move the cursor, <kbd>Z</kbd> builds, <kbd>X</kbd> starts again |
| `particle-gallery` | <kbd>Z</kbd> restarts the effects, <kbd>X</kbd> shows one at a time |

## 3D games

| Project | What it is | What to learn from it |
| --- | --- | --- |
| `amberwell-courtyard` | A third-person duel in a courtyard | `Animator3D`, `Ragdoll3D`, `CameraRig3D`, `Sky3D`, `Weather3D`, `Water3D`, walking and raycasts |
| `cold-circuit` | A first-person raid in two rooms | `Zone3D` and `Portal3D`, `Fog3D`, `LightBeam3D`, `Decal3D`, `PostFx3D`, muffled sound, sharp text over a smaller 3D picture |
| `three-d-physics-workshop` | A bench with falling shapes | Every collider shape, joints and a rope. See [3D physics](3d-physics.md). |
| `three-d-sprite-workshop` | Lantern sprites and a terminal in 3D | `Sprite3D` and `Ui3D`, sorting and [reprojection](3d-reprojection.md) |
| `three-d-workshop` | A pavilion to edit | Scene data only, without game code. Used by [Import a model](../editor/tutorials/import-model.md). It has no **Run**; **Preview** needs a [generic player](../editor/play-and-build.md#preview). |

| Project | Controls |
| --- | --- |
| `amberwell-courtyard` | Arrows or WASD move, <kbd>C</kbd> and <kbd>V</kbd> turn the camera, <kbd>Z</kbd> strikes, <kbd>X</kbd> starts again, <kbd>Esc</kbd> changes the time and weather |
| `cold-circuit` | Arrows or WASD walk and turn, the mouse or <kbd>C</kbd> and <kbd>V</kbd> look, hold <kbd>X</kbd> to step sideways, <kbd>Z</kbd> or a left click fires |
| `three-d-physics-workshop` | <kbd>Z</kbd> throws the ball up, <kbd>X</kbd> or <kbd>Esc</kbd> starts again |
| `three-d-sprite-workshop` | <kbd>Z</kbd> changes the clip, <kbd>X</kbd> flips it, <kbd>V</kbd> changes how it faces the camera, <kbd>Esc</kbd> resets |

<!-- shot: start/examples-amberwell.png | the running duel: the Keeper and the Sentinel in the courtyard with the pool and the sky; examples/amberwell-courtyard -->

<!-- shot: start/examples-cold-circuit.png | the running game: the view through the doorway with the Warden and the HUD; examples/cold-circuit -->

`amberwell-courtyard`, `cold-circuit`, `three-d-physics-workshop` and `particle-gallery` have a `README.md` with the functions to look at first.

## Garden Walk

Garden Walk is the best project to read before you make a top-down game.

<!-- shot: start/garden-walk.png | the running game without any window frame: the player on the garden path with the shed below; examples/garden-walk, just after the start -->

1. Walk south into the shed. A `Door` component changes the scene and puts the player at an arrival entity. See [Door fields](../editor/entities.md#door-fields).
2. Walk east to the meadow. The two maps are joined at an edge, so there is no cut. See [Connected maps](../editor/scene-viewport.md#connected-maps).
3. Press <kbd>Z</kbd> in the garden. The game finds a route to the fountain and draws it.
4. Press <kbd>Z</kbd> beside the fountain to play an effect, and beside the meadow guide to talk.
5. Press <kbd>Esc</kbd> for the pause menu. From there you can save a checkpoint and go back to it.

Then open the files that make it: `scenes/main.scene` and `scenes/main.map` in **Scene Viewport**, `assets/pause.ui.json` in **UI**, `assets/input.bindings` in **Input**, and `game.cpp` in your code editor.
