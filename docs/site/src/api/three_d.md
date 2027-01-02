---
title: 3D renderer
order: 80
summary: Renderer3D, meshes, materials, textures, lighting, billboards, 3D physics and saved 3D scenes.
---

The 3D library is a software renderer and a CPU physics world. It draws into an ordinary RGB565 [[blit::Surface]], so you can draw 2D text and sprites on top of the 3D image afterwards. It is optional: link it only in games that use it.

| Header | What it gives you |
| --- | --- |
| `three_d.hpp` | [[sdk::Renderer3D]] and its value types: meshes, textures, instances, billboards, camera and lights |
| `particles_3d.hpp` | [[sdk::ParticleEffect3D]]: fire, smoke, sparks, steam, explosions and your own [particle effects](../start/3d-particles.md#without-a-scene) |
| `physics_3d.hpp` | [[sdk::Physics3D]]: rigid bodies, joints, ropes and water volumes |
| `affine_3d.hpp`, `billboard_math.hpp`, `vec3d_math.hpp` | Small math helpers for poses, picking rays and culling |
| `scene_3d_game.hpp` (game scene library) | `GameScene3D`, which loads and runs 3D scenes saved by the editor |

In CMake, load the component with `find_package(32BLIT CONFIG REQUIRED COMPONENTS ThreeD)` and link `Blit3D`. A saved-scene game made with `blit_scene_game(game THREE_D SOURCES game.cpp)` gets the 3D library and the scene adapter automatically. Your own code stays C++17.

This page is the reference for the renderer and physics. The **3D games** guides in Getting started explain how to build a game with them: [3D scenes in code](../start/3d-scenes.md), [Materials, textures and vertex colours](../start/3d-materials.md), [Sprites, billboards and world UI](../start/3d-billboards.md), [3D physics](../start/3d-physics.md), [Lighting and shadows](../start/3d-lighting.md), [3D performance and pitfalls](../start/3d-performance.md) and [3D reprojection](../start/3d-reprojection.md).

## Coordinates and units

3D space is right-handed with Y up. One unit is one metre. A pose ([[sdk::Transform3DValue]]) is a position, a rotation quaternion stored as `rotation_x`, `rotation_y`, `rotation_z`, `rotation_w`, and a scale per axis. The default quaternion (0, 0, 0, 1) means no rotation. The renderer normalises the quaternion for you, but it must be finite and not all zero, and the scale must be positive.

## The renderer session

[[sdk::Renderer3D]] is a session that owns every mesh, texture, instance and billboard you create. Its rules:

- Only one renderer can exist in a program at a time. A second [[sdk::Renderer3D::create]] fails with `Error3D::SessionActive`.
- All limits are fixed when you create it, in [[sdk::Config3D]]: the most meshes, textures, instances and billboards, and `resource_budget_bytes`, the bytes of copied geometry and texture data it may hold. The budget is not the renderer's total memory use: its frame buffers and per-instance caches come on top.
- Call it from one thread only.
- Every call that can fail takes an `sdk::Error3D&`. On success it is set to `None`. On failure the call returns `false` (or an empty handle) and, unless its documentation says otherwise, changes nothing. [[sdk::error_text]] turns an error into a sentence for the log.
- Resources are referred to by handles ([[sdk::Mesh3D]], [[sdk::Texture3D]], [[sdk::Instance3D]], [[sdk::Billboard3D]]). A handle tests `false` when empty. Destroying a resource makes every copy of its handle stale, and stale handles are rejected with `InvalidHandle`.
- A mesh or texture that an instance or billboard still uses cannot be destroyed (`ResourceInUse`). Destroy the users first.
- [[sdk::Renderer3D::clear]] removes everything and keeps the session. Destroying the renderer ends the session, so another one can be created.

Call [[sdk::set_screen_mode_3d]] in `init()` to switch the screen to RGB565 at the compiled 3D screen size. It returns `false` (and logs why) if the device cannot provide that screen.

## A first scene

This game draws one lit, spinning cube. The vertex list gives every face its own four corners, so each face has its own normal and texture coordinates.

```cpp
#include "three_d.hpp"
#include <cmath>
#include <memory>

std::unique_ptr<sdk::Renderer3D> renderer;
sdk::Instance3D cube;
sdk::Error3D error = sdk::Error3D::None;

const sdk::Vertex3D cube_vertices[24] = {
  {{-.5f, -.5f, -.5f}, {0, 0, -1}, 0, 1}, {{-.5f, .5f, -.5f}, {0, 0, -1}, 0, 0},
  {{.5f, .5f, -.5f}, {0, 0, -1}, 1, 0}, {{.5f, -.5f, -.5f}, {0, 0, -1}, 1, 1},
  {{.5f, -.5f, .5f}, {0, 0, 1}, 0, 1}, {{.5f, .5f, .5f}, {0, 0, 1}, 0, 0},
  {{-.5f, .5f, .5f}, {0, 0, 1}, 1, 0}, {{-.5f, -.5f, .5f}, {0, 0, 1}, 1, 1},
  {{-.5f, -.5f, .5f}, {-1, 0, 0}, 0, 1}, {{-.5f, .5f, .5f}, {-1, 0, 0}, 0, 0},
  {{-.5f, .5f, -.5f}, {-1, 0, 0}, 1, 0}, {{-.5f, -.5f, -.5f}, {-1, 0, 0}, 1, 1},
  {{.5f, -.5f, -.5f}, {1, 0, 0}, 0, 1}, {{.5f, .5f, -.5f}, {1, 0, 0}, 0, 0},
  {{.5f, .5f, .5f}, {1, 0, 0}, 1, 0}, {{.5f, -.5f, .5f}, {1, 0, 0}, 1, 1},
  {{-.5f, .5f, -.5f}, {0, 1, 0}, 0, 1}, {{-.5f, .5f, .5f}, {0, 1, 0}, 0, 0},
  {{.5f, .5f, .5f}, {0, 1, 0}, 1, 0}, {{.5f, .5f, -.5f}, {0, 1, 0}, 1, 1},
  {{-.5f, -.5f, .5f}, {0, -1, 0}, 0, 1}, {{-.5f, -.5f, -.5f}, {0, -1, 0}, 0, 0},
  {{.5f, -.5f, -.5f}, {0, -1, 0}, 1, 0}, {{.5f, -.5f, .5f}, {0, -1, 0}, 1, 1}
};
const uint32_t cube_indices[36] = {
  0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7, 8, 9, 10, 8, 10, 11,
  12, 13, 14, 12, 14, 15, 16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23
};

bool create_scene() {
  sdk::Config3D config;
  config.max_meshes = 1;
  config.max_textures = 1;
  config.max_instances = 1;
  config.max_billboards = 0;
  config.resource_budget_bytes = 8 * 1024;
  renderer = sdk::Renderer3D::create(config, error);
  if(!renderer) {
    return false;
  }

  sdk::Mesh3DView view;
  view.vertices = cube_vertices;
  view.vertex_count = 24;
  view.indices = cube_indices;
  view.index_count = 36;
  sdk::Mesh3D mesh = renderer->create_mesh(view, error);
  if(!mesh) {
    return false;
  }

  // An empty texture handle draws the cube untextured, in the material colour.
  cube = renderer->create_instance(mesh, sdk::Texture3D{}, error);
  if(!cube) {
    return false;
  }
  if(!renderer->set_material(cube, sdk::Texture3D{}, {230, 160, 60}, error)) {
    return false;
  }

  sdk::Camera3DValue camera;
  camera.position = {2, 1.5f, -3};
  camera.target = {0, 0, 0};
  if(!renderer->set_camera(camera, error)) {
    return false;
  }
  return renderer->set_directional_light({-.4f, -1, .5f}, {255, 255, 240}, 1, error);
}

bool spin_cube(uint32_t time) {
  float angle = float(time) * 0.001f;
  sdk::Transform3DValue pose;
  pose.rotation_y = std::sin(angle * 0.5f);
  pose.rotation_w = std::cos(angle * 0.5f);
  return renderer->set_transform(cube, pose, error);
}

void init() {
  if(!sdk::set_screen_mode_3d()) {
    return;
  }
  if(!create_scene()) {
    blit::log("3D setup failed: %s", sdk::error_text(error));
    renderer.reset();
  }
}

void update(uint32_t time) {
  if(renderer) {
    spin_cube(time);
  }
}

void render(uint32_t time) {
  if(!renderer || !renderer->render(blit::screen, error)) {
    blit::screen.pen = blit::Pen(0, 0, 0);
    blit::screen.clear();
    return;
  }
  // 2D drawing goes on top of the finished 3D image.
  blit::screen.pen = blit::Pen(255, 255, 255);
  blit::screen.text("Cube", blit::minimal_font, blit::Point(4, 4));
}
```

`libs/three_d/example/game.cpp` in the SDK is a longer example with a texture, a floor and a moving point light.

## Render size

The render size is fixed when the game is compiled, and a running game cannot change it. The supported sizes are 160x120, 320x240, 480x272 and 640x480, chosen with the CMake variables `BLIT3D_WIDTH` and `BLIT3D_HEIGHT`. [[sdk::Renderer3D::render_width]] and [[sdk::Renderer3D::render_height]] return the compiled render size. In a build with a [guard band](../start/resolution.md#guard-band) for reprojection (`BLIT3D_GUARD_BAND`) that is larger than the screen, 352x264 for a 320x240 screen at 16 columns, and [[sdk::Renderer3D::screen_width]] and [[sdk::Renderer3D::screen_height]] give the screen size. With an [output scale](../start/resolution.md#output-scale) of 2 (`BLIT3D_OUTPUT_SCALE`) the screen is twice the 3D size in each direction; [[sdk::Renderer3D::output_scale]] returns the factor. [Resolution and scaling](../start/resolution.md) covers choosing a size and how each port fits it to the display.

[[sdk::Renderer3D::render]] needs an RGB565 surface of exactly the render size. In a build with an output scale, render to a surface of your own and enlarge it to the screen with [[sdk::upscale3d]]; scenes do this for you. It clears the surface to `Config3D::clear_color`, draws, and ignores the surface's clip rectangle. Larger sizes cost more renderer memory outside the resource budget, and more time per frame. The 32blit handheld supports only 160x120 and 320x240.

An editor project stores its size in `blit-project.json` as `"render3d": {"width": 480, "height": 272}`, set from **File > Project Rendering > 3D Resolution** ([Projects](../editor/projects.md#project-rendering)). The saved choice overrides the CMake values when the project is built. On the desktop, the game opens with a panel that fits this size.

> Note: The editor itself switches between all four sizes while it runs (**View > Viewport resolution**). To do that it compiles the renderer once per size, setting `BLIT3D_RENDER_VARIANTS` in CMake. Each copy places its size-dependent declarations in its own inline namespace through the `BLIT3D_VARIANT_BEGIN` and `BLIT3D_VARIANT_END` macros in `render_variant.hpp`. This is for the editor only. A game builds one size, the macros expand to nothing, and you never write them.

## Meshes

A mesh is a triangle list. [[sdk::Mesh3DView]] points at your arrays, and [[sdk::Renderer3D::create_mesh]] copies them, so the arrays can be temporary.

- [[sdk::Vertex3D]] holds a position, a normal and texture coordinates `u`, `v`. A `u`, `v` range of 0 to 1 covers the texture once; coordinates outside that range repeat it.
- `indices` lists three vertex numbers per triangle, so `index_count` must be a multiple of three.
- Give a corner shared by faces with different normals one vertex per face, as in the cube above. Otherwise the lighting is smoothed across the edge.
- By default both sides of a triangle are drawn. Set `double_sided` to `false` in the render options to skip back faces; this only works when all triangles are wound the same way.

### Vertex colours

`Mesh3DView::colors` optionally points at one [[sdk::Color3D]] per vertex. Each vertex colour multiplies the instance colour. With Gouraud lighting the colours blend smoothly across each face. With Flat and Unlit lighting each face takes the average of its three corner colours. A mesh without colours costs nothing extra; a coloured mesh costs three bytes per index in the resource budget. If a face is one solid colour, a separate mesh (or material) for it is cheaper than vertex colours. An instance can ignore its mesh's colours (draw them as white) with `MeshRenderOptions3D::vertex_colors`.

### Meshes that change shape

A normal mesh is frozen when it is created: only the instance transform moves it. [[sdk::Renderer3D::create_dynamic_mesh]] makes a mesh whose **positions and normals you can replace every frame**, for CPU-skinned characters and other deforming geometry. [[sdk::Renderer3D::update_dynamic_mesh]] writes new positions and normals into the mesh's own storage: it never allocates, never re-reads a file, and needs no destroy/recreate.

- The handle still names one mesh, so every instance showing it draws the new shape from the next frame; live instances and their ground-shadow caches are invalidated for you.
- Topology is fixed. The triangle list, the vertex count and the texture coordinates stay as created; `update_dynamic_mesh` refuses a `vertex_count` that is not the one the mesh was created with.
- Vertex colours stay as created too. Normals follow the vertices, which is what lighting needs after a blend.
- A dynamic mesh is validated like a static one, and its storage is counted in `stats().resource_bytes` at creation.
- Each chunk keeps a bounding box that follows the pose, so the renderer still culls chunks outside the view. What a dynamic mesh does not get is the vendor's per-chunk back-facing cone cull, which is built once from a fixed surface set and would be wrong for a deforming one.
- Positions must stay finite; a deformed mesh whose bounds grow re-quantises against the box its new vertices actually occupy, so precision follows the shape rather than a guess made at load. The bounding volume for culling is finished from that same box: the update never walks the mesh a second time.

```cpp
#include "three_d.hpp"

// Call this once, with the vertices in their rest pose.
sdk::Mesh3D create_actor(sdk::Renderer3D &renderer, const sdk::Mesh3DView &rest_view, sdk::Error3D &error) {
  return renderer.create_dynamic_mesh(rest_view, error);
}

// Call this each frame, after blending the pose on the CPU.
bool update_actor(sdk::Renderer3D &renderer, sdk::Mesh3D actor, const sdk::Vec3D *pose_positions,
                  const sdk::Vec3D *pose_normals, size_t vertex_count, sdk::Error3D &error) {
  return renderer.update_dynamic_mesh(actor, pose_positions, pose_normals, vertex_count, error);
}
```

### Playing skeletal animation without a scene

[[sdk::SkeletonPlayer3D]] in `skeleton_3d.hpp` plays clips on a skeleton and gives you the matrices that move a dynamic mesh. It is what [Animator3D](../start/3d-scenes.md#animating-a-mesh-animator3d) uses, so fades and the upper body work the same. It allocates nothing after its clips are loaded; keep the bones and clips in place while they play.

```cpp
#include "skeleton_3d.hpp"
#include "three_d.hpp"

const size_t bone_count = 20;
const size_t vertex_count = 600;
const int spine = 1; // the bone where the upper body starts

// Filled once while loading: bones with inverse_bind and has_inverse_bind set, and the clips.
sdk::SkeletonBone3D bones[bone_count];
sdk::AnimationClip3D idle, run;
sdk::SkeletonPlayer3D player;

// The mesh in its rest pose, also filled while loading: two bones for each vertex, and the share of the first.
sdk::Vec3D rest_position[vertex_count], rest_normal[vertex_count];
unsigned bone_a[vertex_count], bone_b[vertex_count];
float weight_a[vertex_count];

// The mesh in the pose on show. actor comes from create_dynamic_mesh.
sdk::Vec3D position[vertex_count], normal[vertex_count];
sdk::Mesh3D actor;

void play_footstep(); // your own function

void load_character() {
  player.set_skeleton(bones, bone_count);
  player.set_upper_body(spine);
  player.play(sdk::AnimationPart3D::Body, &idle);
}

void start_running() {
  sdk::ClipPlayback3D playback;
  playback.fade_seconds = 0.2f;
  player.play(sdk::AnimationPart3D::Body, &run, playback);
}

void update_character() {
  player.begin_update();
  player.advance(0.01f);
  if(player.state(sdk::AnimationPart3D::Body).passed(0.15f)) play_footstep();
}

void draw_character(sdk::Renderer3D &renderer, sdk::Error3D &error) {
  sdk::Affine3D palette[bone_count];
  if(!player.palette(sdk::Affine3D{}, palette)) return;
  for(size_t i = 0; i < vertex_count; ++i)
    sdk::skin_vertex3d(palette, bone_a[i], bone_b[i], weight_a[i], rest_position[i], rest_normal[i], position[i], normal[i]);
  renderer.update_dynamic_mesh(actor, position, normal, vertex_count, error);
}
```

Play a clip on `AnimationPart3D::UpperBody` to lay it over the body, and play `nullptr` there, with a fade, to drop it again. `version()` stays the same while the pose does, so a character that stands still needs no new vertices.

## Textures and materials

[[sdk::Texture3DView]] describes a texture for [[sdk::Renderer3D::create_texture]], which copies it.

- Pixels are SDK RGB565: red in the low five bits, blue in the high five bits.
- Width and height must be powers of two, at most 2048.
- `alpha` optionally adds an 8-bit coverage value per pixel. Meshes discard coverage below 128; billboards use their chosen blend mode and cutoff. Without alpha a texture costs two bytes per pixel, with alpha three.
- [[sdk::Renderer3D::update_texture]] replaces the pixels of a texture with new ones of the same size (and the same alpha choice) without allocating, which suits animated textures.

An instance is a mesh placed in the world. [[sdk::Renderer3D::create_instance]] takes a mesh and a texture (an empty texture handle draws untextured geometry). [[sdk::Renderer3D::set_material]] changes the texture and the colour the texture is multiplied by, at any time and without allocating. Many instances can share one mesh and one texture. [Changing materials at runtime](../start/3d-materials.md#changing-materials-at-runtime) compares what a `Renderer3D` game and a saved-scene game can change.

Place an instance with [[sdk::Renderer3D::set_transform]], or with [[sdk::Renderer3D::set_affine_transform]] when you already have a matrix (for example a parent and child combined with `affine3d_multiply`). The matrix helpers in `affine_3d.hpp` are [[sdk::affine3d]], [[sdk::affine3d_multiply]], [[sdk::affine3d_point]], [[sdk::affine3d_vector]] and [[sdk::affine3d_inverse]].

## Camera and lights

[[sdk::Camera3DValue]] is a look-at camera: `position`, `target` and `up`, a vertical field of view in degrees and near and far clip distances. [[sdk::Renderer3D::set_camera]] rejects a camera it cannot use instead of adjusting it: the view direction must not be zero, `up` must not be parallel to it, the field of view must be 1 to 179 degrees, `near_plane` at least 0.001 and `far_plane` at least `near_plane` + 0.1. `aspect_ratio` 0 uses the render size's own aspect. Another value changes only the projection, for a display that stretches the image.

`projection` [[sdk::Projection3D]] `Flat` makes the camera orthographic: everything keeps its size whatever its distance, for side views, maps seen from above and isometric scenes. `view_height` then sets how many world units fit between the top and bottom of the picture. Moving the camera back changes nothing but what lies between `near_plane` and `far_plane`, so put it where nothing is cut off. Everything is drawn except water, which is left out for now. The sky is a backdrop seen through a lens of `fov_degrees`, because along parallel rays it would be one colour, and weather falls in front of everything. Fog gathers evenly with distance, so halfway between `start` and `end` there is less of it than in a perspective view. Textures are mapped exactly in this view with the cheaper affine method, whatever `texture_mapping` says.

There is one directional light ([[sdk::Renderer3D::set_directional_light]]) and four point-light slots ([[sdk::Renderer3D::set_point_light]], slots 0 to 3). A point light with intensity 0 switches that slot off. [[sdk::Renderer3D::set_ambient]] sets the ambient fill on lit faces, 0 to 2, starting at `sdk::default_ambient3d` (0.65); see [Ambient light](../start/3d-lighting.md#ambient-light).

[[sdk::Renderer3D::set_spot_light]] adds up to `sdk::max_spot_lights3d` (4) cones of light, each described by an [[sdk::SpotLight3DValue]]: position, direction, colour, range, intensity, cone angle and softness. Their light is added to the finished picture, pixel by pixel, so it is smooth on large faces and works with every lighting mode. They cast no shadows. Every slot starts switched off, and an intensity of 0 switches one off again. [Spot lights](../start/3d-lighting.md#spot-lights) has an example.

#### Lighting modes

`Flat` is much cheaper than `Gouraud` and is usually the right choice for static geometry. It lights each face once, from the directional light, the ambient fill **and** the point lights, using the face's own centre as the sample point, so a point light fades across a `Flat` face in one step rather than blending. `Unlit` ignores both lights. Because `Flat` samples once per face, a lamp close to a large face lights the whole face at once; if you need that lamp to fade across the face, the surface has to be in `Gouraud` or split into smaller faces. `Unlit` still collects point lights before skipping shading, so switch unused slots off with intensity 0 rather than leaving them lit. Measured on the Miyoo Mini Plus at 1 GHz on 1,480 imported triangles: `Gouraud` with four point lights costs **+20.8%** process CPU over `Gouraud` with none, `Flat` with four lights **+9.3%** over `Flat` with none, and one light alone **+3.1%** while changing 8,064 of 76,800 pixels (10.5% of the frame). An earlier build ignored `LIGHT_POINT` under `Flat` entirely, so lamps were invisible there and cost only collection; that gap is closed, which means any existing `Flat` scene with a point light now renders differently. See [What lighting costs](#what-lighting-costs) and `docs/3DPerformance.md`, "A Nintendo DS triangle budget at one gigahertz".

### Ground shadows

The renderer can project instances onto one horizontal ground plane. Turn it on with [[sdk::Renderer3D::set_directional_shadows]] and choose which instances cast with [[sdk::Renderer3D::set_cast_shadows]] (off by default). The directional light must point downwards. These are flat projected shadows: there are no shadows on raised surfaces, from point lights, or from billboards.

Casting is expensive and the price is not proportional to what you can see. With every instance casting, ground shadows cost **+70.9%** renderer process CPU at 1,480 imported triangles on a Miyoo Mini Plus at 1 GHz, and in that measurement the projected shadows were hidden behind the casting geometry (2 pixels of 76,800 changed) while the cost was still charged. `Stats3D::submitted_triangles` does not count shadow triangles, so a per-triangle figure will not show them either: compare total render time. Enable `cast_shadows` per mesh and confirm the shadow is visible.

### Round shadows

[[sdk::Renderer3D::set_round_shadows]] draws soft round spots on surfaces: one [[sdk::RoundShadow3DValue]] each, with a centre, the direction the surface faces, a radius and a darkness. They stay until the next call. A shadow darkens only pixels that lie on its own surface, so it stops at the edge of a step and never covers the character standing in it. `Config3D::max_round_shadows` is the limit, 32 by default.

[[sdk::find_round_shadow3d]] in `round_shadow_3d.hpp` places one under an object. You answer one question: what is straight below this point?

```cpp
#include "round_shadow_3d.hpp"

// Your own function: the level of this game is a grid of blocks with flat tops.
float block_height(float x, float z);

bool block_below(sdk::Vec3D origin, float distance, sdk::RoundShadowGround3D &ground) {
  const float top = block_height(origin.x, origin.z);
  if(top > origin.y || origin.y - top > distance) return false;
  ground.point = {origin.x, top, origin.z};
  return true;
}

void place_shadow(sdk::Renderer3D &renderer, sdk::Vec3D feet, sdk::Error3D &error) {
  sdk::RoundShadowStyle3D style;
  sdk::RoundShadow3DValue shadow;
  const bool found = sdk::find_round_shadow3d(feet, style, block_below, shadow);
  renderer.set_round_shadows(&shadow, found ? 1 : 0, error);
}
```

It returns false over a gap deeper than `style.max_height` and with nothing below. Saved scenes use the [RoundShadow3D component](../start/3d-lighting.md#round-shadows), which asks the scene's colliders.

## Lighting, texture mapping and filtering

Each instance has its own [[sdk::MeshRenderOptions3D]], set with [[sdk::Renderer3D::set_render_options]]. Instances that share a mesh can use different options.

| Option | Values | Effect |
| --- | --- | --- |
| `lighting` | `Gouraud` (default), `Flat`, `Unlit` | Gouraud lights each vertex and blends across the face. Flat lights each face once, from the directional light and the point lights sampled at the face centre. Unlit skips lighting: faces show the material colour and texture as they are, and ignore both lights (see [Lighting modes](#lighting-modes)). |
| `texture_mapping` | `Perspective` (default), `Affine` | Affine skips the perspective correction. It is cheaper - 11.2% less renderer CPU on a 1,480-triangle imported model at 320x240 on the Miyoo Mini Plus - but textures on large faces near the camera visibly bend. |
| `filter` | `Nearest` (default), `PixelArt` | PixelArt keeps each texel a solid block but blends the screen pixels that fall on a texel edge, so magnified pixel art keeps even proportions as it moves. |
| `double_sided` | `true` (default), `false` | `false` skips triangles facing away from the camera, which is a large saving on closed models. It changes the image wherever an inside face was visible, and it removes faces outright on genuinely two-sided or open geometry (flat planes seen from behind, ribbons, cards, leaves) and on inconsistently wound assets, so check the picture after switching it. |
| `vertex_colors` | `true` (default), `false` | `false` draws the mesh's vertex colours as white, at the cost of an uncoloured mesh. On a real imported model the colour stream itself measured no measurable cost (-0.4% renderer process CPU under `Flat`, -0.1% under `Unlit`), so leave this on unless you want the colours off. |
| `reflection` | A [[sdk::Reflection3DValue]]; empty by default | Shiny metal. `picture` comes from [[sdk::Renderer3D::create_reflection]], `strength` mixes it with the instance's own colour and texture, and `tint` colours it. See [Shiny metal](../start/3d-materials.md#shiny-metal). |
| `held_in_front` | `false` (default), `true` | For what the player holds in front of a perspective camera. The instance is drawn first and the world never covers it, even where a wall is nearer. Its place stays the same for light, fog, shadows and the near plane. [[sdk::Billboard3DValue]] and the three particle values have the same field. In [[sdk::Renderer3D::depth_capture]] the highest bit marks the pixels where something held shows. |

Mesh textures repeat at their edges. If you pack several images into one texture atlas, leave padding around each image, because filtering near a UV edge can read the neighbouring image.

### What lighting costs

Lighting is a quality setting you can trade for speed. The SDK's procedural renderer benchmark (`blit_renderer_bench`, described in `docs/3DPerformance.md`) measured these desktop render times at 320x240 with a moving camera. Each value is the median of five runs.

| Cubes | Path | Median render time |
| ---: | --- | ---: |
| 64 | Gouraud, untextured | 1134.5 us |
| 64 | Flat, untextured | 576.8 us |
| 64 | Gouraud, textured | 1767.4 us |
| 64 | Flat, textured | 1356.6 us |
| 512 | Gouraud, untextured | 7681.1 us |
| 512 | Flat, untextured | 3836.8 us |
| 512 | Gouraud, textured | 10800.6 us |
| 512 | Flat, textured | 7865.8 us |

On this benchmark Flat untextured takes about half the time of Gouraud untextured, and Flat textured about three quarters of Gouraud textured. Vertex colours added about 1% to Gouraud untextured and Flat paths, and about 12% to Gouraud textured.

The same benchmark on a Miyoo Mini Plus at 1 GHz measures all three modes on a real imported model as well as on generated cubes. `Unlit` does less work than `Flat`, but how much less depends on the rest of your settings: on the model at 1,480 triangles with back-face culling already on, `Flat` to `Unlit` is only **8.9%** of renderer process CPU, while at 2,560 and 20,480 triangles with the default double-sided drawing it is 14.1% and 16.4%. Vertex colours on that same imported model cost **nothing measurable** (+0.4% under `Flat`, +1.0% under `Unlit`, ten passes), so the reason to bake vertex colours is to be allowed to use `Unlit`, not to save the cost of the colour stream; on generated cubes the stream measured +4.7% to +5.4%, which did not reproduce on the model. Full tables, with the option combinations each number was taken at, are under "A Nintendo DS triangle budget at one gigahertz" in `docs/3DPerformance.md` in the SDK repository. These are renderer-only numbers on one device, not displayed frame rates and not T113-S3 evidence; measure your own game on its target device.

## Billboards

A billboard is a textured rectangle that can turn to face the camera, used for trees, characters and particles in a 3D world. Create one with [[sdk::Renderer3D::create_billboard]] and set its anchor pose and appearance with [[sdk::Renderer3D::set_billboard]].

[[sdk::Billboard3DValue]] controls the look:

- `mode`: `Fixed` keeps the pose's orientation, `AxialY` turns around the world Y axis and stays upright (the default), `Camera` faces the camera fully.
- `width` and `height` in world units, and a pivot as a fraction of the size. The default pivot (0.5, 0) is the bottom centre, so the anchor sits at the feet.
- `source_x`, `source_y`, `source_width`, `source_height` pick a rectangle of the texture, for sprite sheets.
- `blend`: `Cutout` draws texels whose coverage is at least `alpha_cutoff` and discards the rest; `Alpha` blends. Cutout billboards hide what is behind them like meshes. Alpha billboards are drawn after everything else, sorted by distance, so two alpha billboards that cross can sort wrongly.
- `color` tint, `opacity`, `lit`, `visible`, `flip_x`, `filter`, and `clip_bottom`, which cuts a fraction off the bottom (for example a character standing in water).

```cpp
#include "three_d.hpp"
#include "affine_3d.hpp"

bool place_tree(sdk::Renderer3D &renderer, sdk::Texture3D tree_texture,
                sdk::Billboard3D &tree, sdk::Error3D &error) {
  tree = renderer.create_billboard(tree_texture, error);
  if(!tree) {
    return false;
  }
  sdk::Transform3DValue pose;
  pose.position = {2, 0, 1};

  sdk::Billboard3DValue look;
  look.mode = sdk::BillboardMode3D::AxialY;
  look.width = 1.5f;
  look.height = 3;
  look.blend = sdk::BillboardBlend3D::Cutout;
  return renderer.set_billboard(tree, sdk::affine3d(pose), look, error);
}
```

In saved scenes you do not create billboards yourself: the `Sprite3D` component draws an animated sprite clip as a billboard, and `Ui3D` shows a `.ui.json` layout on a rectangle in the world (see [Saved 3D scenes](#saved-3d-scenes)).

## Drawing part of the scene

[[sdk::Renderer3D::render]] draws every instance and billboard. [[sdk::Renderer3D::render_instances]] draws only the instances in a list, and [[sdk::Renderer3D::render_scene]] draws a list of instances and a list of billboards. These suit several views of one session, such as a preview window. [[sdk::Renderer3D::stats]] reports live resource counts, budget use and the triangles sent by the last render.

For picking, [[sdk::camera_ray3d]] turns a screen pixel into a world ray, [[sdk::ray_triangle3d]] tests it against a triangle, and [[sdk::billboard_corners3d]] returns the corners a billboard is drawn at.

## Mesh and material files

The editor imports OBJ, glTF and FBX models into two JSON files. A game using saved scenes loads them for you; the format matters when you write or check the files yourself.

A `.mesh.json` file (version 1) holds the vertices as `[x, y, z, nx, ny, nz, u, v]` lists and one or more primitives. Each primitive has a triangle-list `indices` array, an optional `name`, and an optional project-relative `material` path. The optional `colors` array holds one `[r, g, b]` triple (0 to 255) per vertex, in vertex order; any other length is rejected.

```json
{
  "version": 1,
  "vertices": [
    [0, 0, 0, 0, 1, 0, 0, 0],
    [1, 0, 0, 0, 1, 0, 1, 0],
    [0, 0, 1, 0, 1, 0, 0, 1]
  ],
  "colors": [[255, 255, 255], [255, 200, 120], [120, 200, 255]],
  "primitives": [
    {"name": "floor", "indices": [0, 2, 1], "material": "assets/materials/grass.material.json"}
  ]
}
```

Limits: 3 to 65535 vertices, 1 to 64 primitives and at most 196605 indices in total. Indices must be in range, triangles must not be degenerate, and normals must be finite and not zero.

A `.material.json` file (version 1) has an optional `color` (`[r, g, b]`, 0 to 255) and an optional `texture` path to a PNG or JPEG. A material without a texture draws untextured. Material textures must have power-of-two sizes up to 2048x2048. PNG alpha below 128 cuts holes in the mesh. All paths are relative to the project folder.

## Physics

[[sdk::Physics3D]] is a CPU physics world. It does not need a renderer, so you can use it alone. Its storage is reserved when it is created; after that, updates do not allocate.

[[sdk::PhysicsConfig3D]] sets the limits (at most 48 bodies, 24 constraints and 64 ropes), the fixed step in seconds and gravity. [[sdk::Physics3D::update]] takes the elapsed seconds, runs as many whole fixed steps as fit, and keeps the remainder for next time. It rejects a backlog of more than 16 steps.

### Bodies and shapes

[[sdk::PhysicsBodyDesc3D]] describes a body:

| Field | Meaning |
| --- | --- |
| `mode` | `Static` never moves, `Dynamic` is simulated, `Kinematic` moves to targets you set with [[sdk::Physics3D::set_kinematic_target]] |
| `shape` | `Box` (`size` is the full size), `Sphere` (`radius`), `Capsule` and `Cylinder` along Y (`radius`, `half_height`), or `Convex` (4 to 32 `convex_points`) |
| `offset` | Collider centre relative to the body origin |
| `mass`, `friction`, `restitution` | Material; restitution 0 does not bounce |
| `linear_damping`, `angular_damping`, `gravity_scale` | Slowing and gravity per body |
| `can_sleep`, `trigger` | Sleeping when at rest; a trigger reports contacts without colliding |

Move dynamic bodies with impulses ([[sdk::Physics3D::apply_impulse]], [[sdk::Physics3D::apply_impulse_at]]), forces ([[sdk::Physics3D::apply_force]], which apply during the next step only), or [[sdk::Physics3D::set_velocity]]. Read the result with [[sdk::Physics3D::body_state]]. Shape and offset cannot change after creation; [[sdk::Physics3D::set_properties]] changes the mode and material, and [[sdk::Physics3D::set_filter]] the `category` and `mask`. Two bodies collide only when each one's mask has the other one's category.

```cpp
#include "physics_3d.hpp"
#include <memory>

std::unique_ptr<sdk::Physics3D> physics;
sdk::PhysicsBody3D ball;

bool create_physics() {
  sdk::PhysicsError3D error = sdk::PhysicsError3D::None;
  sdk::PhysicsConfig3D config;
  physics = sdk::Physics3D::create(config, error);
  if(!physics) {
    blit::log("physics: %s", sdk::error_text(error));
    return false;
  }

  sdk::PhysicsBodyDesc3D ground;
  ground.mode = sdk::PhysicsMode3D::Static;
  ground.shape = sdk::PhysicsShape3D::Box;
  ground.size = {20, 1, 20};
  ground.pose.position = {0, -0.5f, 0};
  if(!physics->create_body(ground, error)) {
    return false;
  }

  sdk::PhysicsBodyDesc3D ball_desc;
  ball_desc.shape = sdk::PhysicsShape3D::Sphere;
  ball_desc.radius = 0.25f;
  ball_desc.restitution = 0.6f;
  ball_desc.pose.position = {0, 3, 0};
  ball = physics->create_body(ball_desc, error);
  return bool(ball);
}

// Call from update(), which runs every 10 ms.
float ball_height() {
  sdk::PhysicsError3D error = sdk::PhysicsError3D::None;
  physics->update(0.01f, error);
  sdk::PhysicsBodyState3D state;
  if(!physics->body_state(ball, state, error)) {
    return 0;
  }
  return state.pose.position.y;
}
```

### Joints, ropes and water

- A constraint ([[sdk::PhysicsConstraintDesc3D]], [[sdk::Physics3D::create_constraint]]) joins two bodies at local anchor points. `Distance` keeps the anchors `rest_length` apart; `Point` pulls them together. A `frequency` above 0 makes the joint springy, with `damping` as its damping ratio. A `Point` joint holds distance only, not orientation. A body with a constraint attached cannot be destroyed until the constraint is.
- A rope ([[sdk::PhysicsRopeDesc3D]], [[sdk::Physics3D::create_rope]]) is a chain of 1 to 63 segments between two points, either end optionally pinned. Read the node positions with [[sdk::Physics3D::rope_node]] to draw it. Ropes collide with a floor height and are pushed out of bodies, but do not push bodies back.
- [[sdk::Physics3D::set_buoyancy_zones]] sets up to eight box-shaped water volumes with a surface height, density and drag. Buoyancy is approximate and skips spheres.

### Contacts and rays

After an update, [[sdk::Physics3D::contact_count]] and [[sdk::Physics3D::contact]] list the touching pairs, including triggers. `PhysicsContact3D::real` is `true` when the bodies actually overlap, not only nearly touch. [[sdk::Physics3D::raycast]] finds the closest body along a ray; it returns `false` with error `None` when nothing is hit. Capsule and cylinder rays test only the end spheres, and convex rays use the shape's bounding box.

## Saved 3D scenes

Scenes built in the editor run through the game scene library, not through `Renderer3D` directly. `GameScene3D` (in `scene_3d_game.hpp`) creates the renderer session, loads meshes, materials and sprites, runs `Motion3D`, sprite animation and physics on the fixed 10 ms step, and renders. The scene game template shows the whole setup:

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
  // Also advances and pauses the 3D scene.
  game.update(time);
}

void render(uint32_t time) {
  if(screen3d_ready) {
    // Shows the error text on screen if the frame fails.
    game3d->render_or_report(blit::screen, blit::Point(8, 8));
  }
  game.draw_ui();
}
```

Every component a 3D scene can hold is listed in [All 3D components](../start/3d-scenes.md#all-3d-components). The [World](world.md) page covers components in general.

`game3d->scene()` returns the `Scene3D`. Its `physics()` and `physics_body(entity)` give access to the scene's [[sdk::Physics3D]] world for queries, impulses and forces.

### Changing components while the game runs

Game code can change 3D components in `game.world` at any time. Transforms, cameras, lights, motion, the scalar `MeshRenderer3D` fields (including the tint, `textured` and `vertex_colors`), `Sprite3D` and `Ui3D` fields and most physics values take effect on the next frame. `MeshRenderer3D.texture` switches on the next frame to a texture the scene has loaded ([[sdk::Scene3D::preload_texture]]), and [[sdk::Scene3D::update_texture]] replaces a loaded texture's pixels. Asset paths, added or removed components and new 3D entities need the scene to be loaded or restored. [3D scenes in code](../start/3d-scenes.md#changing-components-while-the-game-runs) has the full table, and [Changing materials at runtime](../start/3d-materials.md#changing-materials-at-runtime) shows how to change a mesh's material.

In the editor, the same `MeshRenderer3D` fields appear as named controls, and edits apply to the viewport as soon as you commit them. See [3D scenes](../editor/three-d.md).
