---
title: 3D scenes
order: 130
group: Panels
summary: Create and navigate 3D scenes, place meshes, sprites, UI, cameras and lights, move objects with gizmos, set lighting and materials, and add physics components.
---

3D scenes open in **Scene Viewport**, the same panel as 2D scenes, and use the same **Entities** panel and inspector. The viewport renders with the SDK's own 3D renderer, so lighting, materials, vertex colours and billboards look as they do in the game. 3D authoring is available in the Windows desktop editor, not in the browser editor.

<!-- shot: editor/3d/viewport.png | the 3D Scene Viewport with the orientation gizmo and the Move gizmo on a selected object, Entities on the right; examples/amberwell-courtyard, its main scene -->

## Create and open a 3D scene

- Click **+** at the end of the viewport's tab row and choose **New 3D Scene**, or choose **File > New > 3D Scene...**. Enter a name and folder and click **Create**.
- Click a `.scene` file in **Project Files**. A scene that uses 3D components opens with the 3D renderer.

A new 3D scene contains one entity, `camera`, with `Transform3D` (6 metres along Z, looking back at the origin) and `Camera3D`. Distances in 3D scenes are in metres (world units). Y points up.

### Run a 3D scene

The game can only load 3D scenes when it is built as a 3D game. A project made with **File > New Project...** and **3D** already is: click **Run**.

