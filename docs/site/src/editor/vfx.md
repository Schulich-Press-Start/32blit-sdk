---
title: Effects and particles (VFX)
nav_title: VFX
order: 110
group: Panels
summary: Build .vfx.json effects from sprite and disc layers, tune every particle recipe field with a live preview, add audio cues, and place effects in a 2D scene.
---

The **VFX** panel edits effect files (`.vfx.json`). An effect is a timeline with a duration, a list of layers drawn back to front, and optional audio cues. A layer is either a still or animated sprite, or a **particle emitter** that spawns many particles from one recipe. The game plays the same file through the `Vfx2D` and `ParticleEmitter2D` components, so what you see in the panel is what the game draws.

![The VFX panel editing the smoke effect of the particle gallery](../images/editor/vfx/vfx-panel.png)

## Create or open an effect

- Click **+** at the end of the VFX tab row, or choose **File > New > VFX / particles...**. Enter a name and folder (the default is `assets/vfx/effect`) and click **Create**. The `.vfx.json` extension is added for you.
- Click a `.vfx.json` file in **Project Files** to open it in its own tab.

The new effect has the name `Effect`, a duration and no layers. Each tab has **Save** and **Show Text**. **Show Text** opens the same file as JSON; **Show Preview** returns to the visual editor. If the JSON cannot be read, the panel shows the error and asks you to fix it in the text view.

## Preview and playback

The preview plays an effect as soon as you open it and again after every change, so effects that only emit over time (such as rain) appear without pressing anything. This automatic playback is silent.

| Control | Action |
| --- | --- |
| **Reload referenced assets** | Reads the sprites, PNGs and audio file that the effect uses from disk again. |
| **Play effect** | Plays the effect from the start, including its audio cues. Disabled while a sprite, PNG or audio cue cannot be loaded. |
| **Stop effect** | Stops playback and returns to time 0. |
| **Preview emission (view only)** | Turn off to see the layers without particles. It changes only the preview, not the file. |
| **Timeline (ms)** | Drag to scrub to any time. Scrubbing stops playback. |
| **Fit View** | Resets zoom and pan so the whole effect fits. |

The line after the buttons counts the live particles. The same seed always gives the same particles, so scrubbing back and forth is repeatable.

Navigate the preview:

- Mouse wheel: zoom in or out at the cursor.
- Middle drag, or left drag: pan.
- **Fit View**: frame the effect again. Until you zoom or pan, the view keeps framing the effect as it grows.

The grey cross marks the effect's origin, which is the position of the entity that plays it. The preview frames the area particles can reach during their lifetime. A layer with a ground draws the ground line and its raised blocks in green under the particles.

## Effect settings

- **Effect name**: a label stored in the file. Type a new name and click **Apply name**.
- **Duration (ms)**: the length of the effect timeline. It must contain every layer start and every cue time; the tooltip shows the minimum.

## Layers

The **Effect layers / emitters (back to front)** section lists the layers. The first layer is drawn at the back. An effect holds up to 64 layers.

| Control | Action |
| --- | --- |
| **Add layer** | Choose **Discs (no sprite)** for a disc particle layer, or a saved sprite for a sprite layer. |
| **New layer from PNG...** | Opens the Sprites panel to create a sprite from a PNG. Pick a clip or a cell there and click **Save & bind clip** or **Save & bind cell** to save the sprite and add it to this effect as a new layer. **Cancel binding** stops without adding a layer. |
| **Layer** | Selects the layer to edit. Layers are numbered from the back. |
| **Move back**, **Move front** | Moves the selected layer one place in the drawing order. |
| **Remove layer** | Deletes the selected layer. |
| **Sprite** | Changes the selected layer's sprite, or turns it into a disc layer. |
| **Start (ms)** | When the layer appears on the effect timeline. |
| **Offset (px)** | X and Y offset of the layer from the effect origin. |

### Sprite layers

A sprite layer shows one sprite. **Frame source** chooses **Static cell** or one of the sprite's clips:

- With **Static cell**, **Cell (zero-based)** picks the atlas cell to show.
- With a clip, the layer plays the clip from its start time. **Clip offset (ms)** starts the clip part way through.

Tick **Particle emitter** to make the sprite layer emit particles instead of showing the sprite once. Each particle then draws the sprite (or clip frame), scaled, rotated and tinted by the recipe.

### Disc layers

