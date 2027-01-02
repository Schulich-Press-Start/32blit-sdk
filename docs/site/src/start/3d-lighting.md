---
title: Lighting and shadows
order: 130
group: 3D games
summary: The Gouraud, Flat and Unlit lighting modes, directional, point and spot lights, baked light for static geometry, lit billboards, ground shadows, and what each costs.
---

## Lighting modes

Each `MeshRenderer3D` (or, with [[sdk::Renderer3D]], each instance through [[sdk::MeshRenderOptions3D]]) chooses how its faces are lit with `lighting`. Instances that share a mesh can use different modes, and the mode can change on any frame.

| Mode | How it lights | Looks | Use for |
| --- | --- | --- | --- |
| `Gouraud` (default) | Lights each vertex and blends the result across the face. | Smooth on curved models with shared normals; keeps vertex-colour gradients. | Characters, rounded objects, vertex-colour gradients. |
| `Flat` | Lights each face once, with its face normal, from the directional light, the ambient fill and the point lights sampled at the face centre. | Faceted. On flat ground and box shapes it looks almost the same as `Gouraud`. A point light reaches a `Flat` face, but as one step for the whole face instead of a blend across it. | Buildings, terrain, low-poly scenes, and a cheaper setting for everything. |
| `Unlit` | No lighting: faces show texture, material colour and vertex colours as they are. | Even brightness on every side; textured scenes look washed out. | Skies, glowing objects, UI-like geometry, scenes with lighting painted into the textures. |

![One vertex-coloured mesh under Gouraud, Flat and Unlit, left to right](../images/start/3d/lighting-modes.png)

