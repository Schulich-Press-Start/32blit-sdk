---
title: 3D scenes in code
nav_title: 3D scenes
order: 100
group: 3D games
summary: Set up a saved 3D scene, then read and change Transform3D, Parent3D, Camera3D, Light3D, Motion3D and MeshRenderer3D from game code.
---

A 3D game made with the editor saves its world as a `.scene` file of entities and components, like a 2D game. [[sdk::GameScene3D]] loads the 3D components, prepares the meshes, materials and sprites they name, and draws them with the SDK's software renderer. This page covers the setup and every scene component except billboards, which have their own page.

The pages in this group:

| Page | Covers |
| --- | --- |
| 3D scenes in code (this page) | Setup, coordinates, `Transform3D`, `Parent3D`, `Camera3D`, `Light3D`, `Motion3D`, `MeshRenderer3D`, and what can change while the game runs |
| [Materials, textures and vertex colours](3d-materials.md) | Material files, texture formats and limits, filters, texture mapping, vertex colours, and changing materials at runtime |
| [Sprites, billboards and world UI](3d-billboards.md) | `Sprite3D`, `Ui3D`, cutout and alpha, facing, animation, sorting, and 2D UI over or inside the 3D world |
| [Lighting and shadows](3d-lighting.md) | Gouraud, Flat and Unlit, the light limits, and ground shadows |
| [3D performance and pitfalls](3d-performance.md) | Measured costs on handheld hardware, settings that matter, and common mistakes |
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