A disc layer (**Discs (no sprite)**) is always a particle emitter. Each particle draws one or more filled circles in order, back to front. Discs are the cheapest particle to draw on handheld devices; a sprite particle costs several times more per pixel.

![A disc layer with three discs](../images/editor/vfx/vfx-discs.png)

For each disc:

- **Radius scale**: the disc radius is this scale times the particle's current scale, rounded down to whole pixels. A radius of 0 draws the particle's single pixel.
- **Alpha (0-255)**: multiplies the particle's own alpha.
- **Remove disc** deletes it (a layer keeps at least one disc). **Add disc** adds another, up to 4 discs.

A glow, for example, is a large faint disc behind a smaller solid disc.

## Particle recipe

When a layer is a particle emitter, its recipe appears below it. **Repeatable seed** chooses the random sequence; the same seed gives the same particles every time. Positions are in pixels, times in milliseconds or seconds as labelled, and angles in radians. The recipe is applied in order: spawn, then motion and forces, then colour, scale and rotation over the particle's lifetime.

Each pair of boxes is a minimum and a maximum. A particle picks a random value between them when it is born. Enter the same value in both boxes for a fixed value.

### 1. Spawn

| Field | Meaning |
| --- | --- |
| **Capacity** | The most particles alive at once (1 to 65536). When the pool is full, new births are dropped; live particles are never replaced. |
| **Burst count** | Particles born at once when the layer starts (0 to 65536). |
| **Rate (particles / second)** | Continuous births after the burst (0 to 10000). |
| **Emission duration (ms)** | How long continuous births last. 0 emits until the effect ends or the game stops the emitter. |
| **Shape** | Where particles are born: **Point** (the layer origin), **Circle** (inside **Radius (px)**) or **Rectangle** (inside **Half extents (px)**, X and Y). |
| **Lifetime min / max (ms)** | How long each particle lives. Must be positive. |
| **Speed min / max (px/s)** | Launch speed along the launch direction. |
| **Direction min / max (radians)** | Launch direction. 0 points right and angles grow clockwise, because Y grows downward: about 1.57 is straight down and about -1.57 (or 4.71) is straight up. |
| **Extra velocity X min / max (px/s)**, **Extra velocity Y min / max (px/s)** | A velocity box added to the launch velocity. Use it instead of speed and direction for effects such as smoke that rises at 40 to 60 px/s and drifts 10 px/s either way. |
| **Initial scale min / max** | Scale at birth. A sprite particle draws the sprite at this scale; a disc particle multiplies its disc radii by it. |
| **Initial rotation min / max (radians)** | Rotation at birth. Disc particles ignore rotation. |

### 2. Motion and forces

| Field | Meaning |
| --- | --- |
| **Gravity XY (px/s²)** | Constant acceleration. Positive Y pulls down. |
| **Drag per second** | Slows particles down over time. 0 means no drag. |
| **Angular velocity min / max (rad/s)** | Spin speed. |
| **Wind amplitude XY (px/s²)** | The strength of a gust shared by every particle. |
| **Wind period (ms, 0 = off)** | Length of one gust cycle, up to 60000 ms. The push is amplitude x sin(2 pi (time + phase) / period), on the emitter's own clock. |
| **Wind phase (ms)** | Shifts the gust cycle, from 0 to the period. |
| **Ground (bounce)** | Adds a floor that particles bounce on. |

With **Ground (bounce)** ticked:

| Field | Meaning |
| --- | --- |
| **Ground Y below origin (px)** | Height of the floor, measured down from each particle's birth point. The ground moves with the entity that plays the effect. |
| **Restitution min / max (0-1)** | The fraction of vertical speed kept after a bounce. 0 stops the particle on the ground; 1 bounces it back at full speed. |
| **Slide (horizontal speed kept, 0-1)** | The fraction of horizontal speed kept on contact. 0 stops sideways movement; 1 keeps it, so particles skid along the floor. |
| **Splash min / max (px/s)** | Random sideways speed added on contact, for splashes. |
| **Add raised block** | Adds a block that raises part of the ground, up to 4 blocks. Each block has **left / right (px)** edges, measured from the birth point, and **Block top below origin (px)**. **Remove block** deletes it. |

![A rain recipe with a ground and one raised block](../images/editor/vfx/vfx-ground.png)

> Note: Ground contacts are tested at each update. A particle that passes the side of a block between two updates is not caught.

