---
title: 3D scenes in code
nav_title: 3D scenes
order: 100
group: 3D games
summary: Set up a saved 3D scene, find every 3D component, and read and change components from game code. Cameras, meshes, rooms, characters, ragdolls, triggers, sky, fog and sound.
---

A 3D game made with the editor saves its world as a `.scene` file of entities and components, like a 2D game. [[sdk::GameScene3D]] loads the 3D components, prepares the meshes, materials and sprites they name, and draws them with the SDK's software renderer. This page covers the setup and has a list of [all 3D components](#all-3d-components), with a link to the description of each.

The pages in this group:

| Page | Covers |
| --- | --- |
| 3D scenes in code (this page) | Setup, coordinates, all components, cameras, meshes, rooms, animation, ragdolls, walking characters, triggers, sky, fog, sound, and what can change while the game runs |
| [Materials, textures and vertex colours](3d-materials.md) | Material files, texture formats and limits, filters, texture mapping, vertex colours, and changing materials at runtime |
| [Sprites, billboards and world UI](3d-billboards.md) | `Sprite3D`, `Ui3D`, `Decal3D`, cutout and alpha, facing, animation, sorting, and 2D UI over or inside the 3D world |
| [3D effects](3d-particles.md) | `Vfx3D`: fire, explosions, magic circles, launch pads and your own effects, from the editor and from code |
| [3D physics](3d-physics.md) | Falling and colliding objects, joints, ropes and floating: `RigidBody3D`, `Collider3D`, `Velocity3D`, `Joint3D`, `Rope3D`, `BuoyancyZone3D` |
| [Lighting and shadows](3d-lighting.md) | Gouraud, Flat and Unlit, spot lights, baked light, ground shadows and round shadows |
| [Rain, snow and lens flare](3d-weather.md) | `Weather3D`, the `lens_flare` of `Sky3D`, dry rooms, and what they cost |
| [3D performance and pitfalls](3d-performance.md) | Measured costs on handheld hardware, settings that matter, and common mistakes |
| [3D animation assets](3d-animation-assets.md) | The skeleton and clip files that `Animator3D` reads |
| [3D reprojection](3d-reprojection.md) | Holding a steady frame rate by warping the last rendered frame |

The renderer itself, for games that draw without saved scenes, is described in [3D renderer](../api/three_d.md). Model import is in [Meshes and model import](../editor/meshes-import.md), and the editor's 3D tools in [3D scenes](../editor/three-d.md).

## Setting up

Create the [[sdk::GameScene3D]] in `init()` before `game.open()`, switch the screen to the 3D render size, and draw with `render_or_report`. `game.update(time)` advances the 3D scene for you.

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"
#include <memory>

sdk::GameScene game;
std::unique_ptr<sdk::GameScene3D> game3d;
bool screen3d_ready = false;

void init() {
  game3d = std::make_unique<sdk::GameScene3D>(game);
  screen3d_ready = sdk::set_screen_mode_3d();
  game.open(nullptr, std::string_view());
}

void update(uint32_t time) {
  game.update(time);
}

void render(uint32_t time) {
  if(screen3d_ready) {
    game3d->render_or_report(blit::screen, blit::Point(8, 8));
  }
  game.draw_ui();
}
```

A project made with **File > New Project...** and **3D** is set up like this already. To turn a 2D project into a 3D one, choose **File > 3D Game** in the editor. [Mix 2D and 3D scenes](mixed-scenes.md) shows a 3D game with a 2D minigame.

A new 3D project is already set up this way. In a project with its own CMake, `blit_scene_game(game THREE_D SOURCES game.cpp)` links the 3D library and the scene adapter. The render size (160x120, 320x240, 480x272 or 640x480) is fixed when the game is built; see [Render size](../api/three_d.md#render-size).

### Budgets

A `GameScene3D` made as above uses the default [[sdk::Scene3DConfig]]: 512 meshes, 128 textures, 1024 instances, a 16 MiB resource budget, 256 objects per scene and 512 draws per scene. A scene that needs more, or a device that should use less, passes its own renderer session:

Size these for memory and for hard limits, not for speed. Measured on a Miyoo Mini Plus at 1 GHz, extra instance slots the renderer never uses cost about 0.03 microseconds each per frame - growing capacity from 125 to 4,096 slots with one visible object cost **+1.0%** renderer CPU. What is actually expensive is the number of objects *drawn*, which is a different number: see [3D performance](3d-performance.md).

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"
#include <memory>

sdk::GameScene game;
std::unique_ptr<sdk::GameScene3D> game3d;

std::shared_ptr<sdk::Scene3DSession> make_session() {
  sdk::Scene3DConfig config;
  config.renderer.max_textures = 256;
  config.renderer.resource_budget_bytes = 8 * 1024 * 1024;
  config.max_objects = 400;
  config.max_draws = 600;
  sdk::Scene3D owner(config);
  return owner.session();
}

void create_3d() {
  game3d = std::make_unique<sdk::GameScene3D>(game, make_session());
}
```

`max_draws` counts every mesh primitive, rope segment and billboard the scene submits. A mesh with four materials is four draws, and a `Lod3D` with two named levels is three draws for one entity - the extra instances exist so a distance swap costs nothing while the game runs. When a scene goes over a budget it fails to load with a message naming the budget. A rope's worth of draws is the least obvious of these: `Rope3D` submits one instance per segment, so a rope at the default 16 segments costs 16 draws and about **130 microseconds** of rendering per segment at 1 GHz - more than a whole culled mesh draw is worth ([3D performance and pitfalls](3d-performance.md#rope-segments)).

## Coordinates and units

3D space is right-handed with Y up, and one unit is one metre. Cameras look along their local -Z axis with +Y up. Rotations are stored as quaternions (`rotation_x`, `rotation_y`, `rotation_z`, `rotation_w`); the editor shows them as degrees but saves the quaternion. The renderer normalises a quaternion when it uses it, so you can write any finite, non-zero one.

Keep large levels near the origin, and keep each mesh's own vertices near *their* centre. Vertex positions are stored relative to a per-mesh scale: when a mesh is created, its largest absolute coordinate sets the scale, and all of its positions are quantised against it. The further a mesh's vertices sit from the origin, the coarser they become - a mesh reaching 900 units quantises to about 0.03 units, which is enough to move a silhouette. Measured on a Miyoo Mini Plus at 1 GHz, changing only how one level is split into meshes changed 0.21-0.22% of screen pixels, and every changed pixel was a hard edge rather than a shading shift. So splitting a level for culling is not visually neutral, and one large mesh is coarser than several centred ones. The fix for both is to build or import each mesh around its own centre and place it with `Transform3D`, which is also what a `Parent3D` hierarchy gives you for free.

## All 3D components

Every field can be set in the editor inspector and read or written from code through `game.world`. The physics components, `CharacterController3D` and `TriggerVolume3D` are in `physics_3d_components.hpp`, the others in `three_d_components.hpp`. The "Needs" column names what must be on the same entity.