In the editor the mode is the `lighting` dropdown of `MeshRenderer3D`; see [Lighting](../editor/three-d.md#lighting). The tutorial [Import a model and set its lighting](../editor/tutorials/import-model.md) compares the three on one model.

Lit faces that point away from every light are not black: the renderer adds an ambient fill, set by the ambient level below.

## Lights

A scene has at most one enabled directional light. Point lights are unlimited to author: the scene keeps every enabled `Light3D` (see [Light3D](3d-scenes.md#light3d)) and chooses the four that matter for the frame it is about to draw, because the renderer has exactly four point slots. With [[sdk::Renderer3D]], these are [[sdk::Renderer3D::set_directional_light]] and the four slots of [[sdk::Renderer3D::set_point_light]].

- A directional light shines along -Z of its entity's pose, like the sun. Rotate the entity to aim it.
- A point light shines from its position and dims with distance, to half strength at `range` metres. Past `range` it stops.
- `intensity` scales brightness, from 0 to 1000. Colour channels tint the light.
- Lighting is evaluated per vertex (`Gouraud`) or per face (`Flat`), never per pixel. A point light close to a large face with few vertices lights it unevenly; split large faces, or [bake the light](#bake-light-into-textures) if neither the surface nor the light moves.
- **`Gouraud` and `Flat` both respond to point lights; `Unlit` ignores them.** A scene with more than four lamps shades only the four selected for that frame, so the prices below are for four lights reaching the rasterizer, whatever the level authored. A `Flat` face takes one light value from the light sampled at its centre, so a nearby lamp lights the whole face at once; where a lamp has to fade smoothly across a surface, that surface needs `Gouraud`, or smaller faces. Leaving unused point-light slots enabled still costs a little each frame, because the renderer collects them before using or discarding them; set `intensity` to 0 to switch a slot off. On the Miyoo Mini Plus at 1 GHz, four point lights cost **+20.8%** more process CPU than none under `Gouraud` and **+9.3%** under `Flat` (one light alone **+3.1%**, and it changes 10.5% of the frame's pixels); `Unlit` leaves the image byte-identical either way.

To flicker or move a light, write its `Light3D` or `Transform3D` from `update()`. Authoring more than four point lights needs nothing from you: each frame the scene ranks every enabled lamp by the renderer's own falloff, `intensity / (1 + d^2 / range^2)` measured from the closest point of a lamp's `range` sphere to the eye, and sends the four strongest to the renderer. A lamp in a room the player cannot see, or one whose sphere the view volume cannot reach, is not in the running. So a long corridor of torches costs the same as four torches, and `range` competes with `intensity` exactly as it does when the surface is shaded - a wide, dim lamp outranks a bright one whose reach is short.

The four chosen can change between frames, which means a lamp entering or leaving them is a visible change to the shading of a shared wall. Space lamps so a surface is lit by at most four at once if that flicker would read as a bug; a game that needs a fixed set can enable and disable lamps itself, since a disabled lamp never competes.

## Spot lights

A spot light is a cone: a flashlight, a headlight, or a lamp that leaves a pool of light on the floor. The pool is computed for every pixel it touches, so it is round and smooth on any surface, even a wall of two triangles.

![A lamp lights a round pool on a brick floor, and a flashlight shines down the same room](../images/start/3d/spot-lights.png)

In a scene, add a `Light3D` and set `kind` to **Spot**. It shines from its entity along -Z, the way a camera looks. To carry a flashlight, give it a `Parent3D` that names the camera.

| Field | Meaning |
| --- | --- |
| `angle` | Width of the cone in degrees, from 1 to 160. 20 is a narrow beam, 60 a wide lamp. |
| `softness` | How much of the pool fades toward its edge: 0 is a sharp edge, 1 fades from the middle. |
| `range` | Reach in metres. The light fades to nothing there. |
| `intensity`, `r`, `g`, `b`, `enabled` | Brightness, colour and on/off, as for other lights. |

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// "flashlight" is a spot Light3D whose parent is the camera.
void toggle_flashlight(sdk::GameScene &game) {
  sdk::Light3D *flashlight = game.world.get<sdk::Light3D>(game.world.find("flashlight"));
  if(flashlight != nullptr) {
    flashlight->enabled = !flashlight->enabled;
  }
}
```

Without a scene, describe the light with [[sdk::SpotLight3DValue]] and give it to one of the slots of [[sdk::Renderer3D::set_spot_light]] whenever it moves:

```cpp
#include "three_d.hpp"

// Point a flashlight where the camera looks. Call it after moving the camera.
bool hold_flashlight(sdk::Renderer3D &renderer, const sdk::Camera3DValue &camera, sdk::Error3D &error) {
  sdk::SpotLight3DValue light;
  light.position = camera.position;
  light.direction.x = camera.target.x - camera.position.x;
  light.direction.y = camera.target.y - camera.position.y;
  light.direction.z = camera.target.z - camera.position.z;
  light.range = 12;
  light.angle = 35;
  return renderer.set_spot_light(0, light, error);
}
```

What to expect:

- **No shadows.** A spot light shines through walls, and it also lights surfaces that face away from it. Keep `range` short near thin walls. In a level with rooms, a light in a room the player cannot see is not drawn.
- **Four at a time.** Author as many as you like; each frame the four strongest that can reach the view are drawn. They are counted apart from the four point lights.
- **It brightens what is already there.** A surface that is almost black without the light shows little of its texture with it. For a night scene, keep `ambient` at 0.65 or more, or leave a weak directional light on.
- It lights meshes of every lighting mode, `Unlit` and baked ones too, and cutout sprites. A see-through (`Alpha`) sprite or decal takes the light only with `lit` on, and then one value for the whole sprite.
- **Water, particles and beams keep their own colours.** A lamp over water lights what lies under it, which shows through as far as the water's `clarity` allows. Rain, snow, smoke and a [light beam](../editor/three-d.md#light-beams) do not get brighter in the cone.
- Fog covers the light as it covers the surface it falls on. The time of day in `Sky3D` changes the directional light only, so lamps stay on at night.
- For a lamp whose light also shows in the air, put a [`LightBeam3D`](../editor/three-d.md#light-beams) with `forward` on the same entity.
- `Bake light` leaves spot lights out, because they shine on baked surfaces while the game runs.
- With [reprojection](3d-reprojection.md) set to `Always`, a carried flashlight moves only when a new picture is rendered, so it can trail a fast turn for a moment.

The cost grows with the part of the screen the cones cover, not with the number of triangles. On a Miyoo Mini Plus at 1 GHz and 320x240, spot lights added this much to a frame:

| Lights | On one flat wall | In a scene with many edges |
| --- | --- | --- |
| 1 small pool, about 6% of the screen | 0.5 ms | 0.4 ms |
| 4 small pools side by side | 0.9 ms | 1.4 ms |
| 1 large pool, more than half of the screen | 1.4 ms | 1.6 ms |

Lights that shine on the same place each add their own cost.

So plan for **one flashlight, or up to four small lamps**, and keep all pools together under about 40% of the screen. For a flashlight held by a camera with a 60 degree view, an `angle` of 50 or less stays under that; the default is 40. A scene without spot lights pays nothing.

## Ambient light

The ambient fill is sky light from above, brightest on faces that point up and dimmest on faces that point down. Its strength is the ambient level, `Light3D.ambient` on the enabled directional light (0 to 2, default 0.65). It changes on the next frame, like the light's other fields. A scene without an enabled directional light uses 0.65. With [[sdk::Renderer3D]], call [[sdk::Renderer3D::set_ambient]]; a renderer starts at `sdk::default_ambient3d` (0.65).

- 0 turns the fill off: sides that no light reaches go black, for night scenes and caves.
- Above 0.65 brightens shaded sides and flattens the contrast, for overcast or bright cartoon scenes.
- `Unlit` meshes and billboards without `lit` ignore it.

Changing the level costs nothing per frame beyond a comparison.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// Dim the sky fill at dusk; "sun" is the scene's directional light.
void set_dusk(sdk::GameScene &game, bool dusk) {
  sdk::Light3D *sun = game.world.get<sdk::Light3D>(game.world.find("sun"));
  if(sun == nullptr) {
    return;
  }
  if(dusk) {
    sun->ambient = 0.25f;
    sun->intensity = 0.4f;
  } else {
    sun->ambient = sdk::default_ambient3d;
    sun->intensity = 1.0f;
  }
}
```

## Bake light into textures

`Flat` lights a whole face with one value and `Gouraud` only its corners, so a lamp over a large floor tile brightens all of it or none of it. For geometry and lights that never change, bake instead: `blit bake-lights` evaluates the renderer's `Flat` light formula at every texel, softens the edge of each point light, multiplies it into the texture and writes a copy of the scene that draws those meshes `Unlit`. The result is ordinary meshes, materials and PNG files, and lighting costs nothing while the game runs.

In the desktop editor, use **Scene tools... > Bake light...**; see [Bake light](../editor/three-d.md#bake-light). On the command line, run it from the project folder after installing the host tools (`python -m pip install -e tools/blit-tools` in the SDK folder), naming the scene and the entities to bake:

```sh
blit bake-lights scenes/dungeon.scene floor north_wall pillar --shadows
```

This writes `scenes/dungeon_baked.scene` and its files in `assets/baked/`, prints the texture memory used, and leaves the original scene alone. Keep editing the original, and run the command again after moving a light or a wall. Load the baked scene in the game.

| Option | Effect |
| --- | --- |
| `--density 0.5` | Baked texels per texel of the original texture. The default, 1, keeps the original sharpness; 0.5 uses about a quarter of the memory. |
| `--min-density 8` | Fewest texels per metre, so light stays smooth on stretched textures. Untextured surfaces use exactly this. |
| `--budget-kib 1024` | Refuses to write more texture memory than this, and suggests a density that fits. |
| `--sky-light X Y Z R G B STRENGTH AMBIENT` | The sun that a `Sky3D` makes: its direction, colour, strength and ambient light. The editor fills this in for you. Without it, a scene with a `Sky3D` is baked with the light as it is saved, and the command prints a warning. |
| `--shadows` | Hard shadows between the baked entities. It turns `cast_shadows` off on them, so they do not darken the ground twice. |
| `--edge-fade 0.5` | Fades point lights to nothing over this last part of their `range`. The default is 0.5; 0 matches the renderer exactly. |
| `--exclude-light torch` | Leaves out a light that moves, flickers or is switched. Repeat it for more lights. |
| `--dry-run` | Checks the scene and prints the texture memory without writing anything. |

**Matching unbaked surfaces.** The renderer stops a point light at half strength when it reaches `range`, which on a baked surface shows as a hard-edged disc. The default `--edge-fade 0.5` softens that edge, so a baked surface does not match unbaked neighbours in the outer half of a point light's `range`. For an exact match, edge included, use `--edge-fade 0`.

**Memory.** A repeating texture is stored once per repeat, because each repeat has its own light: a 32x32 tile repeated 8 by 8 times becomes 256x256, which is 128 KiB at two bytes per texel (three for cutout textures). Sizes round up to powers of two. Lower `--density` first when a level does not fit. A large baked texture also uses the CPU cache less well than a small repeating one.

**Limits.**

- Static geometry only. Entities with `Motion3D`, a moving `RigidBody3D`, `Animator3D`, `UvScroll3D` or `Lod3D`, or with a moving parent, are refused.
- The pixels hold the light: changing a `Light3D`, or carrying a torch past, does not change a baked surface. Lit characters still respond to every light in the scene.
- No specular highlights or rim light, which depend on the camera. `Gouraud` has both, so a surface that used it looks slightly flatter.
- The material colour, tint and vertex colours are baked in too, and every light counts, not only the strongest four.
- Entities defined in an included scene must be baked from that scene.

## Lit billboards

`Sprite3D` and `Ui3D` are unlit by default. With `lit` set, a billboard takes one light value for its whole rectangle from the scene lights, so it darkens and tints with the scene but has no shading across its surface.

`lit` costs nothing measurable: on a 1,500-triangle scene at 1 GHz, lighting 64 sprites moved renderer process CPU **+0.1%** (wall −0.8%), inside measurement noise. Set it for how the sprite should look. What does cost with sprites is how many pixels they cover, and whether they are `visible` at all - see [3D performance and pitfalls](3d-performance.md#sprites-and-world-ui).

## Ground shadows

The renderer can project meshes onto one horizontal ground plane, lit by the directional light.

1. On the directional `Light3D`, set `cast_shadows`, the plane height `shadow_plane_y` and `shadow_opacity` (0 to 1).
2. On each `MeshRenderer3D` that should cast, set `cast_shadows`. It is off by default.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// Turn ground shadows on or off for the whole scene, for example from a settings menu.
void set_shadows(sdk::GameScene &game, bool enabled) {
  sdk::Light3D *sun = game.world.get<sdk::Light3D>(game.world.find("sun"));
  if(sun != nullptr) {
    sun->cast_shadows = enabled;
  }
}
```

Limits of these shadows:

- They fall only on the one horizontal plane at `shadow_plane_y`. Raised floors, stairs, walls and other objects do not receive them, and an object does not shadow itself. For a character on stairs and platforms, use a [round shadow](#round-shadows).
- Only the directional light casts, and it must point downwards. Point lights and billboards cast no shadows.
- Shadows are dark (black with the given opacity). [[sdk::DirectionalShadow3DValue]] has a `color` for games that use [[sdk::Renderer3D]] directly.
- Meshes and cutout sprites in front still hide the shadow, so a shadow does not draw over a character standing on it.

Shadows have a real cost, and it is larger than it looks. Profiling a private test game's Town and Route scenes on the Miyoo Mini Plus at 1 GHz put planar shadow drawing at 14.8% (Town) to 21.4% (Route) of sampled render time (`docs/3DPerformance.md`, "Lighting, texturing and presentation on the Miyoo at 1 GHz"). The renderer benchmark measures the other side of the same switch: at 1,480 imported triangles, turning `cast_shadows` on for **every** instance costs **+70.9%** renderer process CPU, and a level where everything casts recovers **41.5%** by stopping. So a level that casts everywhere is the expensive case, not a rounding error.

Cost does not track visibility either. In that benchmark the projected shadows were hidden behind the objects casting them - turning them on changed 2 pixels of 76,800 - and the +70.9% was still charged. So set `cast_shadows` only on meshes whose shadow the player actually notices, such as characters, trees and buildings, not on ground tiles or small props, and check that the shadow is visible where you enabled it.

## Round shadows

A round shadow is a soft dark spot under a character or a pickup. It shows where a jump will land, and it
works on stairs, platforms and slopes.

1. Give the floor a `Collider3D`. The shadow falls on colliders, so a floor without one gets no shadow.
2. Select the character and choose **Add Component > RoundShadow3D**.
3. Move the character around in the 3D view. The shadow follows at once.

| Field | Default | Meaning |
| --- | --- | --- |
| `visible` | true | Draw the shadow. |
| `radius` | 0.5 | Size from the middle to the edge, in metres. It grows with the entity's scale. |
| `opacity` | 0.5 | How dark the middle is, from 0 to 1. |
| `max_height` | 4 | Height above the floor where the shadow is gone, in metres. |
| `feet_y` | 0 | Height of the model's lowest point above the entity's position. Use -0.5 for a ball 1 metre wide. |
| `collision_mask` | all | The [collision categories](../editor/entities.md#collision-categories) the shadow falls on. |

What to expect:

- **On a slope** the shadow lies flat against the surface.
- **In the air** it fades with height and is gone at `max_height`.
- **At a ledge** the part that would hang in the air is not drawn. Once the middle has passed the edge, the
  shadow drops to the floor below and is paler there.
- **Over a gap** deeper than `max_height`, or with no collider below, there is no shadow.
- The character's own collider is ignored, and so is any collider its feet are inside, such as a hit box.
- A character that goes limp with `Ragdoll3D` takes its shadow along.
- Fog, water, fire, smoke and rain cover the shadow, like they cover the floor.
- While [reprojection](3d-reprojection.md) warps frames, the shadow moves with the floor. A sprite that is
  drawn after the warp can be slightly ahead of its shadow when it moves fast.
- It needs no light, does not follow the sun, and ignores the shape of the model. For a real outline on a
  flat floor, use ground shadows. Using both for one character makes the floor twice as dark.

A scene can have 32 of them. Each shadow in view asks the level once per frame what is below it.

Without a scene, [[sdk::Renderer3D::set_round_shadows]] takes the shadows to draw, and
[[sdk::find_round_shadow3d]] works one out from your own answer to "what is below this point":
[Round shadows in code](../api/three_d.md#round-shadows).

## What lighting costs

Measured on the Miyoo Mini Plus at 1 GHz, 320x240, on a private test game's Town and Route scenes with their textures, shadows and presenter, over 256 frame intervals per row (`docs/3DPerformance.md`). The rate is completed frames per second with the display flip pacing the output, not a guaranteed display rate:

| Scene | Gouraud textured | Flat textured | Unlit textured | Gouraud untextured | Flat untextured |
| --- | ---: | ---: | ---: | ---: | ---: |
| Town | 54.3 fps | 58.9 fps | 59.5 fps | 59.7 fps | 59.7 fps |
| Route | 31.8 fps | 34.2 fps | 35.1 fps | 38.9 fps | 53.4 fps |

On this scene, switching from `Gouraud` to `Flat` changed the image only slightly (mean channel difference 1.7 to 3.2 levels) and gained 7.5% to 8.5% frame rate. `Unlit` gained a little more but looked washed out. Texturing was the largest cost on the heavier Route scene. These are short samples on one device, with no thermal or T113 measurement.

The procedural renderer benchmark gives the same picture in isolation: on the Miyoo at 1 GHz, Flat untextured rendered in 41% to 44% of the Gouraud untextured time, and Flat textured in 75% to 79% of the Gouraud textured time. Desktop numbers for the same benchmark are in [What lighting costs](../api/three_d.md#what-lighting-costs).