To run 3D scenes from a 2D project, choose **File > 3D Game**, then click **Run**. The editor also offers this by itself when a scene gets its first 3D component. The next build adds the 3D library, which takes longer once. You do not need to edit `CMakeLists.txt` or delete the build folder. See [Turn 3D on or off](projects.md#turn-3d-on-or-off).

**Run** opens the startup scene. If yours is another one, choose it in **File > Startup Scene**.

The example projects with 3D scenes already build for 3D. Their own `CMakeLists.txt` decides that, so **3D Game** is grey there.

If you work without the editor, write `"scene3d": true` in `blit-project.json` yourself; see [The game target](../start/building.md#the-game-target). **Preview** does not build your game: it needs a [generic player](play-and-build.md#preview) built for 3D.

## Navigate the view

| Input | Action |
| --- | --- |
| Right drag, or <kbd>Alt</kbd>+left drag | Orbit around the view target. |
| Middle drag, or <kbd>Shift</kbd>+left drag | Pan. |
| Mouse wheel | Dolly in and out. |
| <kbd>F</kbd> (with the mouse over the view) | Frame the selection. Change the key in **Shortcuts > Frame Selection**. |

The pan key can be changed in **Shortcuts > Pan + left drag**. The editor's view camera is separate from the scene's saved `Camera3D`: moving around never changes the scene.

The **orientation gizmo** in the top right corner shows the X, Y and Z axes. Drag it to orbit. Click an axis end for a side, top, bottom, front or back view.

## Toolbar

![The 3D toolbar, with the gizmo modes Move, Rotate and Scale at the right end](../images/editor/3d/toolbar.png)

| Control | Action |
| --- | --- |
| **Frame Selection** | Frames the selected entity, or the whole scene when nothing is selected. |
| **Frame Scene** | Frames everything in the scene. |
| **Flat view** | Shows the scene without perspective (orthographic). Together with the corner axes it gives exact side, front and top views. Water is not drawn in it. |
| **Scene tools...** | Places new objects; see [Place objects](#place-objects). |
| **View options...** | View settings for this tab; see below. |
| **Move**, **Rotate**, **Scale** | The gizmo mode, at the right end of the toolbar. Keyboard: <kbd>W</kbd>, <kbd>E</kbd> and <kbd>R</kbd> with the mouse over the view. |

**View options...** contains:

| Option | Effect |
| --- | --- |
| **Grid** | A ground grid on the XZ plane. Its legend at the bottom of the view shows the spacing and height. The grid is an overlay and is not hidden by objects. |
| **Transform gizmo** | Shows the gizmo on the selected entity. |
| **Game frame guide (view only)** | Outlines the part of the view that the game screen shows at the current resolution. |
| **Screen UI** | Draws visible `ScreenUi` layouts inside the game frame, as the game draws them. The selected one is drawn even when it is hidden. |
| **Rooms and doors (view only)** | Wireframe `Zone3D` room boxes and `Portal3D` openings, coloured by what this view's camera submits. See [Rooms, doors and distance meshes](rooms-portals.md#watch-what-the-pass-can-see). |
| **Play particles (view only)** | Plays every `ParticleEmitter3D` in the view. Effects that play once, such as an explosion, start again and again. |
| **Collision shapes (view only)** | The colliders, characters and triggers of every entity, as the game uses them. The selected entity always shows its own. See [Set up collision](collision.md). |
| **Grid metres** | Grid spacing. |
| **Reload 3D assets** | Reads meshes, materials, textures and sprites from disk again. Unapplied inspector edits are kept. |

All the tick boxes start on. These options affect only the view and are not saved in the scene.

## Select and transform

Click an object to select it; click empty space to clear the selection. The selected entity is also selected in **Entities**, and a yellow circle marks its centre in the view.

With **Transform gizmo** on, drag the gizmo of the selected entity:

- **Move**: drag an arrow to move along that axis.
- **Rotate**: drag a ring to rotate around the entity's local axis.
- **Scale**: drag an axis box, or the centre box to scale all axes evenly.

Hold <kbd>Shift</kbd> while dragging to snap: Move to 0.25 metres, Rotate to 15 degrees and Scale to steps of 0.1. Press <kbd>Esc</kbd> during a drag to cancel it. A finished drag is one undo step.

Only entities defined in this scene can be moved. Entities from an included scene are read-only here.

## Place objects

**Scene tools...** adds entities where you are looking. Open a list, such as **Add mesh...**, and click a file: the entity appears in the scene, named after the file and selected. The same lists are in **Entities > Add entity...**.

Files are placed on the ground at the centre of the view. If the view does not look down at the ground, they are placed at the view target, the point you orbit around. If the new entity would be out of sight, the view frames it. One **Edit > Undo** removes it.

<!-- shot: editor/3d/scene-tools.png | the Scene tools popup with the add lists, camera, three lights, particle effect, room, door, Bake light... and Entity; examples/amberwell-courtyard, its main scene -->

| Tool | Creates |
| --- | --- |
| **Add shape...** | A cube, sphere, plane, cylinder or capsule; see [Build with shapes](#build-with-shapes). |
| **Add mesh...** | An entity with `Transform3D` and `MeshRenderer3D` for the chosen `.mesh.json`, standing on its lowest point. A floor that is modelled with its top at its origin stays at height 0, where characters stand. If the project has no meshes, the list offers **Import a model...**. |
| **Add sprite...** | An entity with a `Sprite3D` billboard for the chosen sprite. |
| **Add UI in the world...** | An entity with a `Ui3D` panel showing the chosen `.ui.json` layout in the world. If the project has no layouts, the list offers **Create a UI layout...**. |
| **Add full-screen UI...** | An entity with a `ScreenUi` component: a menu that covers the game screen. While it is open, the game is dimmed and paused. Turn off `visible` to open it from code, or set `menu_toggles` to open it with MENU. |
| **Add camera from view (make active)** | A saved camera matching the current view. It becomes the active camera, and the previous active camera is turned off. |
| **Add directional light from view** | A directional light shining in the view direction. |
| **Add point light at view target** | A point light. |
| **Add spot light from view** | A spot light that shines where you are looking. |
| **Add particle effect** | An entity with a `ParticleEmitter3D`; see [3D particles](../start/3d-particles.md). |
| **Add room (Zone3D) at view target** | An axis-aligned room box for whole-room culling; see [Rooms, doors and distance meshes](rooms-portals.md). |
| **Add door (Portal3D) at view target** | An opening between two rooms, whose two ends you name in the inspector. |
| **Bake light...** | A copy of the scene with its light painted into the textures; see [Bake light](#bake-light). |

The **Entity** dropdown at the bottom selects an entity by key.

You can also drag a `.mesh.json` file from **Project Files** onto the view to place it.

To make one object move with another, drag its row onto the other row in **Entities**. See [Parents](entities.md#parents-3d-scenes).

### Build with shapes

You can lay out a level before you have any models. Open **Scene tools... > Add shape...** and click a shape. It appears on the ground at the centre of the view.

| Shape | Size |
| --- | --- |
| **Cube** | 1 metre on each side. |
| **Sphere** | 1 metre across. |
| **Plane** | A flat square of 1 metre. It is seen from both sides. |
| **Cylinder** | 1 metre high and 1 metre across. |
| **Capsule** | 1 metre high and half a metre across. |

- Each shape stands on its origin, so `y` = 0 puts it on the ground. Scaling it keeps it there.
- A new 3D project already has a floor at height 0. A **Plane** at the same height is hidden in it: raise the plane, for example to `y` = 0.3, or delete the floor.
- **Add a Collider3D**, at the bottom of the list, is on at first. Characters and physics objects then stop at the shape. Turn it off for decoration.
- Set the colour with **Color** under `MeshRenderer3D`. A `texture` or a material works too.
- Scale a cube or a plane as you like, for example into a wall or a floor. Scale a sphere, cylinder or capsule by the same amount on every axis, because its collider cannot be stretched.

The first use of a shape writes a mesh file to `assets/shapes/`. Every entity with that shape shares it.

## The 3D inspector

Select an entity to edit it in the inspector under **Entities**. 3D components have their own controls at the top of their section. Every field is also listed under **Advanced / all fields**, with the same override and reset rules as 2D components; see [the inspector](entities.md#the-inspector).

An edit is applied as soon as you finish it: a number when you press <kbd>Enter</kbd> or leave the box, and a choice when you click it. The view updates at once. If the renderer rejects a value, the section shows the error and **Discard edits**. While a component is unfinished, or the view already shows an error, edits are kept so that you can finish the repair; the view's error lists what is **Unfinished**.

| Component | Controls |
| --- | --- |
| `Transform3D` | **Position XYZ (metres)**, **Scale XYZ** and **Rotation XYZ (degrees)**. The line above them says whether the position is in world space or local to a parent (`Parent3D`). The file stores the rotation as a quaternion. On a camera entity, **Align this saved camera to view** copies the current view into the camera's transform. |
| `Parent3D` | `parent`, the entity that carries this one. **Select parent** selects it. Choosing another parent keeps the object where it is in the world. See [Parents](entities.md#parents-3d-scenes). |
| `MeshRenderer3D` | **Mesh**, **Material override** (**Mesh materials** uses the mesh's own materials) and **Texture override** (an image drawn instead of the material's texture; **Material texture** keeps it), **Color**, a tint, and **Reflection** for [shiny metal](../start/3d-materials.md#shiny-metal) with its strength, tint and picture. The viewport shows each change at once. Under **Advanced / all fields**: `visible`, `cast_shadows`, `lighting`, `texture_mapping`, `double_sided`, `filter`, the tint `r`, `g`, `b`, `textured`, `texture`, `vertex_colors` and the `reflection` fields. **Held in front of camera** is for what the player carries in a first-person game: nothing in the world covers it. See [Hold something in first person](../start/3d-held-items.md). |
| `Camera3D` | `fov` (vertical, in degrees), `near_plane`, `far_plane` and `active`. The scene renders through its one active camera. `projection` chooses between perspective and a flat (orthographic) view, whose size is `view_height` in metres. |
| `Light3D` | `kind` (**Directional**, **Point** or **Spot**), colour `r`, `g`, `b`, `intensity`, `range` (point and spot lights), `angle` and `softness` (spot lights), `enabled`, ground shadows (`cast_shadows`, `shadow_plane_y`, `shadow_opacity`) and `ambient`, the scene's ambient fill level, read from the directional light. Directional and spot lights shine along the entity's -Z axis. Select a spot light to see its cone: the outer ring is its edge at full range, and the faint ring is the part with the full light. **Scene tools... > Add spot light from view** adds one that shines where you are looking. |
| `Motion3D` | Constant velocity (metres per second) and spin (degrees per second), applied while the game runs. |
| `Ragdoll3D` | **Drop**, **Hit** and **Stand up** buttons, and how the character falls. Needs an `Animator3D` on the same entity. See [Try a ragdoll](#try-a-ragdoll). |
| `Vfx3D` | Plays a 3D effect file (`.vfx3d.json`) at the entity. Turn the entity to aim it. `size` makes the whole effect larger; the scale of the entity and its parents does not. It plays in the view. See [3D effects](../start/3d-particles.md). |
| `ParticleEmitter3D` | The older component with five presets. **Make an effect file** turns it into a `Vfx3D` that you can change completely. |
| `Animator3D` | `skeleton` and `animations` files, and lists of the clips and bones in them for `clip`, `upper_clip` and `upper_bone`. The view shows the first pose; the row below it [plays the clips](#preview-animations). See [Animating a mesh](../start/3d-scenes.md#animating-a-mesh-animator3d). |
| `RoundShadow3D` | A soft shadow on the floor below the entity. The view shows it at once: move the entity over a step or a slope to check it. See [Round shadows](../start/3d-lighting.md#round-shadows). |
| `UvScroll3D` | `scroll_u` and `scroll_v` set the [texture scroll speeds](../start/3d-materials.md#scrolling-a-mesh-texture) of a `MeshRenderer3D` while the game runs. |
| `PostFx3D` | Exposure, tint, vignette and bloom for the [final 3D image](../start/3d-scenes.md#post-processing-the-3d-image). Attach to a camera or a scene root. |
| `Sky3D` | A [sky with a day cycle](../start/3d-scenes.md#sky-and-time-of-day): `time`, `day_seconds`, `clouds`, your own colours or a [painted picture](../start/3d-scenes.md#a-painted-sky), and [clouds](../start/3d-scenes.md#clouds). See [Sky](#sky). Attach to a camera or a root entity. |
| `Fog3D` | [Distance fog](../start/3d-scenes.md#distance-fog): `start`, `end` and a colour, or the sky's colour. Attach to a camera or a root entity. |
| `Weather3D` | Rain or snow around the camera: `kind`, `amount` and wind. Attach to a camera or a scene root. See [Rain, snow and lens flare](../start/3d-weather.md). |
| `LightBeam3D` | A shaft of light in the air. See [Light beams](#light-beams). |
| `Water3D` | A level water surface that mirrors the sky. See [Water](#water). |
| `AudioEmitter3D` | A project WAV, placed by `Transform3D`, with distance range, volume, loop, start and spatial options. See [Spatial sound](../start/3d-scenes.md#spatial-sound). |
| `AudioZone3D` | `occlusion_damp` for voices in a hidden room. Attach to the same entity as `Zone3D`. |
| `Sprite3D` | See [Billboards](#billboards-sprite3d-and-ui3d). |
| `Ui3D` | See [Billboards](#billboards-sprite3d-and-ui3d). |
| `Decal3D` | An image stuck to a surface: a scorch mark, a footprint, a hit spark. The standard field rows: `texture` (any project image), `width`/`height` (metres), `pivot_x`/`pivot_y`, `visible`, `lit`, tint `r`, `g`, `b`, `opacity`, `alpha_cutoff`, `blend` (**Cutout**/**Alpha**), `filter` and `depth_bias` (metres the quad floats in front of the surface it marks). The image's own alpha decides the shape. See [Decal3D](../start/3d-billboards.md#decal3d-sticking-a-picture-to-a-surface). |

Every 3D component, with a link to its fields and default values, is in [All 3D components](../start/3d-scenes.md#all-3d-components).

<!-- shot: editor/3d/inspector-mesh-renderer.png | the MeshRenderer3D section with Mesh, Material override, Texture override, Color and Reflection set to Gold with its strength and tint, and Advanced / all fields open below; examples/three-d-workshop, a mesh entity selected -->

## Preview animations

Select an entity with an `Animator3D`, and the view shows a row of controls below it. You can play its clips, look at the skeleton and judge a blend without starting the game.

<!-- shot: editor/3d/animation-preview.png | keeper selected, clip stride in the middle, Skeleton on with the upper body in orange, the two control rows below the view; examples/amberwell-courtyard, scenes/courtyard.scene -->

| Control | What it does |
| --- | --- |
| **Clip** | The clip to play. The list starts with the one saved in the scene, then the **Rest pose** and the other clips in the animations file. |
| **Play** / **Pause** | Plays the clip. |
| **<** and **>** | Pause and move by one frame, which is 1/30 second of game time. |
| **Loop** | Start again at the end, or stop there. It begins as the entity's `loop`. |
| **Speed** | Slows the preview down or speeds it up. 1 is the speed in the game, with the entity's own `speed` included. |
| Time slider | Drag it to any moment. The second number is the length of the clip. A clip with one pose has no length, so there is nothing to play. |
| **Change to** | Shows the change from **Clip** to another one. |
| **Upper body** | The clip for the upper body. It appears once `upper_bone` is set. |
| **Skeleton** | Draws the bones over the model. |

While a game runs, only **Skeleton** is left, for choosing where a ragdoll is [hit](#try-a-ragdoll). The bones then show the saved pose, not the one in the game.

These controls only change the view. The scene is not edited, and there is nothing to save or undo. The preview starts over when you select something else, reload the scene or its files, or start the game. To keep a clip, choose it in the `clip` field of the inspector.

**See a blend.** Set `fade_seconds` in the inspector, for example to 0.2, then choose a clip under **Change to**. The orange part of the slider is the change: drag through it slowly, or lower **Speed**. Use **after (s)** to start the change at another moment, such as with the other foot in front. The view blends with the same code as the game.

**See the skeleton.** Turn on **Skeleton** and point at a bone to read its name. Click a bone to light it up together with all bones below it. The upper body is orange. While you choose `upper_bone` in the inspector, the bone you point at in the list lights up in the view with everything that belongs to it, also when **Skeleton** is off.

If the rig is unfinished or a file is broken, the view shows what is wrong instead of the controls. If `enabled` is off, turn it on first.

## Try a ragdoll

`Ragdoll3D` lets a character with an `Animator3D` go limp. Its inspector shows **limp**, then the fields grouped under **Falling**, **Landing** and **Coming to rest**, each with its unit. Point at a name for an explanation. What the fields do in a game is described in [Letting a character go limp](../start/3d-scenes.md#letting-a-character-go-limp-ragdoll3d).

The view does not run the simulation, so the fall is tried in the running game:

1. Save, then choose **Run** or **Preview**.
2. Select the character and press **Drop**. It falls in the game window with the values shown in the inspector, saved or not.
3. Press **Hit** to push it over instead. The push goes the way the view looks, so turn the view to choose the side. Set its **Strength** with the slider.
4. Change a value and press **Drop** or **Hit** again. **Stand up** gives the character back to its clip.

**Hit** lands on the bone where the upper body starts, or near the middle of the body without one. To hit another place, turn on **Skeleton** below the view and click a bone. Use it to set `impulse_radius`: at 0 the whole body slides away, and a radius around the chest topples it. **Drop** has no push, so `impulse_radius` makes no difference there. In your game the hit comes from code; use the strength you found as the length of its `impulse`.

The buttons change only the running game: the scene is not edited, and nothing is saved, the strength included. While they are greyed out, the line under them says what is missing. A game that you built with an older SDK does not know **Hit**: build it again.

## Light beams

`LightBeam3D` shows light in dusty air: under a ceiling lamp, through a hole in a roof or around something important.

1. Choose **Entities > Add entity...**, enter a key such as `beam` and click **Create**.
2. In the inspector, choose **Add Component > LightBeam3D**. If the section says that it needs a `Transform3D`, click **Add Transform3D**.
3. Move the entity to the lamp. The beam starts there and shines down. Use the **Rotate** gizmo to aim it.
4. Set `length` so that it ends at the floor, and `start_width` and `end_width` to the width at the lamp and at the far end. `r`, `g`, `b` and `strength` set its colour and brightness.

| Field | Default | What it does |
| --- | --- | --- |
| `visible` | true | Draws the beam. |
| `length` | 3 | Length in metres. |
| `start_width` | 0.3 | Width at the lamp, in metres. |
| `end_width` | 1 | Width at the far end, in metres. |
| `r`, `g`, `b` | 255, 244, 214 | Colour, 0 to 255 per channel. |
| `strength` | 0.5 | Brightness, from 0 to 1. |
| `forward` | false | Off: the beam follows the entity down, along its -Y axis. On: it follows -Z, like a spot light. |

**A beam does not light anything.** The floor under it stays as dark as before. To light the floor as well, make one lamp of both:

1. Add a `Light3D` to the beam's entity and set `kind` to **Spot**.
2. Turn on the beam's `forward`. Both now shine along the entity's -Z axis, and the **Rotate** gizmo aims them together.
3. Give them the same colour. Set the light's `range` a little longer than the beam's `length`, because the light fades to nothing at its end.

For a pool as wide as the beam, compare `end_width` with `length`: with an `angle` of 40, `end_width` is about 0.7 times `length`; with 60, about 1.2 times. A `forward` beam that hangs from a ceiling needs the entity turned down, with `rotation_x` at -0.7071 and `rotation_w` at 0.7071.

- The beam always turns its broad side to the camera. It fades out when the camera comes close to it or looks along it, so a beam straight above the camera cannot be seen.
- Walls and objects in front hide it. Where it passes through an object, you can see the edge, so let it end at the floor or just above it.
- It gets weaker in `Fog3D`, and it disappears with its room when it is in a `Zone3D`.
- It costs as much as an `Alpha` sprite of the same size, so a beam that fills the screen is expensive. Each beam uses one of the scene's draws and one texture.

Code can change every field while the game runs, for example `visible` when a lamp goes out.

## Sky

![The Sky3D inspector in three states: the preset Sunset, a picture with clouds over it, and clouds with a shape of your own](../images/editor/3d/inspector-sky.png)

`Sky3D` shows only what has an effect at the moment:

- **Preset** sets the time, colours and clouds in one step: **Clear Day**, **Sunset**, **Starry Night**, **Storm** or **Alien Teal**. It is a starting point, not a mode. Once you change a value it reads **Custom**. The sunset direction, the day length and the light stay as they are. A preset uses the built-in background, so it switches a picture off; **Undo** brings it back. **Storm** brings no rain: add a `Weather3D` for that.
- **Background** is **Built-in**, with the time and your colours, or **Picture**, with [your own painted sky](../start/3d-scenes.md#a-painted-sky).
- **Clouds** are **None**, **Built-in** or **My shape**, with [an image of yours](../start/3d-scenes.md#your-own-cloud-shape). Over a picture they are off until you switch them on.
- **Light** decides whether the sun lights the scene, and how strong the lens flare is. With a picture, the time and the sunset direction are here too, because they still place the sun.

Switching a choice back and forth loses nothing while the editor is open: it remembers the image and the amount you had. **Advanced / all fields** lists every field by its name in code, with a button to reset it.

## Water

`Water3D` is a flat, level surface for a pool, a fountain or a lake.

1. Choose **Entities > Add entity...**, enter a key such as `pond` and click **Create**.
2. In the inspector, choose **Add Component > Water3D**. If the section says that it needs a `Transform3D`, click **Add Transform3D**.
3. Move the entity to the height of the water. Put it a little below the rim of a basin, and make the water slightly wider than the opening so that no gap shows.
4. Set `size_x` and `size_z`. Turn on `round` for a round pool.

| Field | Default | What it does |
| --- | --- | --- |
| `visible` | true | Draws the water. |
| `round` | false | A round surface instead of a rectangle. |
| `size_x`, `size_z` | 4 | Size in metres. |
| `r`, `g`, `b` | 54, 130, 163 | The colour of the water. |
| `clarity` | 0.3 | How much you see through it, from 0 to 1. |
| `reflection` | 0.6 | How much it mirrors the sky, from 0 to 1. |
| `ripples` | 0.5 | How rough it is, from 0 to 1. |
| `speed` | 1 | How fast the ripples move, from 0 to 4. The editor view shows them still; choose **Run** or **Preview** to see them move. |

**Water mirrors the sky and the sun, not objects.** A column or a character next to the pool does not appear in it. Add a `Sky3D` to give it something to mirror; without one, it mirrors the fog colour or the background colour.

- A scene can have four `Water3D`. Water is always level. You can turn it about the Y axis, but tilting the entity does nothing.
- It can only be seen from above. From below the surface it is invisible.
- Water has no physics. Add a `BuoyancyZone3D` for things that float.

To select a beam or water, click it in the view. **Frame Selection** moves the view to it.

## Lighting

Each `MeshRenderer3D` chooses how its faces are lit with the `lighting` dropdown. It is under **Advanced / all fields** in the component's inspector section.

<!-- shot: editor/3d/lighting-dropdown.png | the lighting dropdown of a MeshRenderer3D open with Unlit, Flat and Gouraud, under Advanced / all fields; examples/three-d-workshop, a mesh entity selected -->

| Mode | Look |
| --- | --- |
| **Unlit** | Material colour, texture and vertex colours only, with no light. |
| **Flat** | One light value per face. Faces look faceted. |
| **Gouraud** | Light computed per vertex and blended across each face. The default, and the smoothest. |

The change applies live: pick a mode and the viewport redraws with it, with no reload. Add lights with **Scene tools...** or by adding a `Light3D` component. The tutorial [Import a model and set its lighting](tutorials/import-model.md) tries each mode on a vertex-coloured model.

`Sprite3D` and `Ui3D` are unlit by default. Tick their `lit` box to apply scene lighting.

### Bake light

Runtime lighting is worked out once per face or per corner, so a lamp over a large floor tile looks flat. **Scene tools... > Bake light...** paints the light into the textures of meshes that never move. The lamp then shows a smooth pool of light and the meshes draw faster.

1. Save the scene, then open **Scene tools... > Bake light...**.
2. Tick the **Meshes** to bake, or use **All** and **None**. Every mesh that can be baked starts ticked; the others say why they cannot be, for example because they move.
3. Under **Lights to bake**, untick any light that the game switches or moves from code. Lights with a moving component are left out already. Spot lights are not in the list: they always stay live.
4. Check **Texture memory**, which follows your choices. Lower **Detail** to use less, or click **Use detail** when the window suggests a value that fits. The bake is refused when it needs more than **Memory limit (KiB)**.
5. Leave **Shadows between baked meshes** on if baked walls should cast shadows. Baking then takes longer.
6. Click **Bake**, then **Open baked scene**.

<!-- shot: editor/3d/bake-light.png | the Bake Light window with its mesh list, Lights to bake, Detail, Memory limit (KiB), and a Texture memory line; examples/amberwell-courtyard, its main scene, saved -->

The bake writes `NAME_baked.scene` beside the scene and its files in `assets/baked/`. The original scene is not changed: keep editing that one and bake again after you move a light or a wall. Load the baked scene in the game.

Baking needs Python with the SDK's tools installed (`python -m pip install -e tools/blit-tools` in the SDK folder). Choose another Python or SDK folder under **Python tools**. In a scene with a `Sky3D`, the bake uses the sun and the ambient light that the sky makes at its `time`. If `day_seconds` lets the clock run, the baked light stays at that one time of day.

What baking can and cannot do is in [Bake light into textures](../start/3d-lighting.md#bake-light-into-textures).

## Materials

A material (`.material.json`) has a diffuse colour and an optional texture. Model import creates materials for you; you can also create one with **File > New > Material...**.

Open a `.material.json` from **Project Files** to edit it in **Documents**:

- **Diffuse RGB**: the base colour. Click the swatch to pick it.
- **Texture**: a PNG or JPEG with power-of-two sizes up to 2048 pixels, or **Untextured**. Textures are converted to RGB565; PNG alpha cuts holes without treating black as a key.
- **Reflection**: makes it shiny, with a built-in metal, the scene's sky or your own picture. **Reflection strength** and **Reflection tint** appear once it is on. See [Shiny metal](../start/3d-materials.md#shiny-metal).
- Each choice is one undo step. Save the file to see it in the 3D views. **Show Text** shows the JSON.

The material colour multiplies the texture. To use a different material on one object, set **Material override** on its `MeshRenderer3D`; to tint it, show it untextured, swap its texture or turn its vertex colours off, use the `r`, `g`, `b`, `textured`, **Texture override** and `vertex_colors` fields. A running game can change all of those on any frame; only the mesh and material files need a reload. See [Changing materials at runtime](../start/3d-materials.md#changing-materials-at-runtime). Texture formats, filters and mapping are explained in [Materials, textures and vertex colours](../start/3d-materials.md).

## Vertex colours

Meshes can carry a colour per vertex. Imported models keep their vertex colours (see [Vertex colours on import](meshes-import.md#vertex-colours)). Vertex colours multiply the material colour, so a white material shows them unchanged. With **Gouraud** lighting the colours blend smoothly across each face. With **Flat** and **Unlit**, each face takes the average colour of its three corners, so a gradient becomes a pattern of solid faces.

## Billboards: Sprite3D and Ui3D

A billboard is a flat picture in the 3D world.

- `Sprite3D` shows an animated sprite. Choose the **Sprite asset** and a **Clip** (**First clip** uses the first one).
- `Ui3D` shows a `.ui.json` layout on a surface in the world, such as a sign or a terminal. The game handles its button actions.

Both have these controls:

| Control | Meaning |
| --- | --- |
| **Size (metres)** | Width and height in the world. |
| **Pivot XY** | The point placed at the entity's position, as a fraction of the size. 0.5, 0 is the bottom centre. |
| **Facing** | **Fixed** (follows the entity's rotation), **Upright billboard** (turns around Y to face the camera) or **Camera billboard** (always faces the camera). |
| **Transparency** | **Cutout** (pixels below **Alpha cutoff** are discarded) or **Alpha blend**. |
| **Opacity** | 0 to 255. |
| **Visible**, **Lit** | Draw at all; apply scene lighting. |

## Physics components

Add physics with **Add Component** in the inspector. [Set up collision](collision.md) explains which component to use when, and how to fit and drag its shape in the view. These components use the standard field rows:

| Component | Purpose |
| --- | --- |
| `RigidBody3D` | Makes the entity a physics body. It needs a `Collider3D`. `mode` is **Static**, **Dynamic** or **Kinematic**; also mass, friction, restitution, damping, gravity scale, `can_sleep`, `trigger` and `enabled`. |
| `Collider3D` | The body's shape: **Box**, **Sphere**, **Capsule**, **Cylinder** or **Convex** (a `.mesh.json` with 4 to 32 vertices in `convex_mesh`), with size and offset. |
| `Velocity3D` | Starting linear (metres per second) and angular (radians per second) velocity. |
| `Joint3D` | Joins bodies `a` and `b` with a **Distance** or **Point** constraint. |
| `Rope3D` | A rope between two points, with segments, fixed ends and floor settings. |
| `BuoyancyZone3D` | A box of water that makes bodies float. |
| `CharacterController3D` | The shape and rules of a walking character: `radius`, `height`, `step_height`, `max_slope_deg`, `gravity`, `collision_mask`, `snap_to_ground`. It needs no `RigidBody3D`; the game moves it with one SDK call. |
| `TriggerVolume3D` | A box that reports what enters and leaves it: `half_x`/`half_y`/`half_z` and `collision_mask`. No physics response. |
| `CameraRig3D` | Holds the scene's camera on a character: `mode` (**First Person** or **Third Person Orbit**), `target`, `yaw`/`pitch`, pitch limits, `eye_height`, `orbit_distance`, `smoothing`, `collide_walls`. |

The `category` and `mask` fields of `Collider3D`, and the `collision_mask` of `CharacterController3D`, `TriggerVolume3D`, `Ragdoll3D` and `RoundShadow3D`, use the same named-category picker and checkbox list as `BoxCollider2D`: see [Collision categories](entities.md#collision-categories). These queries and the solver share one category vocabulary across 2D and 3D. `CameraRig3D` `target` uses the entity picker and lists the entities in the scene.

The editor view shows the starting state and does not run the simulation. Use **Preview** or **Run** to watch bodies fall and collide; see [Play, preview and build](play-and-build.md). Every field, its default and the limits are in [3D physics](../start/3d-physics.md). The `examples/three-d-physics-workshop` project shows the components at work.

## Rooms, doors and distance meshes

`Zone3D`, `Portal3D`, `ZoneMember3D` and `Lod3D` also use the standard field rows, with two differences: the entity pickers for `Portal3D` `zone_a`/`zone_b` and `ZoneMember3D` `zone` list only entities that have a `Zone3D`, and `Lod3D` `mesh_1`/`mesh_2` list the project's meshes. **View options... > Rooms and doors (view only)** draws the room boxes and doorways the renderer tested, coloured by what this view submits. See [Rooms, doors and distance meshes](rooms-portals.md).

## Viewport resolution

The view renders at the project's 3D resolution (**File > Project Rendering > 3D Resolution**). To render the editor's 3D views at another size for this session only, use **View > Viewport resolution**. See [Viewport resolution](projects.md#viewport-resolution).

<!-- shot: editor/3d/viewport-resolution-menu.png | the View menu with the Viewport resolution submenu open; examples/amberwell-courtyard, a 3D scene open -->

## Save and undo

Scene edits, including gizmo drags and placements, are undoable with **Edit > Undo** (<kbd>Ctrl</kbd>+<kbd>Z</kbd>). Save with **File > Save Scene** (<kbd>Ctrl</kbd>+<kbd>S</kbd>) or **File > Save All**. The view shows **Scene saved.** for a few seconds after saving.