In CMake, `blit_scene_game(game THREE_D SOURCES game.cpp)` links the 3D library and the scene adapter. The render size (160x120, 320x240, 480x272 or 640x480) is fixed when the game is built; see [Render size](../api/three_d.md#render-size).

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

## Scene components

All of these are in `three_d_components.hpp`. Every field can be set in the editor inspector and read or written from code through `game.world`.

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

The camera looks along -Z of its entity's world pose. Exactly one camera may be active: a scene that loads with two fails, and switching a second one on at runtime makes the frame fail with `InvalidCamera` until one is switched off. To cut between cameras, turn the old one off and the new one on in the same update.

Keep `near_plane` as large as the scene allows. Depth precision is spread between the near and far planes, so a very small near plane makes distant faces fight.

### Light3D

| Field | Default | Meaning |
| --- | --- | --- |
| `kind` | `Directional` | `Directional` shines along -Z of the entity's pose; `Point` radiates from its position. |
| `r`, `g`, `b` | 255 | Colour, 0 to 255 per channel. |
| `intensity` | 1 | Brightness, 0 to 1000. |
| `range` | 10 | A point light's reach in metres. |
| `enabled` | true | Contribute light at all. |
| `cast_shadows` | false | A directional light casts ground shadows; see [Lighting and shadows](3d-lighting.md#ground-shadows). |
| `shadow_plane_y`, `shadow_opacity` | 0, 0.3 | Height of the shadow ground plane, and shadow opacity from 0 to 1. |
| `ambient` | 0.65 | Ambient fill level for the whole scene, 0 to 2, read from the enabled directional light; see [Ambient light](3d-lighting.md#ambient-light). |

A scene may have at most one enabled directional light. Author as many point lights as the level needs: the scene picks the four that reach the renderer each frame, strongest first, and a lamp in a room the player cannot see is not a candidate ([Lighting and shadows](3d-lighting.md#lights)). A disabled light never competes, so a game that wants to choose the four itself can still switch them on and off.

### Motion3D

Constant movement applied on the fixed 10 ms update: `velocity_x`, `velocity_y`, `velocity_z` in metres per second and `angular_x`, `angular_y`, `angular_z` in degrees per second around the local axes, plus `enabled`. Use it for spinning pickups, conveyor objects and simple doors. An entity with a `Collider3D` needs a kinematic `RigidBody3D` to use `Motion3D`.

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

The material file gives the base colour and texture; the tint, texture switch and vertex-colour fields change them per entity. [Changing materials at runtime](3d-materials.md#changing-materials-at-runtime) explains each one.

### Zone3D, Portal3D, ZoneMember3D

A frustum test hides what is off screen; it cannot hide what is on screen behind a wall. These three components describe the second test - which room the player is in, and which rooms the view can reach through its doors - so a room the player cannot see is not sent to the rasterizer at all. Measured on a Miyoo Mini Plus at 1 GHz, that is **−41.5%** of renderer CPU in a four-room chain and **−81.5%** at sixty-four rooms, with the frame byte-identical ([3D performance and pitfalls](3d-performance.md#rooms-and-portals)). Nothing is required: a scene with no `Zone3D` draws every draw it always did.

| Component | Fields | Meaning |
| --- | --- | --- |
| `Zone3D` | `half_x`, `half_y`, `half_z`; `always_visible` | A room: an axis-aligned box, `half_*` in metres, centred on this entity. Up to 64 per scene. `always_visible` keeps the contents drawn whatever the camera reaches - a courtyard, sky, or any outdoor region. |
| `Portal3D` | `zone_a`, `zone_b`; `width`, `height`; `open` | An opening between two zones, centred and aimed by this entity's `Transform3D`, `width`/`height` metres. `open` false seals it; toggling that is the door switch, and it costs nothing. |
| `ZoneMember3D` | `zone` | Draw this entity with the named room. Without one, a `MeshRenderer3D`/`Sprite3D`/`Ui3D` whose position is inside a room joins it automatically, and anything outside every room is drawn on every frame. |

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
vertex. The rig files and their rules are in [3D animation assets](3d-animation-assets.md).

| Field | Default | Meaning |
| --- | --- | --- |
| `skeleton` | empty | Project-relative `.skel.json`. Required. |
| `animations` | empty | Project-relative `.anim3d.json`. Required. |
| `clip` | empty | Clip to play. Empty holds the mesh's rest pose. |
| `speed` | 1 | Clip time per second of game time. 0 pauses, negative plays backwards. |
| `loop` | true | Wrap at the end of the clip, or hold its last pose. |
| `enabled` | true | Off stops the pass outright, leaving the mesh in the last pose it was given. |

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
`skinned_vertices` for the last fixed step, which is the number the frame just paid for.

## Changing components while the game runs

Game code can write 3D components in `game.world` at any time. The scene reads them again on every update and render: the scalar fields of `MeshRenderer3D` are copied on each update, then sent to the renderer on each frame. Fields that need files read or resources prepared do not change live.

| Takes effect on the next frame | Needs the scene to be loaded or restored |
| --- | --- |
| `Transform3D` and `Parent3D` | Adding or removing a 3D component; creating a 3D entity (including `spawn` of a 3D prefab) |
| `MeshRenderer3D`: `visible`, `cast_shadows`, `lighting`, `texture_mapping`, `double_sided`, `filter`, `r`, `g`, `b`, `textured`, `vertex_colors`, and `texture` when the scene has loaded that image | `MeshRenderer3D`: `mesh` and `material` paths |
| `Camera3D`, `Light3D`, `Motion3D` | `Sprite3D` and `Ui3D`: the `asset` path |
| `Sprite3D`: size, pivot, facing, tint, opacity, flip, filter, clip and visibility; `Ui3D`: size, facing, opacity and visibility | `Collider3D` shape and size, `Rope3D` segment count, switching `enabled` on a `RigidBody3D` or `Rope3D` |
| `Rope3D`: `visible`, `cast_shadows`, `double_sided`, `lighting` and its `r`, `g`, `b` tint - a rope styles itself, so a `MeshRenderer3D` on the same entity does not style it | |
| `RigidBody3D` material values, `Velocity3D`, `Joint3D` settings, `BuoyancyZone3D` | Enabling a `Joint3D` that was disabled when the scene loaded; destroying an entity that has a physics body, joint or rope |
| `Zone3D` half-extents and `always_visible`, `Portal3D` `zone_a`/`zone_b`/`width`/`height`/`open`, `ZoneMember3D` `zone`, `Lod3D` `dist_1`/`dist_2`, and the `Transform3D` of any of them | `Lod3D` `mesh_1`/`mesh_2`; adding `Zone3D` to a scene that had none, or giving a scene more than 64 of them |
| `Animator3D` `clip` (a name in the named `.anim3d.json`), `speed`, `loop` and `enabled` | `Animator3D` `skeleton` and `animations` paths |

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
