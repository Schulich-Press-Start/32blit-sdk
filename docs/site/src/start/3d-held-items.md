---
title: Hold something in first person
order: 107
group: 3D games
summary: Attach a gun, sword, torch or hands to a first-person camera so that it never pokes into walls, with its effects and the limits to know.
---

In a first-person game the player carries something in front of the camera. Close to a wall, a normal model would reach into the wall and lose its front. **Held in front of camera** prevents that: nothing in the world can cover the model. You need no code for it.

## Attach the item

1. Drag the model's entity onto the camera in **Entities**. It is now a child of the camera and moves with it.
2. Set **Position XYZ (metres)**. These values are measured from the camera: X goes right, Y goes up and -Z goes forward. `0.25`, `-0.2`, `-0.6` is a good start for the right hand.
3. Set **Rotation XYZ (degrees)** and **Scale XYZ** until it points forward and has the right size.
4. Under `MeshRenderer3D`, turn **Held in front of camera** on.
5. Click **Run** and walk up to a wall.

The 3D view of the editor looks at your scene from outside. There the item stays in its place, walls hide it like anything else, and you select and move it as usual. The setting shows when the game runs.

Keep the item farther from the camera than its `near_plane`, or its near end is cut off. That is the same with and without the setting.

## Hands, parts and effects

Everything below a held entity in the hierarchy is held too: other meshes, sprites, UI panels, decals and effects. Turn the setting on once, at the top:

```text
camera
  hands          Held in front of camera: on
    gun
      muzzle     a Vfx3D for the flash
      ammo       a Ui3D with the number of shots
```

The top entity may be invisible. Turn `visible` off on its `MeshRenderer3D` if you only need it as a handle.

Held things hide each other as usual, so the hands can close around the gun. Characters with an `Animator3D` work like any other mesh.

Two things are left out on purpose. A `LightBeam3D` and the beams of an effect reach far into the world, so walls still hide them. An effect that your code places in the world with [[sdk::Scene3D::play_effect_at]], such as a bullet hole, belongs to the world even when its entity is below the gun.

## Change it while the game runs

`held_in_front` takes effect on the next frame, for example when the player drops the gun:

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

void drop(sdk::GameScene &game, sdk::Entity gun) {
  if(auto *mesh = game.world.get<sdk::MeshRenderer3D>(gun)) mesh->held_in_front = false;
  if(auto *parent = game.world.get<sdk::Parent3D>(gun)) parent->parent = {};
}
```

Without its parent the gun's position counts from the middle of the world, so write its new place into its `Transform3D` in the same step.

## What to know

- **Light and fog:** they treat the item at its real place. In a dark corner it is dark, and a lamp beside it lights it.
- **Shadows:** with `cast_shadows` on, its ground shadow falls where the item really is. Shadows of other things are not drawn on it.
- **Water, rain, smoke and sprites of the world** never cover it either, even when they are nearer.
- **Only for what moves with the camera.** The item covers everything, also when another camera looks at it from far away. Turn the setting off when you switch to such a camera.
- **Flat camera:** it ignores the setting.
- **Field of view:** the item is seen through the same lens as the world. With a wide `fov`, models near the edge of the screen look stretched.
- **Frame modes:** with **Off** and **Overlap** the picture is exact. With [Always and Adaptive](3d-reprojection.md) the item stays still on the screen while the world behind it is moved. Its own movement, such as a recoil, then shows at the rate at which new pictures are drawn. During a fast turn a strip of a few pixels beside it is guessed from the world next to it. Rain behind a see-through sprite that you hold is missing there.
- `Bake light` leaves held meshes out.

## What it costs

Nothing while no mesh uses it. A held item is drawn before the world, so what it covers is not drawn at all, which often pays for it.
