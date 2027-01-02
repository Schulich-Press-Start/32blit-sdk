---
title: Effects and particles (VFX)
nav_title: VFX
order: 110
group: Panels
summary: Build 2D and 3D effects from layers on a timeline, with particles, pictures, meshes, light and sound, a live preview and ready-made starting points.
---

The **VFX** panel edits effect files: fire, explosions, magic circles, rain, muzzle flashes. An effect is a timeline with a duration, a list of layers and optional sounds. There are two kinds:

| | 2D effect (`.vfx.json`) | 3D effect (`.vfx3d.json`) |
| --- | --- | --- |
| Made of | Sprites and discs, still or as particles | Particles, pictures, meshes, lights and light beams |
| Measured in | Pixels | Metres |
| Played by | `Vfx2D` and `ParticleEmitter2D` | `Vfx3D` |

The panel works the same way for both. The game draws the same file with the same code, so what you see in the panel is what you get.

![The VFX panel with a 3D launch pad effect](../images/editor/vfx/vfx-panel-3d.png)

## Create or open an effect

1. Click **+** at the end of the VFX tab row, or choose **File > New > VFX / particles...**.
2. Choose **3D** or **2D**. The kind of scene you are working in is chosen already.
3. For a 3D effect, choose what to **start from**: an empty effect, or one of the ready-made ones such as **Fire**, **Explosion**, **Launch Pad**, **Shockwave**, **Magic Circle**, **Muzzle Flash** or **Falling Leaves**. They are ordinary effects that you can change as you like. The pictures and meshes they need are added to `assets/vfx`; files you already have there stay as they are.
4. Enter a name and click **Create**.

![The New VFX dialog with 3D chosen and the list of ready-made effects open](../images/editor/vfx/new-vfx-dialog.png)