### 3. Over lifetime

| Field | Meaning |
| --- | --- |
| **End scale multiplier** | Scale at the end of life, as a multiple of the initial scale. Values above 1 grow particles (smoke); values below 1 shrink them (sparks). |
| **Birth color / alpha** | Colour and opacity at birth. Click the swatch to open the colour picker. |
| **Add color stop** | Adds an intermediate colour, up to 4 stops. Each stop has **Stop at (life fraction)**, from 0 (birth) to 1 (end of life), and **Stop color / alpha**. Stops must be in increasing order. **Remove stop** deletes one. |
| **End color / alpha** | Colour and opacity at the end of life. |

The colour moves smoothly from birth colour through each stop to the end colour. Fading alpha to 0 makes particles disappear gently.

### 4. Streak

| Field | Meaning |
| --- | --- |
| **Streak time (ms, 0 = off)** | Draws fading copies behind each particle along its velocity: one copy per pixel of speed x time. Use it for rain and sparks. |
| **Streak max length (px)** | Upper limit on the number of copies, from 1 to 64. |
| **Streak tail alpha (0-255)** | Opacity of the last copy, as a fraction of the particle's alpha (255 keeps it fully opaque). Copies fade from the particle's alpha towards this value. |

### Invalid values

If a recipe value is out of range, the panel shows **Invalid emitter** with the limits, keeps your input and does not save or preview the invalid recipe. Fix the value, or click **Discard visual edits**. The full list of limits is in [Particles](../api/particles.md#recipe-limits).

## Edits, undo and saving

A change is applied to the file when you release a drag, press <kbd>Enter</kbd> or move to another box. Each applied change is one undo step: use **Edit > Undo** (<kbd>Ctrl</kbd>+<kbd>Z</kbd>) and **Edit > Redo** (<kbd>Ctrl</kbd>+<kbd>Y</kbd> or <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Z</kbd>).

While an edit is not yet applied, a notice appears with **Apply visual edits** and **Discard visual edits**. Saving, undo and **Show Text** wait until you apply or discard it.

Save with **Save**, **File > Save Effect** (<kbd>Ctrl</kbd>+<kbd>S</kbd>) or **File > Save All**. A tab with unsaved changes shows a dot.

## Audio cues

The **Audio timeline** section plays sound cues at set times:

1. Choose an **Audio descriptor** (a `.audio.json` cue file; see Audio).
2. Click **Add cue**, choose a **Cue ID** and set **At (ms)**.
3. **Remove cue** deletes a cue.

Cues play when you click **Play effect**, not during the silent automatic playback. The descriptor cannot be cleared while cues use it. The browser editor does not play audio.

## Place an effect in a 2D scene

Effects are placed with a component on an entity that also has `Transform2D`. The effect origin is the entity's position.

| Component | Fields | Use |
| --- | --- | --- |
| `ParticleEmitter2D` | `asset`, `layer`, `seed`, `emitting` | Particle sources such as smoke, rain or a torch. `seed` sets the random sequence for this entity. Turning `emitting` off stops new births and lets live particles finish. |
| `Vfx2D` | `asset`, `layer`, `playing` | A composition such as a hit flash or a pickup sparkle. Turning `playing` off removes it at once; turning it on again restarts it. |

Both follow the entity: when the entity moves, new particles are born at its new position. The game needs `Transform2D` on the same entity, or the scene reports an error.

In the inspector, the `asset` field is a dropdown of the project's `.vfx.json` files (**No effect** clears it). `layer` is the shared draw order: smaller values draw nearer the front. See [the inspector](entities.md#the-inspector) for adding a component.

With **View options... > Play effects** on, the 2D Scene Viewport plays every placed effect whose `playing` or `emitting` field is on, using the SDK's own drawing and the runtime layer order. All effects loop on one shared clock. Playback in the viewport is a preview only and does not change the scene. See [Effects in the viewport](scene-viewport.md#effects-in-the-viewport).

![The particle gallery scene with Play effects on](../images/editor/vfx/viewport-effects.png)
<!-- shot: editor/vfx/viewport-effects.png | retake with the current menu bar: all four effects playing in the Scene Viewport; examples/particle-gallery, scenes/main.scene -->

For the step-by-step version, see the tutorial [Make and place a particle effect](tutorials/particle-effect.md). For controlling effects from game code, see [Particles](../api/particles.md).