| Component | What it does | Needs |
| --- | --- | --- |
| [Transform3D](#transform3d) | Position, rotation and scale | |
| [Parent3D](#parent3d) | Moves the entity with another one | `Transform3D` |
| [Motion3D](#motion3d) | Constant movement and spin | `Transform3D` |
| **See** | | |
| [Camera3D](#camera3d) | The view | `Transform3D` |
| [CameraRig3D](#camerarig3d) | Holds the camera on a character | `Camera3D` |
| [MeshRenderer3D](#meshrenderer3d) | Draws a model | `Transform3D` |
| [Lod3D](#lod3d) | Cheaper models at a distance | `MeshRenderer3D` |
| [UvScroll3D](3d-materials.md#scrolling-a-mesh-texture) | Scrolls the texture, for water and conveyor belts | `MeshRenderer3D` |
| [Sprite3D](3d-billboards.md#sprite3d) | An animated sprite in the world | `Transform3D` |
| [Ui3D](3d-billboards.md#ui3d-ui-panels-in-the-world) | A UI layout on a surface | `Transform3D` |
| [Decal3D](3d-billboards.md#decal3d-sticking-a-picture-to-a-surface) | A picture stuck to a wall or floor | `Transform3D` |
| [ParticleEmitter3D](3d-particles.md) | Fire, smoke, sparks, steam, explosions | `Transform3D` |
| **Light and weather** | | |
| [Light3D](#light3d) | A directional, point or spot light | `Transform3D` |
| [RoundShadow3D](3d-lighting.md#round-shadows) | A soft shadow under an object | `Transform3D` |
| [LightBeam3D](../editor/three-d.md#light-beams) | A shaft of light in the air | `Transform3D` |
| [Water3D](../editor/three-d.md#water) | Level water that mirrors the sky | `Transform3D` |
| [Sky3D](#sky-and-time-of-day) | Sky, sun and time of day | |
| [Fog3D](#distance-fog) | Hides what is far away | |
| [Weather3D](3d-weather.md) | Rain or snow | |
| [PostFx3D](#post-processing-the-3d-image) | Brightness, tint, vignette, glow | |
| **Rooms** | | |
| [Zone3D](#zone3d-portal3d-zonemember3d) | A room that is skipped when it cannot be seen | `Transform3D` |
| [Portal3D](#zone3d-portal3d-zonemember3d) | A doorway between two rooms | `Transform3D` |
| [ZoneMember3D](#zone3d-portal3d-zonemember3d) | Puts an entity in a room | |
| **Characters and events** | | |
| [Animator3D](#animating-a-mesh-animator3d) | Plays skeletal animation | `MeshRenderer3D` |
| [Ragdoll3D](#letting-a-character-go-limp-ragdoll3d) | Lets a character fall limp | `Animator3D` |
| [CharacterController3D](#charactercontroller3d) | Walking, steps, slopes and jumps | `Transform3D` |
| [TriggerVolume3D](#triggervolume3d) | Reports what enters and leaves a box | `Transform3D` |
| **Physics** | | |
| [Collider3D](3d-physics.md#collider3d) | The shape that others hit | `Transform3D` |
| [RigidBody3D](3d-physics.md#rigidbody3d) | Falls and is pushed | `Collider3D` |
| [Velocity3D](3d-physics.md#velocity3d) | The speed of a body | `RigidBody3D` |
| [Joint3D](3d-physics.md#joint3d) | Ties two bodies together | |
| [Rope3D](3d-physics.md#rope3d) | A hanging rope | |
| [BuoyancyZone3D](3d-physics.md#buoyancyzone3d) | Water that things float in | |
| **Sound** | | |
| [AudioEmitter3D](#spatial-sound) | A sound with a place | `Transform3D` |
| [AudioZone3D](#spatial-sound) | Muffles the sound of a hidden room | `Zone3D` |

`ScreenUi` and `Door`, and your own components, work in 3D scenes too; see [World and scenes](../api/world.md). `Sky3D`, `Fog3D`, `Weather3D` and `PostFx3D` belong on the camera or on an entity without a parent.

### Transform3D

| Field | Default | Meaning |
| --- | --- | --- |
| `x`, `y`, `z` | 0 | Position in metres. Within +/-1000000. |
| `rotation_x`, `rotation_y`, `rotation_z`, `rotation_w` | 0, 0, 0, 1 | Rotation quaternion. Finite and not all zero. |
| `scale_x`, `scale_y`, `scale_z` | 1 | Scale on each local axis. Positive. |

Meshes, cameras, lights, `Motion3D`, sprites, UI panels, colliders, rigid bodies and children of a `Parent3D` all need a `Transform3D` on the same entity; a scene without one fails to load and names the entity. A value the renderer cannot use (zero scale, a zero quaternion, an infinite position) makes the frame fail with the reason on screen.

This turns an entity around Y from code, using the fixed 10 ms update:

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"
#include <cmath>

void face_angle(sdk::GameScene &game, const char *name, float radians) {
  sdk::Transform3D *pose = game.world.get<sdk::Transform3D>(game.world.find(name));
  if(pose == nullptr) {
    return;
  }
  pose->rotation_x = 0;
  pose->rotation_y = std::sin(radians * 0.5f);
  pose->rotation_z = 0;
  pose->rotation_w = std::cos(radians * 0.5f);
}
```

### Parent3D

`Parent3D` has one field, `parent`: another entity with a `Transform3D`. The child's `Transform3D` is then local to the parent's, and moving the parent moves the child. Rotation, non-uniform scale and the shear they produce are all kept. In a `.scene` file it is written `Parent3D parent=@door_frame`. Cycles, dead parents and parents without a `Transform3D` make the frame fail. [[sdk::Scene3D::world_transform]] returns an object's resolved world matrix.

### Camera3D

| Field | Default | Meaning |
| --- | --- | --- |
| `fov` | 60 | Vertical field of view in degrees, 1 to 179. |
| `near_plane` | 0.1 | Near clip distance in metres, at least 0.001. |
| `far_plane` | 100 | Far clip distance, at least `near_plane` + 0.1. |
| `active` | true | The scene renders through its one active camera. |
| `projection` | Perspective | `Flat` is an orthographic view: everything keeps its size whatever its distance. |
| `view_height` | 10 | Metres between the top and bottom of the picture of a `Flat` camera. |
| `pixel_snap` | true | Moves a `Flat` camera in whole pixels, so that still things do not shimmer. |

The camera looks along -Z of its entity's world pose. Exactly one camera may be active: a scene that loads with two fails, and switching a second one on at runtime makes the frame fail with `InvalidCamera` until one is switched off. To cut between cameras, turn the old one off and the new one on in the same update.

[Make a 2.5D game](3d-flat-camera.md) shows how to use a `Flat` camera. With one:

- Moving the camera back changes nothing but what lies between `near_plane` and `far_plane`. Put it where nothing is cut off.
- `fov` only sets how much of the sky shows.
- A `Lod3D` uses one level for everything, the one it would use at 0.87 times `view_height` metres.
- Rooms are hidden only while they are outside the view. Closed doors hide nothing.
- A `CameraRig3D` in third person keeps its full distance and is not pulled in by walls.
- Water is not drawn yet.

`pixel_snap` keeps the character steady that a `CameraRig3D` follows, or the object that carries the camera with `Parent3D`. If your own code moves the camera after a character, that character can shake by up to a pixel. Use `CameraRig3D` then, or switch `pixel_snap` off.

Keep `near_plane` as large as the scene allows. Depth precision is spread between the near and far planes, so a very small near plane makes distant faces fight.

### CameraRig3D

A game that drives its own camera writes the same four things every frame: a yaw and pitch turned into a quaternion, an eye position relative to the character, an ease, and a check for whether the level is in the way. `CameraRig3D` does that part, so the game only reads input into two numbers. It sits on the entity that already has the scene's active `Camera3D` and names the character the view follows.

| Field | Default | Meaning |
| --- | --- | --- |
| `mode` | `FirstPerson` | `FirstPerson` puts the eye at the followed entity's feet plus `eye_height`. `ThirdPersonOrbit` puts it `orbit_distance` behind that point, looking back at it. |
| `target` | empty | The character to follow; it needs a `Transform3D`. In `FirstPerson`, empty means the level has already pinned the camera to the player (usually with `Parent3D`) and the rig only aims it. |
| `yaw`, `pitch` | 0 | Look angles in degrees. Write controller or mouse input straight into these. |
| `min_pitch`, `max_pitch` | -80, 80 | The window `pitch` is held inside, -90 to 90. This is what stops a third-person view from rolling through the floor. |
| `eye_height` | 1.4 | Eye height above the character's feet, in metres. |
| `orbit_distance` | 3.5 | Pivot distance in `ThirdPersonOrbit`, in metres. |
| `smoothing` | 12 | How fast the eye reaches where the rig asks, in 1/s. 0 snaps, which is what a first-person view usually wants: lag between the player's aim and what they see feels wrong. |
| `collide_walls` | true | Pull the eye in to the nearest wall instead of drawing the level across the player. |
| `enabled` | true | Off leaves the camera exactly where the author put it, which is how a level holds a fixed shot without deleting the component. |

The rig writes the camera's `Transform3D` on the fixed 10 ms update, the same way `Motion3D` writes poses, so the next frame draws through the new view and nothing else in the game has to know the camera moved. It runs after `Motion3D` and after the solver, so a character driven by either is followed in the pose that step settled on. Yaw is measured about the world up axis; pitch turns about the camera's own, so the horizon stays level while you turn. `pitch` is clamped to the rig's own window before it becomes a rotation, which is why a game can add raw mouse deltas to it without watching for a flip.

`collide_walls` is a swept sphere from the point the camera looks at, back along the view, against the level's colliders: the eye is held a short distance clear of whatever it hits, so a corridor wall stops the pivot rather than filling the screen. Because it is a query, a wall has to carry a `Collider3D` to be felt by the camera - the same rule as every other query in this page. The followed character and the camera's own entity are skipped, so the orbit never snags on the thing it is orbiting. `stats().trigger_events` and `stats().colliders` are the numbers to watch with it; the pull-in costs at most one swept sphere per rig per step.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// Turn the view with an analog stick, leaving placement to the rig.
void aim_view(sdk::GameScene &game, float stick_x, float stick_y) {
  sdk::CameraRig3D *view = game.world.get<sdk::CameraRig3D>(game.world.find("camera"));
  if(view == nullptr) {
    return;
  }
  view->yaw += stick_x * 2.0f;
  view->pitch += stick_y * 1.5f;
}
```

A rig with no `Camera3D` on the same entity has no view to hold, and a `target` with no `Transform3D` has no place to stand; both fail the frame with the reason on screen. Handing the view to another character at runtime is allowed and re-seeds the ease, so the eye starts from the new focus instead of swinging across the level from the old one.

### Light3D

| Field | Default | Meaning |
| --- | --- | --- |
| `kind` | `Directional` | `Directional` shines along -Z of the entity's pose; `Point` radiates from its position; `Spot` is a cone along -Z, see [Spot lights](3d-lighting.md#spot-lights). |
| `r`, `g`, `b` | 255 | Colour, 0 to 255 per channel. |
| `intensity` | 1 | Brightness, 0 to 1000. |
| `range` | 10 | A point or spot light's reach in metres. |
| `enabled` | true | Contribute light at all. |
| `cast_shadows` | false | A directional light casts ground shadows; see [Lighting and shadows](3d-lighting.md#ground-shadows). |
| `shadow_plane_y`, `shadow_opacity` | 0, 0.3 | Height of the floor that receives shadows, and shadow opacity from 0 to 1. Use the floor's exact height: even 2 cm above it, rows of the shadow go missing when the camera is low. |
| `ambient` | 0.65 | Ambient fill level for the whole scene, 0 to 2, read from the enabled directional light; see [Ambient light](3d-lighting.md#ambient-light). |
| `angle` | 40 | Width of a spot light's cone in degrees, 1 to 160. |
| `softness` | 0.5 | How much of a spot light's pool fades toward its edge, 0 to 1. |

A scene may have at most one enabled directional light. Author as many point lights as the level needs: the scene picks the four that reach the renderer each frame, strongest first, and a lamp in a room the player cannot see is not a candidate ([Lighting and shadows](3d-lighting.md#lights)). Spot lights are chosen the same way and have four places of their own. A disabled light never competes, so a game that wants to choose the four itself can still switch them on and off.

### Motion3D

Constant movement applied on the fixed 10 ms update. Use it for spinning pickups, conveyor objects and simple doors.

| Field | Default | Meaning |
| --- | --- | --- |
| `velocity_x`, `velocity_y`, `velocity_z` | 0 | Speed in metres per second. |
| `angular_x`, `angular_y`, `angular_z` | 0 | Spin in degrees per second around the entity's own axes. |
| `enabled` | true | Move at all. |

An entity with a `Collider3D` needs a kinematic [RigidBody3D](3d-physics.md#rigidbody3d) to use `Motion3D`.

### MeshRenderer3D

| Field | Default | Meaning | Changes while running |
| --- | --- | --- | --- |
| `mesh` | empty | Project-relative `.mesh.json`. | Needs a reload |
| `material` | empty | Project-relative `.material.json` used for every primitive of the mesh. Empty uses each primitive's own material. | Needs a reload |
| `visible` | true | Draw at all. An invisible mesh is not sent to the rasterizer. | Next frame |
| `cast_shadows` | false | Cast a ground shadow from the directional light. | Next frame |
| `lighting` | `Gouraud` | `Gouraud`, `Flat` or `Unlit`; see [Lighting and shadows](3d-lighting.md). | Next frame |
| `texture_mapping` | `Perspective` | `Perspective` or `Affine`; see [Texture mapping](3d-materials.md#texture-mapping-perspective-or-affine). | Next frame |
| `double_sided` | true | Draw back faces too. `false` skips triangles facing away from the camera. | Next frame |
| `filter` | `Nearest` | `Nearest` or `PixelArt`; see [Texture filters](3d-materials.md#texture-filters). | Next frame |
| `r`, `g`, `b` | 255 | Tint multiplied with the material colour, 0 to 255 per channel. | Next frame |
| `textured` | true | Draw the texture; `false` shows only the colours. | Next frame |
| `texture` | empty | Project-relative image drawn instead of the material's texture. | Next frame, when the scene has loaded that image |
| `vertex_colors` | true | Multiply the mesh's vertex colours in; `false` draws them as white. | Next frame |
| `reflection` | `Material` | [Shiny metal](3d-materials.md#shiny-metal): `Material`, `None`, `Chrome`, `Gold`, `Copper`, `DarkSteel`, `Sky` or `Picture`. | Next frame, when the scene has loaded that look |
| `reflection_picture` | empty | Project-relative panorama for `Picture`. | Next frame, when the scene has loaded it |
| `reflection_strength` | 1 | How much of the surface is mirror, from 0 to 1. | Next frame |
| `reflection_r`, `reflection_g`, `reflection_b` | 255 | Tint of the reflection, 0 to 255 per channel. | Next frame |
| `held_in_front` | false | The player holds it in front of a perspective camera: nothing in the world covers the mesh or what is below it in the hierarchy. See [Hold something in first person](3d-held-items.md). | Next frame |

The material file gives the base colour and texture; the tint, texture switch and vertex-colour fields change them per entity. [Changing materials at runtime](3d-materials.md#changing-materials-at-runtime) explains each one.

### Zone3D, Portal3D, ZoneMember3D

A frustum test hides what is off screen; it cannot hide what is on screen behind a wall. These three components describe the second test - which room the player is in, and which rooms the view can reach through its doors - so a room the player cannot see is not sent to the rasterizer at all. Measured on a Miyoo Mini Plus at 1 GHz, that is **−41.5%** of renderer CPU in a four-room chain and **−81.5%** at sixty-four rooms, with the frame byte-identical ([3D performance and pitfalls](3d-performance.md#rooms-and-portals)). Nothing is required: a scene with no `Zone3D` draws every draw it always did.

`Zone3D` is a room: a box centred on its entity that does not turn with it. A scene can have 64.

| Field | Default | Meaning |
| --- | --- | --- |
| `half_x`, `half_y`, `half_z` | 4, 2, 4 | Half the size of the room in metres. |
| `always_visible` | false | Keep the contents drawn wherever the camera is, for a courtyard or any outdoor region. |

`Portal3D` is an opening between two rooms, placed and aimed by its `Transform3D`.

| Field | Default | Meaning |
| --- | --- | --- |
| `zone_a`, `zone_b` | none | The two rooms it joins. They must be different. |
| `width`, `height` | 2 | Size of the opening in metres. |
| `open` | true | Off seals it. Changing it is the door switch, and it costs nothing. |

`ZoneMember3D` puts an entity in a room by name.

| Field | Default | Meaning |
| --- | --- | --- |
| `zone` | none | The room to draw this entity with. Without the component, something whose position is inside a room joins it by itself, and anything outside every room is drawn on every frame. |

Every submission joins exactly one zone: its own `ZoneMember3D` pin first, then a `Zone3D` on the same entity, then which room its position falls inside. Two entities named the same zone by both a pin and containment is fine; a prop that walks from one room to another keeps its first room unless you pin it, because placement is measured when the scene loads and again only when a room's box, a door's endpoints or a pin change.

The decision each frame is: seed the room the camera stands in plus every `always_visible` room, then walk outward through portals that are open, inside the view volume and lead to a room inside the view volume. A room the walk does not reach is declined whole. If the camera is inside no room at all, or the scene submits anything that belongs to no room, the pass has no evidence about where the player is looking and falls back to the frustum's own answer - rooms in view are kept, rooms out of view are still declined.

[[sdk::Scene3D::zone_visible]] reports the decision for one zone, which is how an optional component living on the same entity - a sound, an enemy's wake-up, a physics sleep - asks the same question the renderer asked. `stats().visible_zones` and `stats().zone_count` count them for a debug HUD. [[sdk::Scene3D::zone_debug]] hands out the boxes the pass tested and its verdict for each, for a game or tool that wants to draw them; the editor's **Rooms and doors** overlay is exactly that, and the [editor guide](../editor/rooms-portals.md) explains how to read it.

### Lod3D

Distance is the other half of the same problem: a barrel that is four metres away and a barrel that is forty metres away do not need the same mesh. `Lod3D` sits on the entity that already has a `MeshRenderer3D` and names what to draw once the camera is further away than each threshold.

| Field | Default | Meaning |
| --- | --- | --- |
| `dist_1` | 20 | Distance in metres past which `mesh_1` is drawn instead of `MeshRenderer3D::mesh`. |
| `dist_2` | 60 | Distance in metres past which `mesh_2` is drawn instead of `mesh_1`. |
| `mesh_1`, `mesh_2` | empty | Project-relative `.mesh.json` for that distance. Empty keeps the previous level's mesh; naming a mesh the level below already draws is ignored. |

Every mesh in the set is loaded, uploaded and given its own instance when the scene loads, so a swap during play is a choice of which prepared instance to submit: no file is read, nothing is allocated, and no instance is rebuilt. That is also what they cost - a `Lod3D` with two named levels spends three of the scene's `max_draws` and holds three meshes in the resource budget, whether or not the player ever gets far enough away to see the cheaper ones.

Distance is measured from the frame's camera to the entity, so the component works outdoors and independently of `Zone3D`; a zone that declines a room declines its contents at every distance, and a room that is submitted still picks its level. Each entity picks its own level, and the mesh each level draws has its own material, so a cheaper mesh may carry a cheaper material - unless `MeshRenderer3D::material` overrides all of them, as it overrides the nearest mesh. [[sdk::Scene3D::pick]] tests the mesh that is actually drawn, so a distant entity can be hit only where its cheaper level has geometry.

### Animating a mesh: Animator3D

`Animator3D` deforms the mesh the entity already draws. It sits on the entity that has the
`MeshRenderer3D` and names the two rig files; the mesh itself has to carry `skin`, one entry per
vertex. The rig files and their rules are in [3D animation assets](3d-animation-assets.md). To play
the clips and see the bones in the editor, see [Preview animations](../editor/three-d.md#preview-animations).

| Field | Default | Meaning |
| --- | --- | --- |
| `skeleton` | empty | Project-relative `.skel.json`. Required. |
| `animations` | empty | Project-relative `.anim3d.json`. Required. |
| `clip` | empty | Clip to play. Empty holds the mesh's rest pose. |
| `speed` | 1 | Clip time per second of game time. 0 pauses, negative plays backwards. |
| `loop` | true | Wrap at the end of the clip, or hold its last pose. |
| `enabled` | true | Off stops the pass outright, leaving the mesh in the last pose it was given. |
| `fade_seconds` | 0 | Seconds a change of clip takes. 0 switches at once. See [Smooth changes](#smooth-changes-between-clips). |
| `upper_clip` | empty | A second clip for the upper body only. See [Aim while running](#aim-while-running). |
| `upper_bone` | empty | The bone where the upper body starts. |
| `upper_speed` | 1 | `speed` for `upper_clip`. |
| `upper_loop` | true | `loop` for `upper_clip`. |

A skinned primitive is drawn through a dynamic mesh the scene creates at load, so the deformation
happens in place with no allocation and no destroy/recreate, and the entity keeps its ordinary
draw: one instance per primitive, its own material, its own transform, and the same view culling as
any other mesh. The pose the clip names at time 0 is written while the scene loads, so a scene that
is drawn but never stepped - an editor preview, a paused menu - is already posed.

`Animator3D` deforms `MeshRenderer3D::mesh` only. A `Lod3D` level keeps drawing its own mesh as
authored, which is the point of a cheaper level: a distant character stops deforming instead of
paying the full skinning bill at every distance. Naming a skinned mesh as a level is legal and
simply draws it in its rest pose from there.

A skinned mesh is one budget per scene: `Scene3DConfig::max_skinned_vertices` (2,048 by default)
counts vertices across every `Animator3D`, and a scene that names more fails to load with a message
naming the number rather than quietly clamping the rig. [[sdk::Scene3D::stats]] reports
`skinned_vertices` for the newest frame. Clips advance every fixed step, but each character is skinned
once per drawn frame.

#### Smooth changes between clips

Without a fade, a character snaps from standing to running. Set `fade_seconds` to about 0.2 in the
inspector, and every change of `clip` blends from the pose on show to the new clip. The game code
stays the same:

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

void set_running(sdk::GameScene &game, sdk::Entity player, bool running) {
  if(auto *animator = game.world.get<sdk::Animator3D>(player)) sdk::set_text(animator->clip, running ? "run" : "idle");
}
```

To find a good value, watch the change in the editor: see
[Preview animations](../editor/three-d.md#preview-animations).

- The old clip keeps playing while it fades out, so the feet do not freeze.
- You can change clip again during a fade. The new fade starts from the pose on show, so nothing jumps.
- A new clip always starts at its beginning. Clips may have different lengths, and a clip that does
  not loop holds its last pose, also during a fade.
- Use a short fade, or 0, for a hit or an attack that has to show at once. You can change
  `fade_seconds` just before you change `clip`.
- When a [Ragdoll3D](#letting-a-character-go-limp-ragdoll3d) starts during a fade, the body falls from
  the blended pose.

#### Aim while running

A character can play one clip with its legs and another with its arms:

1. Set `clip` to the run.
2. Choose the `upper_bone`: usually the first spine bone above the hips. The list shows the bones of
   the skeleton file. That bone and everything below it in the skeleton is the upper body, so the
   arms and the head come with the spine.
3. Choose the `upper_clip`, for example `aim`. The 3D view shows the first pose of both together.
4. Press **Play** below the view to see it move. See [Preview animations](../editor/three-d.md#preview-animations).

A bone that `upper_clip` does not move keeps following `clip`. `upper_clip` uses `fade_seconds` too, so
the arms rise and drop smoothly. Clear it to give the arms back to the run.

For an attack, turn off `upper_loop` and clear the clip once it has finished:

```cpp
#include "scene_3d_game.hpp"

void attack(sdk::GameScene &game, sdk::Entity player) {
  if(auto *animator = game.world.get<sdk::Animator3D>(player)) sdk::set_text(animator->upper_clip, "attack");
}

// Call this every update.
void end_attack(sdk::GameScene &game, sdk::GameScene3D &game3d, sdk::Entity player) {
  sdk::AnimationState3D state;
  auto *animator = game.world.get<sdk::Animator3D>(player);
  if(animator && game3d.scene().animation_state(player, state) && state.upper.finished) sdk::set_text(animator->upper_clip, "");
}
```

To start the same clip again before it has ended, call [[sdk::Scene3D::restart_animation]].

#### Footsteps and hits at the right moment

[[sdk::Scene3D::animation_state]] also tells when a clip passes a moment, in seconds from its start:

```cpp
#include "audio_cues.hpp"
#include "scene_3d_game.hpp"

// "step" is a cue in the file that sounds has loaded.
void footsteps(sdk::GameScene3D &game3d, sdk::AudioCues &sounds, sdk::Entity player) {
  sdk::AnimationState3D state;
  if(!game3d.scene().animation_state(player, state)) return;
  if(state.body.passed(0.15f) || state.body.passed(0.5f)) sounds.play("step");
}
```

[Audio cues](../editor/audio.md#use-cues-in-a-game) shows how to load the sounds.

Ask once per update, after `game.update`. Each moment is reported in one update only, every time the
clip goes round. A clip that is fading out reports nothing more, so the last footstep of a run cannot
sound after the character has stopped.

### Letting a character go limp: Ragdoll3D

`Ragdoll3D` turns any character with an `Animator3D` into a falling body. It starts from the pose the
clip is in, keeps the speed the limbs had, and lands on the scene's `Collider3D` shapes. There is
nothing to author: the joints come from the skeleton's hierarchy and bone lengths, and the thickness
of the limbs from the mesh.

1. Select the character in the editor and choose **Add Component > Ragdoll3D**.
2. Save, then start the game with **Run** or **Preview**.
3. Press **Drop** in the component's inspector. The character falls in the running game.
4. Change a value and press **Drop** again. It uses the values you see, saved or not. **Stand up**
   gives the character back to its clip.
5. Save the scene when the fall looks right.

In the game, turning on the `limp` field drops the character and turning it off stands it up:

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

void knock_out(sdk::GameScene &game, sdk::Entity enemy) {
  if(auto *ragdoll = game.world.get<sdk::Ragdoll3D>(enemy)) ragdoll->limp = true;
}
```

Call that from a [TriggerVolume3D](#triggervolume3d) event to make a trap. A scene saved with `limp`
on starts with the character falling.

| Field | Default | Meaning |
| --- | --- | --- |
| `limp` | false | The character is limp. Read on every fixed step. |
| `gravity` | 9.81 | Downward acceleration in metres per second squared. |
| `damping` | 0.6 | Share of the speed lost to the air per second. Higher falls more softly. |
| `friction` | 0.7 | Grip on the floor and walls; 0 slides like ice. |
| `radius` | 0 | Collision radius of every joint in metres. 0 measures each limb from the mesh. |
| `rest_speed` | 0.06 | The body comes to rest once every joint is slower than this, in metres per second. |
| `max_seconds` | 8 | The body rests after this many seconds wherever it is. |
| `collision_mask` | all | The collision categories the body lands on. |
| `impulse_radius` | 0 | How far a hit from code spreads over the body, in metres. 0 pushes the whole body alike. |

Every field except `limp` is read when the character drops, so a change shows at the next fall.

#### Adding a push

A hit is different every time, so it comes from code. [[sdk::Scene3D::start_ragdoll]] takes the hit
and uses the component's tuning for everything else:

```cpp
#include "scene_3d_game.hpp"

void knock_back(sdk::GameScene3D &game3d, sdk::Entity enemy, const sdk::Transform3D &pose, sdk::Vec3D push) {
  sdk::Ragdoll3DHit hit;
  // World units per second, strongest at the chest.
  hit.impulse = push;
  hit.impulse_point = {pose.x, pose.y + 1, pose.z};
  game3d.scene().start_ragdoll(enemy, hit);
}
```

Set `impulse_radius` on the component to about 1.5 for this: the push fades with the distance from
the chest, so the body topples instead of sliding. Without a `Ragdoll3D` the same call works with the
default tuning. To choose every setting in code, pass a [[sdk::Ragdoll3DSettings]] instead;
[[sdk::ragdoll_settings]] fills one from a component.

`limp` always says what the character is doing. Starting a ragdoll from code turns it on, and
[[sdk::Scene3D::stop_ragdoll]] turns it off.

#### While a character is limp

Drop it before you change `Animator3D::clip`, because the body takes over the pose of the clip that is
playing. Pass a running character's own speed in the hit's `velocity`. The body belongs to the world
from then on: moving the entity does not drag it along, and its `Zone3D` room stays the entity's.
Limp characters do not collide with each other.

[[sdk::Scene3D::ragdoll_state]] tells you when it lies still. A resting body costs nothing, and it
does not wake up when the floor under it moves. [[sdk::Scene3D::stop_ragdoll]] hands the character
back to its clip, and so does loading a scene.

`Scene3DConfig::max_ragdolls` (4 by default) bodies can be limp at once, including resting ones.
When they are all in use, a character whose `limp` is turned on keeps animating, the game log says so
once, and it falls as soon as another one stands up. `start_ragdoll` returns false instead and does
not wait, so keep a fallen clip for that case or stop the oldest body first. While a character is
limp, `Lod3D` draws its nearest mesh at every distance: the cheaper ones would show it standing.

Two example games keep the tuning in their scenes and only the hit in code. `collapse()` in
`examples/amberwell-courtyard` drops two-legged fighters away from the hit that beat them, and
`drop_warden()` in `examples/cold-circuit` does the same to a hovering machine, then removes it after
five seconds.

### CharacterController3D

A character that walks, climbs a step, lands on a floor and jumps is the same plumbing every 3D game writes again: sweep a capsule, slide along what it hits, step up what is short enough, refuse what is too steep, keep the fall between frames. `CharacterController3D` carries the shape of that character and the rules it obeys; the movement is one call. It is kinematic and needs no `RigidBody3D` - the scene owns gravity for it, and it composes with the entity's `Collider3D` for its queries rather than with the solver.

| Field | Default | Meaning |
| --- | --- | --- |
| `radius` | 0.35 | Capsule radius in metres. |
| `height` | 1.6 | Total height in metres, measured from the feet. Must be more than twice `radius`, so the capsule has a straight section. |
| `step_height` | 0.3 | The tallest ledge the character walks up instead of stopping against. |
| `max_slope_deg` | 45 | The steepest surface it will stand on and walk along, in degrees from level. |
| `gravity` | 18 | Downward acceleration in metres per second squared, used when `apply_gravity` is on. |
| `collision_mask` | all | The collision categories the character is stopped by. |
| `snap_to_ground` | true | Stay on the level after walking off a one-step lip, instead of starting a fall nobody asked for. |

The capsule stands on the entity's `Transform3D` position, so that position is where the character's feet are, not the middle of its body. [[sdk::Scene3D::move_and_slide]] asks the scene to move it:

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"

// Walk the hero with the stick and jump with the button, once per update.
void move_hero(sdk::GameScene &game, sdk::GameScene3D &game3d, float stick_x, float stick_z, bool pressed_jump, float seconds) {
  const sdk::Entity hero = game.world.find("hero");
  sdk::CharacterMove3D move;
  move.velocity = {stick_x * 4.0f, 0.0f, stick_z * 4.0f};
  move.jump_speed = pressed_jump ? 6.0f : 0.0f;
  sdk::CharacterStep3D step;
  if(!game3d.scene().move_and_slide(hero, move, seconds, step)) {
    return;
  }
  // step.position is where the character now stands; the scene has already written it to the
  // entity's Transform3D, so the next frame draws it there. step.grounded tells you whether a
  // second jump is allowed.
}
```

The call is per-frame, not per fixed step: pass the elapsed time you measured, not the 10 ms update interval. Order matters only in that it must happen after the scene has loaded, because it queries the level. The scene keeps the fall between calls - a jump starts it, `gravity` drives it, and landing ends it - so the game never tracks vertical speed itself. A game that wants its own fall rules (a hover, a jump with its own arc) sets `apply_gravity` false and supplies `velocity.y` itself.

What comes back is what the game needs to react to: where the character ended up, whether it is standing, the normal of what it is standing on, whether it climbed a step this call, and how many colliders stopped it. A ledge taller than `step_height` is a wall, and a surface steeper than `max_slope_deg` is not a floor, so the character slides off it rather than sticking. A character pushed inside geometry - spawned inside a wall, or squashed by a moving one - is lifted out on the next call rather than staying buried.

Everything the controller reads is authored, so a size, a step height, a slope limit, a gravity or a mask written while the game runs takes effect on the next call. A `Collider3D` reshaped on the same entity is not live (see the table below), and destroying an entity with a physics body or collider still needs a reload.

### TriggerVolume3D

A door, a pickup, a level boundary or a zone that wakes an enemy up is a volume and a rule for who it watches. `TriggerVolume3D` reports when something enters it and when it leaves; there is no physics response, no contact, and no solver involved.

| Field | Default | Meaning |
| --- | --- | --- |
| `half_x`, `half_y`, `half_z` | 1 | Half extents in metres, centred and aimed by this entity's `Transform3D`. |
| `collision_mask` | all | The collision categories it reports. A volume that watches only category 3 ignores everything else. |
| `enabled` | true | Watch at all. Turning one off reports an exit for whatever was inside. |

Only entities with a `Collider3D` can be inside a volume: the picture a `Sprite3D` draws does not collide, and neither does a mesh. Categories and masks work exactly as they do for 2D `BoxCollider2D`, using the project's `collision_categories` names - one vocabulary for both dimensions, edited in the same dialog.

The scene samples overlaps on the fixed 10 ms update, after the solver, so an event follows the settled pose that step produced: a player who has already walked through a doorway reacts in the step it happened. [[sdk::Scene3D::trigger_events]] returns what the last update produced, each event naming the volume, the other entity, and whether it is an entry (`entered` true) or an exit. A volume that keeps overlapping the same entity reports nothing further until something changes, which is what makes the pass free when nothing is happening: it costs one compare per collider, not an event.

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"

// React to whatever crossed a trigger volume this update.
void check_triggers(sdk::GameScene &game, sdk::GameScene3D &game3d) {
  for(const sdk::TriggerEvent3D &event : game3d.scene().trigger_events()) {
    if(!game.world.alive(event.other)) {
      // It left by being destroyed; free whatever you keyed to that handle.
      continue;
    }
    // event.trigger names the volume, event.other the entity that crossed it, and event.entered
    // says which way. Handles have no == of their own, so re-look the entity up by name or keep the
    // name the scene used, and recheck it with world.alive every time.
  }
}
```

Read the events on the frame after the update that produced them, and treat every `other` handle as needing a `world.alive` check: an exit can name an entity that has since been destroyed, which is why events carry handles rather than indices. Resizing, moving, re-masking or disabling a volume re-reads that volume's overlaps on the next step, so an entity that was inside a volume which has moved away gets its exit instead of staying stuck in it. That is a live edit; destroying the entity inside is not, and the scene refuses to step until the scene is loaded or restored, like any other restructure.

### Asking the level a question

The same colliders the character and the trigger volumes use answer the questions a game asks directly, with no solver and no physics body anywhere in sight. These are the scene-level queries and they are the ones a slice should call: they know about `Collider3D` components, categories, the live poses of the level, and the entities involved.

| Call | Answers |
| --- | --- |
| [[sdk::Scene3D::raycast_3d]] | What is the first thing along this ray, how far away is it, and which entity is it. |
| [[sdk::Scene3D::sphere_cast_3d]] | The same for a sphere swept along the ray - a hitscan with thickness, a ground probe, or an "am I inside" test at one position. |
| [[sdk::Scene3D::world_to_screen]] | Where a world point lands on the screen, in the view the scene is actually drawing through. |

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"

// A hitscan from the camera, 40 metres, ignoring the shooter.
bool shoot_forward(sdk::GameScene3D &game3d, const sdk::Vec3D &origin, const sdk::Vec3D &forward, sdk::Entity shooter) {
  sdk::SceneQueryHit3D hit;
  if(!game3d.scene().raycast_3d(origin, forward, 40.0f, 0xffffffffu, hit, shooter)) {
    return false;
  }
  // hit.distance is always in metres, whatever the direction's length; hit.point and hit.normal are
  // on the real surface; hit.entity names what was hit and hit.category is its collision category.
  return true;
}
```

Every query takes a category mask, or an entity whose `Collider3D` mask it uses, as in `raycast_3d(guard, origin, forward, 40.0f, hit)`: pass `0xffffffffu` to hit everything, or one bit per category (`1u << category`) to hit only what you mean. A shot should not hit the shooter, so a query can name one entity to skip. Distances are always metres, since the direction is normalised for you.

A swept sphere is a ray against the level grown by the query's radius, which makes one entry point answer a hitscan (radius 0), a swept sphere and a ground probe. That is exact for spheres and capsules, and for a box the grown boundary is a box - so off a face edge the stop is at or beyond the true swept-sphere boundary, never inside it, which is the safe direction for a character. Cylinders and convex hulls are queried as their world-aligned bounds, the same way the solver treats a sheared box and a hull. **This is why level walls should be authored as boxes**: a wall built from a convex hull gets the bounds answer, not the shape's own face.

`world_to_screen` uses the scene's one active camera and the screen it draws into, so it stays correct on a guard-band build (which renders a wider image and crops the centre) where a marker pinned to the render camera would land off the character it labels. It reports the rounded pixel, the depth, and how far outside the frame the point is, returning false for a point at or behind the eye.

[[sdk::Scene3D::stats]] reports `colliders` and `triggers` - the prepared counts a query and the overlap pass scale with - and `trigger_events` for what the last update reported.
What they cost is measured, not guessed. On a Miyoo Mini Plus pinned at 1 GHz, a step that moves one character, pulls in one camera, fires one hitscan and holds 64 colliders and 8 triggers costs about 128 microseconds - 1.3% of the 10 ms step. At 256 colliders it is about 350 microseconds, and each added trigger volume costs about 12 microseconds per step at that size, so trigger count is what a large level runs out of first. The long hitscan is the one query that does not get cheaper with more colliders, because it genuinely reaches most of the level: keep the collider count down, or split rooms with `Zone3D` and `Portal3D`. The numbers, the two guards that keep them low, and how to reproduce them are in [Characters, triggers and cameras](3d-performance.md#characters-triggers-and-cameras).

## Post-processing the 3D image

Add `PostFx3D` to the active camera or to one root entity for scene-wide defaults. Camera settings override the root, even when the camera's effect is disabled. Effects run once on the final 3D image, after reprojection and world-space billboards, and before the game draws its screen UI.

| Field | Default | Meaning |
| --- | --- | --- |
| `enabled` | true | Apply the effects. |
| `exposure` | 1 | Brightness, from 0 to 8. |
| `tint_r`, `tint_g`, `tint_b` | 255 | How much of each colour channel stays, from 0 to 255. |
| `vignette` | 0 | Darkens the edges of the screen, from 0 (off) to 1 (strongest). |
| `bloom_enabled` | false | A soft glow around bright places. |
| `bloom_threshold` | 0.78 | How bright a place must be to glow, from 0 to 1. |
| `bloom_intensity` | 0.5 | Strength of the glow, from 0 to 4. |

The defaults change nothing. Every setting can change while the scene runs.

A build with two render threads shares this work between both cores while [reprojection](3d-reprojection.md) is off. Bloom with vignette then takes about 1.3 ms instead of 2.0 ms on a Miyoo Mini Plus at 1 GHz.

Measured on the Miyoo Mini Plus pinned at 1 GHz, at 320×240:

| Mode | Median CPU time (µs) | 95th percentile (µs) |
| --- | ---: | ---: |
| Off | 76.54 | 111.69 |
| Grading | 1753.65 | 1827.94 |
| Bloom + grading | 6938.32 | 6988.80 |

These isolate the post-effect pass and include the same framebuffer reset in every mode. Grading uses exposure and tint; bloom adds the quarter-resolution bright pass, two blur directions and composite. This is not a complete game frame or a sustained thermal test.

## Sky and time of day

Add `Sky3D` to the camera or to one root entity. It draws a sky with sun, moon, stars and clouds instead of the background colour. A scene can have one, and it needs no `Transform3D`.

| Field | Default | Meaning |
| --- | --- | --- |
| `enabled` | true | Draw the sky. Off shows the background colour and leaves the light alone. |
| `time` | 10 | Hour of the day, from 0 to 24. Game code can write it at any time. |
| `day_seconds` | 0 | How long a whole day takes. 0 stops the clock. |
| `sunset_yaw` | 0 | Turns the whole sky, in degrees. At 0 the sun sets towards -Z. |
| `clouds` | 0.35 | How cloudy it is, from 0 to 1. 0 is the fastest to draw. Clouds can also have [a style of their own](#clouds). |
| `cloud_speed` | 1 | How fast the clouds move. 0 holds them still, a negative number reverses them. |
| `drive_light` | true | Let the sky set the direction and colour of the scene's directional light. |
| `lens_flare` | 0 | Glare when the camera looks at the sun, from 0 to 1. See [Add a lens flare](3d-weather.md#add-a-lens-flare). |

With `drive_light` on, the light's `intensity`, `ambient` and `shadow_opacity` stay yours: the sky multiplies them by what suits the hour. Turn it off to keep a fixed light.

The sky shows wherever no mesh covers the screen, so remove a painted backdrop first. Moving clouds or a running clock change the picture on every frame, so [[sdk::Renderer3D::set_band_reuse]] cannot save work then. Baked light keeps one time of day.

### Your own sky colours

![A teal sky with orange clouds over a courtyard; the pool and a metal ball have taken its colours](../images/start/3d/sky-tinted.png)

`Sky3D` has five tints, each with a swatch in the editor:

| Fields | What they colour |
| --- | --- |
| `sky_r`, `sky_g`, `sky_b` | The upper sky. |
| `horizon_r`, `horizon_g`, `horizon_b` | The horizon, and fog with `use_sky_color`. |
| `cloud_r`, `cloud_g`, `cloud_b` | The clouds. |
| `cloud_shade_r`, `cloud_shade_g`, `cloud_shade_b` | The thick, shaded parts of the clouds, on top of the clouds' tint. |
| `ground_r`, `ground_g`, `ground_b` | Below the horizon, where no mesh covers it. |

White keeps the normal colour. A strong colour replaces it, a pale one only shifts it, and a dark one darkens it. The time of day still decides how bright the sky is, so a teal sky gets dark at night. Water and [shiny metal](3d-materials.md#shiny-metal) that mirror the sky follow the tints. The sun, moon, stars and the light keep their own colours.

### Clouds

![Two skies: on the left orange cartoon clouds with hard edges and a red shaded side, on the right thin white streaks](../images/start/3d/sky-cloud-styles.png)

These fields change how the moving clouds look. The defaults give soft, natural clouds.

| Field | Default | What it does |
| --- | --- | --- |
| `cloud_softness` | 1 | How soft the edges are. At 0 the clouds are a cartoon with two flat tones, lit and shaded. |
| `cloud_detail` | 0.5 | How much small detail they have, from 0 to 1. |
| `cloud_size` | 1 | Smaller or larger clouds, from 0.1 to 4. |
| `cloud_picture` | none | An image with your own cloud shape. |

The left sky above uses `cloud_softness=0`, `cloud_detail=0.2`, an orange cloud tint and a red shade. The right one uses an image of streaks with `cloud_softness=0.6` and `cloud_detail=0.1`.

#### Your own cloud shape

![Round puffs on black that get brighter toward their middle](../images/start/3d/cloud-puffs.png) ![Thin, soft white streaks on black](../images/start/3d/cloud-streaks.png)

Draw a small greyscale image that repeats in both directions, as a floor texture does. It is scaled to 64x64, so a small image is enough; the two above are shown at 256x256. Both sides must be powers of two.

- **Black is clear sky, light grey a cloud's lit rim and white its thick, shaded middle.** The grey levels give the cloud its shape: one that is white all over has a single flat tone.
- `clouds` still sets the amount. A higher value turns darker greys into cloud too.
- Set `cloud_detail` to 0 to see only your shape. A little brings small irregular edges back.
- The image lies flat above you, like a ceiling. Straight up it is large, and toward the horizon it is squeezed into thin bands. So a shape that should be seen from the side, such as a round puff with a flat base, does not look as you drew it.
- One copy of the image is large. Lower `cloud_size` to about 0.5 for shapes you can recognize. Below about 0.3 the repeating pattern is easy to see.

The clouds are worked out for every eighth pixel of a row and blended between, which makes them fast. **Soft shapes look best.** Hard edges become slightly angular, and details smaller than about 8 pixels on the screen disappear. If you want crisp outlines, flat bases or one special cloud, paint the clouds into [the sky picture](#a-painted-sky) instead. They then turn only with the whole picture.

To switch shapes while the game runs, load the image first with [[sdk::Scene3D::preload_cloud_picture]].

### A painted sky

![A painted teal sky with flat orange clouds behind the same courtyard](../images/start/3d/sky-painted.png)

Set `picture` to an image, and it surrounds the scene instead of the computed sky. It is infinitely far away: it turns with the view, but you never come closer to it, and the camera's `far_plane` and fog do not hide it.

![The picture of this sky: clouds in the upper half, the horizon in the middle and dark ground below](../images/start/3d/sky-teal.png)

Draw a panorama, one image that shows everything around a place:

- **Twice as wide as high**, for example 1024x512. The top edge is straight up, the middle row is the horizon and the bottom edge is straight down. The middle of the image lies toward -Z, its right half toward +X, and the left and right edges meet at +Z, so they must fit together.
- **Or four times as wide as high**, for example 1024x256, for only the part above the horizon. Below the horizon the last row fades softly into its average colour, so there is no hard line. Use this when the ground always covers the lower half.
- Both sides are powers of two, as for every texture, and the width is 16 to 2048. Any other shape is an error when the scene loads.
- At 320x240 with a `fov` of 60, a width of 1024 gives pixels a little larger than the screen's. Clouds near the top are squeezed together on the screen, so keep the top rows simple.

| Field | Default | What it does |
| --- | --- | --- |
| `picture` | none | The image. |
| `picture_smooth` | false | Blend the picture's pixels instead of showing them as squares. Slower. |
| `picture_yaw` | 0 | Turns the picture to the left, in degrees. |
| `picture_speed` | 0 | Keeps turning it, in degrees per second. Try 0.5 for a slow drift. Every frame is then different, so bands cannot be reused. |
| `picture_clouds` | false | Draw the moving clouds over the picture. |

What the other fields do with a picture:

- **The picture replaces** the sky colours, all tints, the sun, moon, stars and clouds. It looks the same at every hour.
- **Clouds move only if you ask for it.** `picture_speed` turns everything, painted mountains too. To move only the clouds, leave them out of the painting and turn on `picture_clouds`. All cloud fields then work as in the computed sky. They are drawn above the horizon, over anything painted there, so keep painted mountains low.
- **The light still follows `time`.** With `drive_light` on, set `time` and `sunset_yaw` so the light comes from the painted sun, and leave `day_seconds` at 0. `lens_flare` and the glitter on water use that same place.
- **Fog, water and metal take the picture's colours.** Fog with `use_sky_color` uses the average colour just above the horizon, water mirrors a smooth blend of the picture's colours, and metal mirrors a small copy of the picture itself.

![Computed orange clouds drifting over a painted sky without clouds](../images/start/3d/sky-picture-clouds.png)

Each picture takes 2 bytes per pixel in the renderer, 1 MB for 1024x512, and as much again for the loaded image.

The scene loads the picture a `Sky3D` names. To switch to another one while the game runs, load it first with [[sdk::Scene3D::preload_sky_picture]]:

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"
#include "three_d_components.hpp"

// Call after the level loads, outside update().
bool preload_storm(sdk::GameScene3D &game3d) {
  sdk::SceneError error;
  return game3d.scene().preload_sky_picture("assets/storm.png", error);
}

void start_storm(sdk::GameScene &game) {
  sdk::Sky3D *sky = game.world.get<sdk::Sky3D>(game.world.find("sky"));
  if(sky != nullptr) {
    sdk::set_text(sky->picture, "assets/storm.png");
  }
}
```

### What a sky costs

Extra time per frame on a Miyoo Mini Plus at 1 GHz, at 320x240 with two render threads and nothing but sky on the screen:

| Sky | Looking slightly up | Looking almost straight up |
| --- | ---: | ---: |
| Computed, with clouds | about 1.0 ms | about 0.8 ms |
| Computed, with cartoon clouds | about 1.5 ms | about 1.1 ms |
| Picture | about 0.8 ms | about 1.4 ms |
| Picture with `picture_smooth` | about 2.3 ms | about 3.2 ms |
| Picture with `picture_clouds` | about 1.7 ms | about 1.9 ms |

Parts of a picture that meshes cover cost almost nothing, so a level with walls pays less. [Shiny metal](3d-materials.md#shiny-metal) that mirrors the sky adds about 0.5 ms per frame while `picture_speed` turns a picture. A sudden jump of 3 degrees or more, for example from writing `picture_yaw`, takes about 2.8 ms once.

### When to use a sky mesh instead

Use a mesh only when the sky has depth: mountains or clouds that should move against each other as the camera moves, or parts that are animated on their own. A mesh has to fit inside `far_plane`, stays where you placed it, costs triangles and disappears in fog. You can combine both: a picture for the sky, and a few meshes for what is nearer.

## Distance fog

Add `Fog3D` to the camera or to one root entity. Fog begins `start` metres from the camera and hides everything from `end` on. With `use_sky_color` it matches the sky at the horizon; otherwise, or without a `Sky3D`, it uses `r`, `g` and `b`, and the background takes that colour too. Sprites and [particles](3d-particles.md) fade into it as well.

| Field | Default | Meaning |
| --- | --- | --- |
| `enabled` | true | Draw the fog. |
| `start` | 10 | Distance in metres where the fog begins. |
| `end` | 40 | Distance where it hides everything. Must be larger than `start`. |
| `use_sky_color` | true | Take the colour of the sky at the horizon. |
| `r`, `g`, `b` | 150, 165, 180 | The colour without a sky, 0 to 255 per channel. |
| `skip_hidden` | false | Do not draw meshes that are completely past `end`. |

`skip_hidden` leaves out meshes that are completely past `end`. That is faster in a large level, but tall meshes then disappear against a sky instead of showing as a silhouette.

## Spatial sound

Attach `AudioEmitter3D` to an entity with `Transform3D` and set `clip` to a project-relative PCM WAV. `play_on_start` starts it on a successful load; `loop` repeats it. To play or stop an authored emitter from game code, call [[sdk::Scene3D::play_audio]] or [[sdk::Scene3D::stop_audio]] with its entity. A clip change needs a reload; position, distance range, volume and loop settings are live.

| `AudioEmitter3D` field | Default | Meaning |
| --- | --- | --- |
| `clip` | empty | The `.wav` file. |
| `min_distance` | 1.5 | Full volume up to this distance in metres. |
| `max_distance` | 18 | Silent from this distance on. |
| `volume` | 1 | From 0 to 1. |
| `loop` | false | Repeat until stopped. |
| `play_on_start` | false | Start when the scene has loaded. |
| `spatial` | true | Use distance, direction and rooms. |

| `AudioZone3D` field | Default | Meaning |
| --- | --- | --- |
| `occlusion_damp` | 0.45 | Volume that is left when the room cannot be seen, from 0 to 1. |

A spatial voice stays at full `volume` to `min_distance`, then fades linearly to silence at `max_distance`. Stereo output pans relative to the active camera; mono output preserves distance and room attenuation. Add `AudioZone3D` alongside `Zone3D` to multiply the gain of voices in that room by `occlusion_damp` when the room is hidden. `spatial=false` plays centered without distance or room attenuation.

## Changing components while the game runs

Game code can write 3D components in `game.world` at any time. The scene reads them again on every update and render: the scalar fields of `MeshRenderer3D` are copied on each update, then sent to the renderer on each frame. Fields that need files read or resources prepared do not change live.

| Takes effect on the next frame | Needs the scene to be loaded or restored |
| --- | --- |
| `Transform3D` and `Parent3D` | Adding or removing a 3D component; creating a 3D entity (including `spawn` of a 3D prefab) |
| `MeshRenderer3D`: `visible`, `cast_shadows`, `lighting`, `texture_mapping`, `double_sided`, `filter`, `r`, `g`, `b`, `textured`, `vertex_colors`, `held_in_front`, the `reflection` fields and `texture` when the scene has loaded that look or image | `MeshRenderer3D`: `mesh` and `material` paths |
| `Camera3D`, `Light3D`, `Motion3D` | `Sprite3D`, `Ui3D` and `Decal3D`: the `asset`/`texture` path |
| `Sprite3D`: size, pivot, facing, tint, opacity, flip, filter, clip and visibility; `Ui3D`: size, facing, opacity and visibility; `Decal3D`: size, pivot, tint, opacity, cutoff, blend, filter, visibility and `depth_bias` | `Collider3D` shape and size, `Rope3D` segment count, switching `enabled` on a `RigidBody3D` or `Rope3D` |
| `Rope3D`: `visible`, `cast_shadows`, `double_sided`, `lighting` and its `r`, `g`, `b` tint - a rope styles itself, so a `MeshRenderer3D` on the same entity does not style it | |
| `RigidBody3D` material values, `Velocity3D`, `Joint3D` settings, `BuoyancyZone3D` | Enabling a `Joint3D` that was disabled when the scene loaded; destroying an entity that has a physics body, joint or rope |
| `Zone3D` half-extents and `always_visible`, `Portal3D` `zone_a`/`zone_b`/`width`/`height`/`open`, `ZoneMember3D` `zone`, `Lod3D` `dist_1`/`dist_2`, and the `Transform3D` of any of them | `Lod3D` `mesh_1`/`mesh_2`; adding `Zone3D` to a scene that had none, or giving a scene more than 64 of them |
| `Animator3D` `clip` and `upper_clip` (names in the named `.anim3d.json`), `upper_bone`, `fade_seconds`, the speeds, the loop switches and `enabled` | `Animator3D` `skeleton` and `animations` paths |
| `RoundShadow3D` every field | Adding or removing `RoundShadow3D` |
| `Ragdoll3D` `limp`; its other fields at the next fall | Adding or removing `Ragdoll3D` |
| `LightBeam3D` and `Water3D` every field ([light beams](../editor/three-d.md#light-beams), [water](../editor/three-d.md#water)) | Adding or removing them |
| `UvScroll3D` `scroll_u` and `scroll_v` ([scrolling a mesh texture](3d-materials.md#scrolling-a-mesh-texture)) | Adding or removing `UvScroll3D` |
| `CharacterController3D` every field, `Collider3D` `category` and `mask`, `TriggerVolume3D` every field (half extents, mask and `enabled`), `CameraRig3D` every field including its `target` | Adding or removing any of them (the general rule above), and a `Collider3D` shape or size, which the row above already covers |

A change from the right-hand column, or a value the renderer cannot use, makes the frame fail with an error naming the problem, and `render_or_report` prints it on screen. Undo the change, or save and restore the world as shown in [Changing materials at runtime](3d-materials.md#swapping-the-mesh-or-material-file), which prepares the new paths.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// Switch one saved mesh to cheaper Flat lighting while the game runs.
bool use_flat_lighting(sdk::GameScene &game, const char *entity_name) {
  sdk::Entity entity = game.world.find(entity_name);
  sdk::MeshRenderer3D *mesh = game.world.get<sdk::MeshRenderer3D>(entity);
  if(mesh == nullptr) {
    return false;
  }
  mesh->lighting = sdk::LightingMode3D::Flat;
  return true;
}
```

Look entities up again after any load, travel or restore: the old handles are dead, and pointers from `world.get` must never be kept across them.

## Reading the scene's state

- [[sdk::Scene3D::stats]] (through `game3d->scene().stats()`) reports resource use, active draws, physics steps per update and dropped simulation time. Show it on a debug HUD while tuning budgets.
- [[sdk::Scene3D::pick]] finds the object under a screen point.
- [[sdk::Scene3D::physics]] and [[sdk::Scene3D::physics_body]] reach the scene's [[sdk::Physics3D]] world for impulses, forces and ray casts.