Click an effect file in **Project Files** to open it. Every effect has its own tab, marked **2D** or **3D**. Another tab keeps its unsaved changes, its undo steps and its view while you work elsewhere, and only the tab you see plays. An effect cannot change its kind, but you can [start a 3D effect from a 2D one](#start-from-a-2d-effect).

**Show Text** opens the same file as JSON; **Show Preview** returns to the visual editor.

## The parts of the panel

- **View**, at the left: the effect as it plays.
- **Settings**, at the right: the chosen layer, the whole effect and its sounds.
- **Timeline**, below: one row for each layer with a bar that shows when it is active, and a row with the sounds.

In a narrow or low panel the three parts stand below each other and scroll.

### Timeline

An effect plays as soon as you open it, without sound.

| Control | Action |
| --- | --- |
| **Play**, **Pause** | **Play** also plays the sounds. |
| **<**, **>** | One frame back or forward. |
| **Loop** | Plays the effect again and again in this view. It does not change the file. |
| **Speed** | Speed of this view, for a closer look at something quick. |
| Slider | Drag to any moment. The same moment always looks the same. For an effect without an end, the timeline shows its start: 5 seconds, or longer when a layer or sound needs more. |
| A layer's name | Chooses the layer. |
| A layer's bar | Drag it to change when the layer starts. |
| A sound's mark | Drag it to change when the sound plays. |
| **Add layer...** | Lists everything a layer can be. |
| **Duplicate**, **Up**, **Down**, **Remove layer** | Work on the chosen layer. |

The last layer in a 2D effect is drawn in front. In a 3D effect the order has no meaning: what is nearer to the camera is in front.

### View

In a 2D effect the mouse wheel zooms and a left or middle drag moves the view. The grey cross is the position of the entity that plays the effect. Turn **Emit particles** off to watch the living particles run out.

In a 3D effect drag with the right button to look around, with the middle button to move, and use the wheel to come closer. **Floor** shows a floor at the height of the entity, on which lights show. **Bright** tries the effect by day: glow is strong in the dark and weak on bright surroundings.

**Fit** shows the whole effect again.

### Effect settings

- **Name**: a label stored in the file.
- **Duration (ms)**: length of one round. It must contain every layer start and every sound. The longest value, `3600000`, stands for an effect without an end. The timeline then shows only the first five seconds, or more if a layer, a particle or a sound needs it, and the effect plays on after that.
- **Loop** (3D): play until it is stopped. **Already going when the scene starts** lets a fire look as if it had burned for a while.

> Note: A 2D effect removes everything at its end, also particles that still fly. A 3D effect lets flying particles finish their life, in a loop as well.

**Read the files again** loads the pictures, meshes and sounds from disk. Use it after you changed them in another program.

### Sounds

1. Choose a **Sound list**, an `.audio.json` file. Make one with **File > New > Audio cue file...**.
2. Move the timeline to the moment and click **Add sound**.
3. Choose the **Sound**.

All effects share one channel: a new sound replaces the one that plays. The browser editor plays no sound.

## 3D layers

An effect can have 8 layers, two of them lights. All places and directions are on the entity's own axes: turn the entity and the effect turns with it. Y is up.

**Add layer...** offers:

- **Particles**: many of the same kind, from **Soft dots**, **Puffs**, **Sparks**, or from your own **image**, **mesh** or **sprite**.
- **One that grows, moves or turns**: a single image, mesh or sprite, such as a shockwave ring or a shield.
- **Light**: a lamp, or a visible **light beam**.

Every layer has a **Layer name**, a **Start (ms)** and a **Place XYZ (m)**.

### Pictures and meshes

| Setting | Meaning |
| --- | --- |
| **Looks like** | Soft dot, puff or spark (particles only), image, sprite or mesh. |
| **Faces** | **The camera**; **The camera, upright** for flames and trees; **A direction**, where 0, 1, 0 lies flat on the ground; **The way it flies** for streaks. |
| **Clip** (sprite) | An animation, or **One picture**. |

Draw images in white and grey and give them their colour in the layer: one ring then serves many effects. Use the image's transparency for its shape.

A mesh with full opacity and no glow is **solid**: lamps and the sun light it like the rest of the scene, and it keeps its start colour. Use that for debris. With less opacity or some glow it is **see-through**: nothing lights it. Use that for shields and bands of light.

### Particles

| Setting | Meaning |
| --- | --- |
| **Starts in** | A point, a disc, a ring, a box or a ball. |
| **Particles per second**, **Particles at once** | A steady stream, and a number born together when the layer starts. |
| **Born for (ms, 0 = until the end)** | How long new particles are born. |
| **Lifetime from / to (ms)** | Each particle takes a random value between the two. |
| **Flies** | **Along a direction** or **Away from the middle**. |
| **Spread (degrees)** | How far to the side; 180 is every way. |
| **Speed from / to (m/s)** | Speed at birth. |
| **Pull XYZ** | 0, -9.8, 0 falls like a stone. A small Y above 0 is hot air; X and Z are wind. |
| **Slowed by air** | Higher values stop particles sooner. |
| **Sways by (m)** | Swings from side to side, like a leaf. |
| **Comes to rest on the ground** | The ground is the height of the entity. Without this, particles fall through. |
| **Moves along with the entity** | Without this, flying particles stay behind when the entity moves. |
| **Radius from / to (m)** | Size at birth. For a mesh it is the scale. |
| **Own size halfway**, **Size at the end** | As a multiple of the size at birth. |
| **Turned at birth**, **Turns** | For images, sprites and meshes. Meshes tumble in every direction. |
| **Random numbers** | The same number always gives the same particles. |

### One image or mesh that moves

**Shows for (ms)** is how long it is there and **Again every (ms, 0 = once)** starts it again within one round. It can grow, **move**, **turn** and let its picture **slide**. **Start and end slowly** makes movement and growth smooth.

### Colour and glow

Choose the start and end colour with their opacity, and up to three colours in between. An opacity of 0 at the end fades it out.

**Glow** decides how it mixes with what is behind it: 0 covers it, like smoke, and 1 only adds light, like fire. Values in between do both.

### Lights

A light shines **all around** or in **a cone**. It changes its strength with the opacity of its colour and its reach with the size.

- A light all around colours the corners of meshes, so a floor made of a few large triangles shows little of it. A cone lights every pixel.
- At most four lamps of each kind light a view. The lamps of a level go first: where four of them reach the view, the light of an effect does not show.

### What an effect costs

The view tells you whether the **fill** is **light**, **medium** or **heavy**: how much time the see-through area costs, seen from where you look. Heavy means more than about 2 ms of a frame on the Miyoo Mini Plus. Move closer and it grows. To make an effect cheaper, use fewer large see-through layers on top of each other. Small sparks cost almost nothing. See [3D effects](../start/3d-particles.md#what-they-cost).

## Start from a 2D effect

Choose **3D** in the **New VFX** dialog and pick one of your 2D effects at the end of the list. **Pixels per metre** sets its size. You get a new 3D file with the first eight layers; the 2D effect stays as it is. Bouncing becomes resting on the ground, and discs become soft dots.

## 2D layers

![The VFX panel editing a 2D smoke effect](../images/editor/vfx/vfx-panel.png)

The first layer is drawn at the back. A 2D effect holds up to 64 layers. **Add layer...** offers **Discs (no sprite)**, every saved sprite, and **New sprite from PNG...**, which opens the Sprites panel: pick a clip or a cell there and click **Save & bind clip** or **Save & bind cell**.

Every layer has a **Sprite** (or discs), a **Start (ms)** and an **Offset (px)** from the effect's position.

### Sprite layers

A sprite layer shows one sprite. **Frame source** chooses **Static cell** or one of the sprite's clips:

- With **Static cell**, **Cell (zero-based)** picks the atlas cell to show.
- With a clip, the layer plays the clip from its start time. **Clip offset (ms)** starts the clip part way through.

Tick **Particle emitter** to make the sprite layer emit particles instead of showing the sprite once. Each particle then draws the sprite (or clip frame), scaled, rotated and tinted by the recipe.

### Disc layers

A disc layer (**Discs (no sprite)**) is always a particle emitter. Each particle draws one or more filled circles in order, back to front. Discs are the cheapest particle to draw on handheld devices; a sprite particle costs several times more per pixel.

For each disc:

- **Radius scale**: the disc radius is this scale times the particle's current scale, rounded down to whole pixels. A radius of 0 draws the particle's single pixel.
- **Alpha (0-255)**: multiplies the particle's own alpha.
- **Remove disc** deletes it (a layer keeps at least one disc). **Add disc** adds another, up to 4 discs.

A glow, for example, is a large faint disc behind a smaller solid disc.

## 2D particles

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

> Note: Ground contacts are tested at each update. A particle that passes the side of a block between two updates is not caught.

### 3. Over lifetime

| Field | Meaning |
| --- | --- |
| **End scale multiplier** | Scale at the end of life, as a multiple of the initial scale. Values above 1 grow particles (smoke); values below 1 shrink them (sparks). |
| **Start colour and opacity** | Colour and opacity at birth. Click the swatch to open the colour picker. |
| **Add colour in between** | Adds a colour, up to 4. **At (part of its life)** places it, from 0 (birth) to 1 (end of life). **Remove colour** deletes it. |
| **End colour and opacity** | Colour and opacity at the end of life. |

The colour moves smoothly from birth colour through each stop to the end colour. Fading alpha to 0 makes particles disappear gently.

### 4. Streak

| Field | Meaning |
| --- | --- |
| **Streak time (ms, 0 = off)** | Draws fading copies behind each particle along its velocity: one copy per pixel of speed x time. Use it for rain and sparks. |
| **Streak max length (px)** | Upper limit on the number of copies, from 1 to 64. |
| **Streak tail alpha (0-255)** | Opacity of the last copy, as a fraction of the particle's alpha (255 keeps it fully opaque). Copies fade from the particle's alpha towards this value. |

### Invalid values

If a recipe value is out of range, the panel shows **Invalid emitter** with the limits, keeps your input and does not save or preview the invalid recipe. Fix the value, or click **Discard change**. The full list of limits is in [Particles](../api/particles.md#recipe-limits).

## Edits, undo and saving

A change is applied to the file when you release a drag, press <kbd>Enter</kbd> or move to another box. Each applied change is one undo step: use **Edit > Undo** (<kbd>Ctrl</kbd>+<kbd>Z</kbd>) and **Edit > Redo** (<kbd>Ctrl</kbd>+<kbd>Y</kbd> or <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Z</kbd>).

If the effect does not accept a value, a message says why, the view keeps showing the last valid effect and **Discard change** goes back to it. Saving, undo and **Show Text** wait until then.

Save with **Save**, **File > Save Effect** (<kbd>Ctrl</kbd>+<kbd>S</kbd>) or **File > Save All**. A tab with unsaved changes shows a dot.

## Place an effect in a 3D scene

Open **Scene tools...** above the 3D view and choose the effect under **Add effect...**, or add a `Vfx3D` component to an entity and choose its `asset`. It plays in the view. See [3D effects](../start/3d-particles.md) for its fields and for playing effects from code.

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

For the step-by-step version, see the tutorial [Make and place a particle effect](tutorials/particle-effect.md). For controlling effects from game code, see [Particles](../api/particles.md).
