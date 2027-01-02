---
title: Make and place a particle effect
nav_title: Particle effect
order: 20
summary: Create a rising embers effect from disc particles in the VFX panel, then place it in a 2D scene with a ParticleEmitter2D entity and watch it play.
---

In this tutorial you add a campfire's rising embers to the particle gallery example. You create the effect in the **VFX** panel, tune its recipe while it plays, and place it in the scene. No code is needed.

You will need:

- The desktop editor.
- A copy of `examples/particle-gallery` from the SDK. Work on a copy so the original example stays unchanged.

## 1. Open the project

Start the editor and choose **File > Open Project...**, then select your copy of the `particle-gallery` folder. Its scene, `scenes/main.scene`, opens in **Scene Viewport** with four effects playing: smoke, sparks, bouncing rain and basic rain.

## 2. Create the effect

1. Choose **File > New > VFX / particles...**.
2. Choose **2D**, because the gallery is a 2D scene.
3. In **Name**, type `embers`. Leave **Path** as `assets/vfx`.
4. Click **Create**.

This is the dialog before you type the name:

![The New VFX dialog with 2D chosen](../../images/editor/tut-particle/new-vfx-dialog.png)

The new effect opens in the **VFX** panel. It is empty and has no layers yet.

## 3. Name the effect and set its length

Look at **Effect** in the settings at the right:

1. In **Name**, type `Embers` and press <kbd>Enter</kbd>.
2. Click the **Duration (ms)** box, type `3600000` and press <kbd>Enter</kbd>.

The duration is the length of the effect timeline in milliseconds. One hour keeps the embers rising for as long as the scene runs, like the other effects in this project.

## 4. Add a disc layer

Click **Add layer...** above the timeline and choose **Discs (no sprite)**. The new layer gets a row in the timeline, and its settings appear at the right.

A disc layer draws each particle as filled circles. It is the cheapest kind of particle to draw.

Give each ember a soft glow:

1. Under **Disc 1**, set **Radius scale** to `2` and **Alpha (0-255)** to `64`. This is a large, faint disc.
2. Click **Add disc**. Under **Disc 2**, leave **Radius scale** at `1` and **Alpha (0-255)** at `255`. This solid disc is drawn on top of the faint one.

## 5. Set the recipe

The recipe is below the discs, in four sections. Change these fields and leave the others as they are. Press <kbd>Enter</kbd> after typing each value. The view shows every change at once, so you can watch the effect take shape.

In **1. Spawn**:

| Field | Value | Why |
| --- | --- | --- |
| **Burst count** | `0` | No particles all at once at the start. |
| **Rate (particles / second)** | `25` | A steady stream instead. |
| **Shape** | **Circle**, with **Radius (px)** `6` | Embers come from anywhere in a small fire. |
| **Lifetime min / max (ms)** | `1500` and `2500` | Each ember lives 1.5 to 2.5 seconds. |
| **Extra velocity X min / max (px/s)** | `-8` and `8` | A little sideways drift. |
| **Extra velocity Y min / max (px/s)** | `-45` and `-25` | Negative Y is up, so embers rise. |
| **Initial scale min / max** | `1` and `2` | Some embers are bigger than others. |

In **2. Motion / forces**, set **Wind amplitude XY (px/s²)** to `6` and `0`, and **Wind period (ms, 0 = off)** to `2000`. The embers now sway left and right together every two seconds.

In **3. Over lifetime**:

1. Set **End scale multiplier** to `0.5`, so embers shrink as they cool.
2. Click the **Start colour and opacity** swatch and choose a bright yellow-orange (for example red 255, green 210, blue 90, alpha 255).
3. Click the **End colour and opacity** swatch and choose a dark red with alpha `0` (for example 200, 40, 20, 0), so embers fade out.

Leave **4. Streak** off.

![The embers effect playing in the VFX panel](../../images/editor/tut-particle/embers-preview.png)

If the panel shows **Invalid emitter**, a value is outside its range: for example, a minimum larger than its maximum. Correct it, or click **Discard change**.

Click **Save** at the top of the tab (or press <kbd>Ctrl</kbd>+<kbd>S</kbd>).

## 6. Place the effect in the scene

1. Click the **Scene Viewport** tab so `scenes/main.scene` is the active scene.
2. In **Entities**, click **Add entity...**. Type `campfire` as the **Key**, leave the prefab as **None**, and click **Create**.
3. With `campfire` selected, click **Add Component** and choose **Transform2D**. Set `x` to `110` and `y` to `230`. That is near the bottom of the screen, beside the smoke.
4. Click **Add Component** again and choose **ParticleEmitter2D**.
5. In its `asset` dropdown, choose `assets/vfx/embers.vfx.json`. Leave `emitting` ticked.

![The campfire entity with its ParticleEmitter2D](../../images/editor/tut-particle/campfire-inspector.png)

## 7. Watch it play

Look at **Scene Viewport**. If the effects are not moving, open **View options...** and tick **Play effects**. The embers rise from the campfire beside the smoke column.

![The particle gallery scene with the new embers beside the smoke](../../images/editor/tut-particle/campfire-viewport.png)

Save the scene with **File > Save All** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>S</kbd>). To see it in the game, click **Run** on the menu bar.

## Try next

- Change **Repeatable seed** on the layer, or `seed` on the entity, to get a different but repeatable pattern.
- Add a third disc with a larger radius and a very low alpha for a wider glow.
- Turn on **Ground (bounce)** and set **Restitution** to make the embers land and bounce.

Every field is described in [Effects and particles](../vfx.md).
