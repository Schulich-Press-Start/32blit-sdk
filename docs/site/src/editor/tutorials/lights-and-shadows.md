---
title: Lights and shadows
order: 80
summary: Light a courtyard at night with a lantern, a street lamp with a visible beam and a flashlight, ground the character with a round shadow, and bake the light that never moves.
---

In this tutorial you light a courtyard at night. A lantern glows on a wall, a lamp throws a round pool of light with a beam you can see, and the character carries a flashlight. Then you give the character a shadow and bake the lantern's light into the wall. There is no code.

You will need:

- The project from [Your first 3D scene](first-3d-scene.md).
- For the last step only: Python with the SDK's tools. In the SDK folder, run `python -m pip install -e tools/blit-tools` once.

## 1. Make it night

Lamps need the dark.

1. If you have no `sky` entity yet, click **Add entity...**, type `sky`, click **Create** and choose **Add Component > Sky3D**.
2. Set `time` to `22` and turn `drive_light` off. Now you control the moonlight yourself. If you added fog or weather, turn their `enabled` off.
3. Select `directional`. Under `Light3D`, set `r` to `150`, `g` to `176`, `b` to `236`, `intensity` to `0.35` and `ambient` to `0.4`.

The courtyard is dark blue, but you can still see it.

> Tip: Do not make a night completely black. A lamp brightens what is there, so a surface that is black without it shows little of its texture.

## 2. Build a wall

1. Choose **Scene tools... > Add mesh...** and pick `assets/mesh/wall_block.mesh.json`.
2. Set **Position XYZ (metres)** to `0`, `1.5`, `-6` and **Scale XYZ** to `14`, `3`, `0.3`.
3. Set **Material override** to `assets/material/brick.material.json`.
4. Choose **Add Component > Collider3D**, so that the character cannot walk through it. The collider is scaled with the entity.
5. Add `assets/mesh/lantern.mesh.json` the same way. Set its position to `-4`, `1.4`, `-5.6` and its **Material override** to `assets/material/cloth.material.json`.

A brick wall stands at the back, with a lantern on its left.

## 3. Light the lantern: a point light

A point light shines in all directions, like a bulb.

1. Choose **Scene tools... > Add point light at view target**.
2. Set its position to `-4`, `1.8`, `-5`. That is just in front of the lantern.
3. Under `Light3D`, set `r` to `255`, `g` to `180`, `b` to `90` and `range` to `4`.

The violet crate and the floor near the lantern turn warm. The wall hardly changes. The renderer works out a point light only at the corners of each face, and the corners of this wall are far away. Step 8 fixes that.

## 4. Add a lamp: a spot light

A spot light is a cone. It is worked out for every pixel, so its pool is round on any surface.

1. Choose **Scene tools... > Add spot light from view**.
2. Set its position to `3.5`, `4`, `-3`, above the orange crate.
3. Set **Rotation XYZ (degrees)** to `-90`, `0`, `0`. It now points straight down.
4. Under `Light3D`, set `r` to `255`, `g` to `220`, `b` to `160`, `range` to `5` and `angle` to `50`.

The crate stands in a round pool of light. `softness` sets how much of the pool fades at its edge.

## 5. Show the light in the air

A spot light does not show between the lamp and the floor. A light beam does, but it lights nothing. Together they make a lamp.

1. With `spot` still selected, choose **Add Component > LightBeam3D**.
2. Turn `forward` on. The beam now shines the same way as the spot light.
3. Set `length` to `4`, so that it ends at the floor.
4. Set `start_width` to `0.3` and `end_width` to `3.7`. That matches an `angle` of 50.
5. Set `r` to `255`, `g` to `220`, `b` to `160` and `strength` to `0.4`.

A soft shaft of light falls from the lamp. Use the **Rotate** gizmo on the entity: the pool and the beam turn together.

<!-- shot: tut-lights/lamp-and-beam.png | Night courtyard with the lantern, the brick wall and the lamp with its beam over the orange crate; spot selected with Light3D and LightBeam3D open; project My World -->

