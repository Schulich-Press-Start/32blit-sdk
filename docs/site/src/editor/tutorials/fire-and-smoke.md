---
title: Fire, smoke and sparks
order: 90
summary: Build a campfire with flames, smoke and a flickering light, a broken machine that throws sparks, and an explosion you set off with a button.
---

In this tutorial you build a campfire with smoke and a warm, flickering light. A broken crate throws sparks, and a button sets off an explosion. The effects need no images and no code. A few lines of code make the light flicker and start the explosion.

You will need:

- The project from [Your first 3D scene](first-3d-scene.md). It looks best at night: see step 1 of [Lights and shadows](lights-and-shadows.md).

## 1. Light a fire

1. Open `scenes/world.scene`.
2. Choose **Scene tools... > Add particle effect**. A fire starts on the ground in front of the view.
3. Set **Position XYZ (metres)** to `1.8`, `0`, `-1.5`.

The fire burns in the view at once. If it stands still, open **View options...** and turn on **Play particles (view only)**.

The entity is called `effect`. Under `ParticleEmitter3D`, try these fields:

| Field | Try | What happens |
| --- | --- | --- |
| `size` | `2` | The whole fire is twice as large. |
| `amount` | `0.3` | A few flames, like a fire going out. |
| `speed` | `2` | The flames shoot up. |
| `life` | `2` | The flames reach higher, because they live longer. |

Set them all back to `1`.

> Note: The entity's **Scale XYZ** does not change an effect. Use `size`.

## 2. Add smoke

1. Choose **Scene tools... > Add particle effect** again. The new entity is called `effect2`.
2. Set its position to `1.8`, `0.8`, `-1.5`, just above the flames.
3. Open `preset` and choose **Smoke**.
4. Set `amount` to `0.5` and `opacity` to `0.5` for a thin column.

Scene lights do not change particles, so grey smoke looks too bright at night. Give it darker colours:

1. Turn on `own_colors`.
2. Set `r`, `g`, `b` to `90`, `90`, `100`. This is the colour of new smoke.
3. Set `end_r`, `end_g`, `end_b` to `40`, `40`, `50`. This is the colour it turns into.

## 3. Let the fire light the ground

A fire does not light the scene by itself. Put a lamp in it.

1. Click **Add entity...**, type `fire_light` and click **Create**.
2. Choose **Add Component > Light3D**. The section says that it needs a `Transform3D`. Click **Add Transform3D**.
3. Set the position to `1.8`, `1`, `-1.5`.
4. Under `Light3D`, set `kind` to **Point**, `r` to `255`, `g` to `150`, `b` to `60` and `range` to `5`.

The floor around the fire glows orange.

<!-- shot: tut-fire/campfire.png | Night courtyard with the campfire, thin dark smoke and the orange glow on the floor; effect selected with ParticleEmitter3D open; project My World -->

## 4. Throw sparks

1. Add one more particle effect, `effect3`.
2. Set its position to `-3.5`, `1.1`, `-3.5`. That is the top of the violet crate.
3. Set `preset` to **Sparks**.

Bursts of sparks jump from the crate and fall down. Sparks do not bounce. They vanish when they fall through the floor.

Particles fly along the entity's Y axis. Set **Rotation XYZ (degrees)** to `0`, `0`, `-60` to throw them to the side. Two equal effects next to each other should have different `seed` values, so that they do not move alike.

## 5. Prepare an explosion

1. Click **Add entity...**, type `boom` and click **Create**.
2. Choose **Add Component > ParticleEmitter3D** and click **Add Transform3D**.
3. Set the position to `3.5`, `1`, `-3`, on the orange crate.
4. Set `preset` to **Explosion**. The view repeats it after a short pause, so that you can look at it.
5. Turn off `loop` and `enabled`. Now it waits for your code.

## 6. Add the code

Open `game.cpp` and add these two functions above `update()`:

```cpp chain=world3d
// Make the fire's light flicker. Two waves that do not line up look random.
void flicker(uint32_t time) {
  sdk::Light3D *light = game.world.get<sdk::Light3D>(game.world.find("fire_light"));
  if(light == nullptr) {
    return;
  }
  light->intensity = 1.0f + 0.2f * std::sin(time * 0.013f) + 0.1f * std::sin(time * 0.031f);
}

// MENU sets off the explosion.
void check_explosion() {
  if(blit::button_just_pressed(blit::Button::MENU)) {
    view->scene().burst_particles(game.world.find("boom"));
  }
}
```

Then call them at the end of `update()`:

```cpp chain=world3d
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
  flicker(time);
  check_explosion();
}
```

## 7. Run it

Click **Run**. The fire burns, the light flickers, and sparks jump from the violet crate. Press MENU (<kbd>Esc</kbd> or <kbd>2</kbd> on the keyboard): the orange crate explodes. Press it again while the smoke still hangs there, and a second explosion starts.

<!-- shot: tut-fire/explosion.png | The running game at the moment of the explosion on the orange crate, campfire in view; project My World -->

To let something explode where a shot lands, move the `boom` entity first; see [Play an explosion from code](../../start/3d-particles.md#play-an-explosion-from-code).

## Common mistakes

| Problem | Fix |
| --- | --- |
| The effect does not move in the view. | Turn on **View options... > Play particles (view only)**. |
| The explosion goes off when the game starts. | Turn `enabled` off on `boom`. |
| MENU does nothing. | The key must be exactly `boom`. |
| The fire gives no light. | Particles never light the scene. Add the point light of step 3. |
| The smoke glows at night. | Turn on `own_colors` and choose dark colours. |
| The scene does not load and the message is about the number of particles. | All effects together may need 512 particles. Lower `amount` or `life`. |

## Where to go next

- Try **Steam** on a pipe: turn the entity to aim the jet.
- Next tutorial: [A character that walks, runs and aims](character-animation.md).
- [3D particles](../../start/3d-particles.md) has every field and the limits. For particles in a 2D game, see [Make and place a particle effect](particle-effect.md).
