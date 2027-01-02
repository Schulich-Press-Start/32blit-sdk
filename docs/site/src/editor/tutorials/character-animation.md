---
title: A character that walks, runs and aims
nav_title: Animate a character
order: 100
summary: Play idle and walking clips on a skinned character, blend between them, run faster with a button, and let the arms aim while the legs keep running.
---

In this tutorial the character comes to life. It breathes while it stands, walks and runs, and raises its arms to aim while its legs keep moving. You set up the animation in the editor and add about 30 lines of code to choose the clips.

You will need:

- The project from [Your first 3D scene](first-3d-scene.md), with its `game.cpp`.

A few words first:

- A **skeleton** is the set of bones inside a model (`.skel.json`).
- A **clip** is one movement of those bones, such as a walk (`.anim3d.json` holds all clips of a model).

The `keeper` model has both, in `assets/rig`. It has no clips called run or aim. You play its walking clip, `stride`, at two speeds, and you add a small `aim` clip yourself. Your own models can have a clip for each; see [Use your own model](#use-your-own-model).

## 1. Play a clip

1. Open `scenes/main.scene` and select `keeper`.
2. Choose **Add Component > Animator3D**. It says what is missing.
3. Set `skeleton` to `assets/rig/keeper.skel.json`.
4. Set `animations` to `assets/rig/keeper.anim3d.json`.
5. Open `clip` and choose `idle`.

The arms of the character drop a little. Below the view there is now a row of controls. Click **Play** there: the character breathes. Open **Clip** in that row, choose `stride` and watch the walk. This only changes the view, not your scene; see [Preview animations](../three-d.md#preview-animations).

<!-- shot: tut-animate/animator.png | keeper selected with Animator3D open, clip list open showing idle and stride, the preview row below the view; project My World; Scene Viewport and Entities -->

## 2. Blend between clips

Set `fade_seconds` to `0.2`. Every change of clip now takes 0.2 seconds. Without it, the character snaps from one pose to the next.

To see the blend, choose `idle` under **Clip** and `stride` under **Change to** in the row below the view, then click **Play**.

## 3. Add a clip for aiming

The editor cannot pose bones, so you add this clip as text. It is short, because it holds one pose.

1. In **Project Files**, click `assets/rig/keeper.anim3d.json`. Use **Show Text** if you do not see text.
2. Find the line with `"clips": [`. Paste these lines directly below it:

```text
    {"name": "aim", "duration": 1, "tracks": [
      {"bone": 1, "keys": [[0, 0,0,0, 0,0,0,1, 1,1,1]]},
      {"bone": 3, "keys": [[0, 0.33,0.21,0, 0.7071,0,0,0.7071, 1,1,1]]},
      {"bone": 4, "keys": [[0, -0.33,0.21,0, 0.6533,-0.2706,0.2706,0.6533, 1,1,1]]}
    ]},
```

3. Choose **File > Save All**.
4. Click the **Scene Viewport** tab, open **View options...** and click **Reload 3D assets**.

Each line that starts with `{"bone"` turns one bone. Bone 1 is the chest, bone 3 the right arm and bone 4 the left arm. The numbers are the time, the place, the turn and the scale; see [Rig files](../../start/3d-animation-assets.md).

## 4. Choose the upper body

1. Select `keeper`.
2. Set `upper_bone` to `chest`. The chest and every bone below it in the skeleton are now the upper body: the arms and the head. Turn on **Skeleton** below the view to see them in orange.
3. Set `clip` to `stride` and `upper_clip` to `aim`. The view shows both at once: walking legs and raised arms. Click **Play** to see them move.
4. Clear `upper_clip` again and set `clip` back to `idle`. The code chooses them from here.

## 5. Write the code

Open `game.cpp`. Change `walk_speed` at the top, and add `run_speed` below it:

```cpp chain=world3d
const float walk_speed = 1.8f;
const float run_speed = 3.8f;
```

Add this function above `move_character()`:

```cpp chain=world3d
// Choose what the legs and the upper body play.
void animate(sdk::Entity character, bool moving, bool running, bool aiming) {
  sdk::Animator3D *animator = game.world.get<sdk::Animator3D>(character);
  if(animator == nullptr) {
    return;
  }
  animator->speed = 1.0f;
  if(!moving) {
    sdk::set_text(animator->clip, "idle");
  } else {
    sdk::set_text(animator->clip, "stride");
    if(!running) {
      animator->speed = 0.6f;
    }
  }
  if(aiming) {
    sdk::set_text(animator->upper_clip, "aim");
  } else {
    sdk::set_text(animator->upper_clip, "");
  }
}
```

Setting a clip that already plays changes nothing, so you can do it in every update.

Then replace `move_character()`:

```cpp chain=world3d
// The D-pad walks the character. Hold B to run and A to aim.
void move_character(sdk::Entity character, float camera_yaw) {
  const blit::Point pad = blit::held_dpad();
  const bool moving = pad.x != 0 || pad.y != 0;
  const bool running = blit::button_held(blit::Button::B);
  const bool aiming = blit::button_held(blit::Button::A);
  const float angle = camera_yaw * degrees_to_radians;
  float x = std::cos(angle) * pad.x + std::sin(angle) * pad.y;
  float z = std::cos(angle) * pad.y - std::sin(angle) * pad.x;
  if(pad.x != 0 && pad.y != 0) {
    // Without this, walking diagonally would be faster.
    x = x * 0.7071f;
    z = z * 0.7071f;
  }

  sdk::Transform3D *pose = game.world.get<sdk::Transform3D>(character);
  if(pose != nullptr && moving) {
    face(*pose, x, z);
  }

  float speed = walk_speed;
  if(running) {
    speed = run_speed;
  }
  sdk::CharacterMove3D move;
  move.velocity.x = x * speed;
  move.velocity.z = z * speed;
  sdk::CharacterStep3D result;
  view->scene().move_and_slide(character, move, step_seconds, result);
  animate(character, moving, running, aiming);
}
```

## 6. Run it

Click **Run**.

| Action | Button | Keyboard |
| --- | --- | --- |
| Walk | D-pad | Arrow keys or WASD |
| Run | Hold B | Hold X |
| Aim | Hold A | Hold Z |
| Turn the camera | X / Y | C / V |

Stand still: the character breathes. Walk, then hold B: the legs speed up. Hold A while you run: the right arm points ahead and the legs keep running. Let go: the arms sink back in 0.2 seconds.

<!-- shot: tut-animate/run-and-aim.png | The running game from the side: keeper running with the right arm stretched forward; project My World -->

If the feet slide over the floor, the clip and the speed do not fit. Change `animator->speed` in `animate()`, or `walk_speed` and `run_speed`.

## Use your own model

Export a model with one skeleton and its clips as `.glb`, for example from Blender, and choose **File > Import > Model...**. The importer writes the mesh, the skeleton and the clips. Then set the `Animator3D` fields to those files and use your own clip names in `animate()`, such as `walk` and `run` with a speed of 1. A model can have up to 32 bones and 16 clips. FBX files are imported without their animation. See [Skinned models](../meshes-import.md#skinned-models).

## Common mistakes

| Problem | Fix |
| --- | --- |
| The clip list is empty. | Choose the `animations` file first. |
| `aim` is not in the list. | Save the file, then use **View options... > Reload 3D assets**. |
| The view says that the animation file is broken. | A comma or a bracket is missing. The lines you paste end with a comma. |
| The component asks for an `upper_bone`. | `upper_clip` needs one. Choose `chest`. |
| The whole body aims and the legs stop. | You set `clip` to `aim`. Set `upper_clip` instead. |
| The character stays in one pose in the view. | Click **Play** below the view. |
| There are no controls below the view. | Select `keeper`. If a file is missing or broken, the view says so instead. |
| The character walks backwards. | The code expects a model that looks along -Z. An imported model that looks along +Z needs `std::atan2(x, z)` in `face()`. |

## Where to go next

- For an attack, play a clip once: turn off `upper_loop` and clear the clip when it has ended; see [Aim while running](../../start/3d-scenes.md#aim-while-running).
- Footstep sounds at the right moment: [Footsteps and hits](../../start/3d-scenes.md#footsteps-and-hits-at-the-right-moment).
- Let the character fall: [Try a ragdoll](../three-d.md#try-a-ragdoll).
- Next tutorial: [Shiny metal and water](metal-and-water.md).