## 6. Carry a flashlight

1. Choose **Scene tools... > Add spot light from view**. The new entity is called `spot2`.
2. Choose **Add Component > Parent3D** and set `parent` to `@keeper`. The light keeps its place in the world, so you move it next.
3. Set **Position XYZ (metres)** to `0`, `1.2`, `-0.3` and **Rotation XYZ (degrees)** to `-15`, `0`, `0`. These values are now measured from the character.
4. Set `range` to `8` and `angle` to `40`.
5. Click **Run** and walk around. The light goes where the character looks.

For a first-person game, use the camera as the parent and leave the position and the rotation at 0.

> Note: A spot light has no shadows and shines through walls. Keep its `range` short near thin walls.

## 7. Give the character a shadow

Without a shadow, a character seems to float.

1. Select `keeper` and choose **Add Component > RoundShadow3D**.
2. Turn the view until you see the feet. A soft dark spot lies on the floor.

The spot falls on colliders, so it needs the `Collider3D` of the floor. It also works on crates, steps and slopes, and it fades while the character is in the air. `radius` sets its size and `opacity` how dark it is.

For a shadow with the real shape of the model there is a second kind, the ground shadow. Use it by day on a flat floor:

1. On `directional`, turn `cast_shadows` on. Leave `shadow_plane_y` at `0`, the height of the floor.
2. On each mesh that should cast, open **Advanced / all fields** under `MeshRenderer3D` and turn `cast_shadows` on.

Choose one kind per character. Both together make the floor twice as dark. Only the directional light casts ground shadows, and they fall on that one flat height only.

## 8. Bake the light that never moves

Baking paints light into the textures. Use it for walls, floors and lamps that never change. It fixes the lantern: the wall gets a smooth glow. It also makes those meshes faster to draw.

1. Choose **File > Save All**. Baking reads the saved file.
2. Choose **Scene tools... > Bake light...**.
3. Under **Meshes**, click **None**, then tick `pavement` and `wall_block`. The character cannot be ticked, because it moves.
4. Under **Lights to bake**, keep `directional` and `point` ticked. The spot lights are not in the list. They also shine on baked meshes while the game runs.
5. Set **Detail** to `0.5`. This keeps the textures small: about 170 KiB here. At 1 the stones stay sharper, and it takes about 670 KiB.
6. Wait for **Texture memory**, then click **Bake** and **Open baked scene**.

Compare the two tabs. In `world_baked.scene` the lantern throws a round glow on the bricks.

<!-- shot: tut-lights/baked-compare.png | The wall with the lantern side by side: world.scene and world_baked.scene; project My World -->

To play the baked scene, write `"scenes/world_baked.scene"` as the `scene` in `blit-project.json` and click **Run**. Keep editing `world.scene`, and bake again after every change to a wall or a baked light.

Bake when the light and the surface both stay still. Do not bake a lamp that flickers or can be switched off, or a scene where the time of day changes.

> Warning: The baker uses the light as you set it in `Light3D`. It does not know the time in `Sky3D`. This is why step 1 turns `drive_light` off. With it on, a baked night comes out too bright.

## Common mistakes

| Problem | Fix |
| --- | --- |
| The lamp lights nothing. | It points up or sideways. Set the X rotation to `-90`. Or its `range` is shorter than its height. |
| The beam goes down, but the light goes another way. | Turn `forward` on. |
| The beam makes the air bright, but not the floor. | A beam lights nothing. Add a `Light3D` with `kind` **Spot** to the same entity. |
| A point light lights a large floor in one piece, or not at all. | Use a spot light, or bake it. |
| There is no round shadow. | The floor has no `Collider3D`. |
| **Bake light...** is grey. | Save the scene first. |
| The bake window asks for Python tools. | Run the command it shows, in the SDK folder. |

## Where to go next

- Next tutorial: [Fire, smoke and sparks](fire-and-smoke.md).
- [Lighting and shadows](../../start/3d-lighting.md) has every field, the limits and the costs. In short: four point lights and four spot lights can reach the picture at once.
