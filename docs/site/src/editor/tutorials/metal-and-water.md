---
title: Shiny metal and water
order: 110
summary: Make balls of gold, chrome and sky-blue metal, mix a reflection with a colour, and fill a fountain with water that mirrors the sky.
---

In this tutorial you put three shiny balls in the courtyard and fill a fountain with water. Both mirror the sky. There is no code.

You will need:

- The project from [Your first 3D scene](first-3d-scene.md).

## 1. Give them something to mirror

Metal and water show what is around them, so start with a sky.

1. Open `scenes/main.scene`. If there is no `sky` entity, click **Add entity...**, type `sky`, click **Create** and choose **Add Component > Sky3D**.
2. Open **Preset** and choose **Clear Day**.

## 2. Make a golden ball

1. Choose **Scene tools... > Add shape... > Sphere**.
2. Set its position to `-2`, `0`, `-0.5`.
3. Under `MeshRenderer3D`, open **Reflection** and choose **Gold**.

The white ball turns into metal. Turn the view around it: the bright spots move over the surface. That movement is what makes it look real.

## 3. Compare the other looks

1. Click **...** at the top of the inspector, choose **Duplicate entity...**, type `chrome_ball` and click **Create copy**. Set its position to `-3.3`, `0`, `-0.5` and **Reflection** to **Chrome**.
2. Duplicate it once more as `sky_ball`. Set its position to `-4.6`, `0`, `-0.5` and **Reflection** to **Sky**.

**Chrome**, **Gold**, **Copper** and **DarkSteel** mirror a built-in picture of a bright room. They look the same in every scene. **Sky** mirrors the colours and the sun of your `Sky3D`. Select `sky`, choose the preset **Sunset** and watch: `sky_ball` takes the colours of the evening sky. Then choose **Clear Day** again.

> Note: Other objects never appear in a reflection. The character does not see itself in the ball.

<!-- shot: tut-metal/three-balls.png | Gold, chrome and sky balls side by side with the preset Clear Day, sky_ball selected with Reflection open in the inspector; project My World -->

## 4. Mix metal and colour

Pure metal hides the colour of the object. Mix the two for car paint or polished stone.

1. Select `chrome_ball`.
2. Click **Color** and choose violet.
3. Set **Reflection strength** to `0.5`.

The ball is violet with a shine. Use **Reflection tint** to colour the reflection itself.

To make only one part of a model shiny, such as the blade of a sword, set **Reflection** in the material of that part. Open the `.material.json` in **Project Files** and change it in **Documents**.

## 5. Place a fountain

1. Choose **Scene tools... > Add mesh...** and pick `assets/mesh/fountain.mesh.json`.
2. Set its position to `0`, `0`, `-3.8` and **Material override** to `assets/material/vertex.material.json`. The model has its own colours, and this white material shows them.
3. Choose **Add Component > Collider3D**. Set `shape` to **Cylinder** and click **Fit to model**.

The fountain is empty.

## 6. Fill it with water

1. Click **Add entity...**, type `water` and click **Create**.
2. Choose **Add Component > Water3D** and click **Add Transform3D**.
3. Set the position to `0`, `0.56`, `-3.8`. That is a little below the rim.
4. Turn on `round` and set `size_x` and `size_z` to `3.1`. The water is slightly wider than the opening, so you see no gap.

Blue water fills the basin. Look at it from a low angle: it mirrors more of the sky. Then try:

| Field | Try | What happens |
| --- | --- | --- |
| `clarity` | `0.8` | You see the bottom of the basin. |
| `reflection` | `1` | It looks like a mirror. |
| `ripples` | `0` | The surface is flat and calm. |
| `r`, `g`, `b` | `60`, `110`, `60` | A green pond. |

Keep what you like. The ripples stand still in the view. Click **Run** to see them move.

<!-- shot: tut-metal/fountain.png | The filled fountain from a low angle with sky colours in the water, water selected with Water3D open; project My World -->

## Common mistakes

| Problem | Fix |
| --- | --- |
| The metal has large flat patches. | The mesh has hard edges or uses **Flat** lighting. Use a mesh with smooth normals and set `lighting` to **Gouraud**. |
| The metal is dark. | The scene is dark. Metal needs light, too. |
| A flat wall does not look like a mirror. | A flat face shows almost one colour. Use reflections on curved shapes. |
| The water is invisible. | You look from below, or it lies under the floor. Water can only be seen from above. |
| The water does not tilt. | Water is always level. |
| The character walks through the fountain. | The fountain needs the `Collider3D`. |
| The character stands in the water and nothing happens. | Water is only a picture. For things that float, add `BuoyancyZone3D`; see [Physics components](../three-d.md#physics-components). |

## Where to go next

- Next tutorial: [Make it run well on the handheld](handheld-performance.md).
- [Shiny metal](../../start/3d-materials.md#shiny-metal) explains your own reflection picture, and [Water](../three-d.md#water) every field and limit.
- `examples/amberwell-courtyard` adds falling water to the same fountain with `UvScroll3D`.
