---
title: 3D performance and pitfalls
nav_title: Performance and pitfalls
order: 140
group: 3D games
summary: Measured 3D costs on the Miyoo Mini Plus with their scope, the settings that matter most on handheld hardware, what is known about the T113, and common mistakes.
---

The 3D renderer runs on the CPU. On a handheld, the frame rate depends on how many pixels are textured and lit, how many shadows are drawn, and how much scene work runs each frame. This page lists what has been measured, what to change first, and mistakes that cost time.

## Measured numbers and their scope

Every number here comes from `docs/3DPerformance.md` in the SDK repository, which records the exact build, settings and run counts. Read the scope before comparing a number with your game:

- **Device.** Miyoo Mini Plus (ARM Cortex-A7, NEON) at an observed 1 GHz unless a row says 1.2 GHz. No T113 runtime numbers exist; see [T113 class devices](#t113-class-devices).
- **Render size.** 320x240, scaled to the 640x480 panel, with four configurations measured at 160x120 for comparison.
- **Length.** Short samples (8 to 256 frames or intervals). None of them shows sustained or thermal performance.
- **Two kinds of measurement.** The *procedural benchmark* (`blit_renderer_bench`) times only `render()` on generated cubes: no game update, no presenter, no display. The *scene runs* time whole frames of a private test game with tile-based Town and Route scenes, including updates and presentation. Do not mix the two.

### Procedural benchmark

Offscreen `render()` time on the Miyoo at 1.2 GHz, eight bands, two render lanes, Gouraud, perspective textures, no shadows:

| Generated cubes | Triangles submitted | Median render time |
| ---: | ---: | ---: |
| 1 | 12 | 0.363 ms |
| 64 | 768 | 4.610 ms |
| 512 | 6,144 | 30.290 ms |

At 1 GHz, with four bands and two lanes, Flat untextured cubes rendered in 41% to 44% of the Gouraud untextured time, and Flat textured in 75% to 79% of the Gouraud textured time.

### Scene runs

Whole-frame rates of the Town and Route scenes at 1 GHz with textures, ground shadows and Gouraud lighting, with the display flip pacing output:

| Scene | Frames per second | Median frame | 95th percentile frame |
| --- | ---: | ---: | ---: |
| Town | 54.3 | 18.19 ms | 20.27 ms |
| Route | 31.8 | 31.20 ms | 34.01 ms |

A 60 Hz display needs a frame every 16.7 ms. Profiler sampling of the Town and Route runs (Gouraud and Flat) put about 50% of the time in textured triangle filling, 15% to 21% in ground shadows, 4% to 11% in per-instance mesh drawing and lighting, and 8% to 13% in scene bookkeeping (component reads, name lookups, pose checks). The lighting variants of the same runs are in [What lighting costs](3d-lighting.md#what-lighting-costs).

With image-based reprojection, the same game holds 60 fps on Town and Route at 1 GHz; see [3D reprojection](3d-reprojection.md) for how and at what cost.

## What to change first

In rough order of effect for a scene that misses its frame time. The percentages are renderer process CPU measured on the same 1,480 imported triangles on a Miyoo Mini Plus at 1 GHz, so they are directly comparable to each other; each one changes the picture, so check the look after each step. Full tables under "A Nintendo DS triangle budget at one gigahertz" in `docs/3DPerformance.md` in the SDK repository:

1. **Back-face culling.** Set `MeshRenderer3D.double_sided` to `false` on closed models. It removes triangles the camera never sees: **-39.8%** here, the largest single saving measured. It changes the image only where an inside face was previously visible, and it deletes faces outright on genuinely two-sided or open geometry (flat planes seen from behind, ribbons, cards, leaves) and on badly wound assets, so look at the result.
2. **Ground shadows, if many meshes cast them.** `cast_shadows` is off by default, so this only applies once you have turned it on: with every instance casting, shadows cost **+70.9%** renderer process CPU at the same 1,480 triangles, and a level that casts everything recovers **41.5%** by stopping. Set `cast_shadows` only on meshes whose shadow the player actually sees, and check that it is visible: at the measured budget the projected shadows were hidden behind the objects that cast them and the cost was still +70.9%.
3. **Lighting mode.** Set `MeshRenderer3D.lighting` to `Flat` for terrain and buildings: a further **-34.8%** measured, and on the scene runs above it looked almost the same and gained 7.5% to 8.5% frame rate. `Flat` does respond to point lights, but it samples one value for the whole face, so a lamp does not fade across a large `Flat` face the way it does across a `Gouraud` one; use `Gouraud` where that falloff matters, and expect point lights to cost less under `Flat` (**+9.3%** for four lights against `Flat` with none, versus **+20.8%** under `Gouraud`).
4. **Render size.** One quarter of the pixels is **not** a quarter of the time: 320x240 to 160x120 measured only **-28.3%** on a real model (-38.1% on cubes), because setup and geometry work does not shrink with the screen. Worth taking, but it is fourth, not first. Choose it in **File > Project Rendering > 3D Resolution**.
5. **Texture mapping.** `MeshRenderOptions3D::texture_mapping` to `Affine` for flat ground, walls and anything viewed head-on: a further **-11.2%**, at the cost of textures visibly bending on large faces near the camera.
6. **Textures.** Whether a surface samples a texture at all is the big dial: dropping the texture from a fill-heavy scene measured **-58.3%** renderer process CPU (-60.0% wall) on a Miyoo at 1 GHz, and it is the largest single change measured on that fixture. It changes the look, so it is a trade, not a free win. Keeping textures no larger than they appear is still worth doing, but for capacity and shimmer rather than frame time: a texture 4x oversized costs only **+0.6%** process CPU and 64x oversized **+7.2%**, while costing 2 bytes per texel of the renderer's resource budget (128 KiB at 256x256 against 2 KiB at 32x32). Replacing a texture's pixels every frame with [[sdk::Scene3D::update_texture]] is measured and free up to 32 KiB a frame; a 256x256 screen repainted every frame is **+2.4%** / **+4.9%** wall. See [Animating a texture's pixels](3d-materials.md#animating-a-textures-pixels).
7. **What is drawn - cull the parts that are on screen but not needed.** Removing half the chunks of a 512-chunk level measured **-49.6%** renderer process CPU (**-49.8%** wall) at 1 GHz, and one saved draw is worth 21-48 us - but only for geometry the renderer is currently drawing. Chunks that are simply off screen the renderer already declines: they cost about **1.6 us** each instead (see [Culling large levels](#culling-large-levels)). So the paid-for win is occlusion and portals - walls, room boundaries, courtyards - not a frustum test on chunks the camera cannot see. That is now measured too: geometry hidden behind a nearer wall still costs **46 us an instance**, and hiding half the chunks of a level behind one measured **-39.6%** renderer process CPU. A room/portal pass over that geometry is priced as well: skipping the rooms the camera cannot reach measured **-41.5%** renderer process CPU for four rooms up to **-81.5%** for sixty-four, each one byte-identical to the frame that drew everything, and the pass itself costs 15-30 us a frame (`tools/three-d-checks/miyoo-portals.json`). Both need the level split into chunks either way.
8. **What is drawn - merge it.** Many small meshes that share a material should become one. This is now priced and it is small: one mesh and one instance per prop instead of one per level measured **+4.0%** renderer process CPU (**+5.8%** wall) at 1,500 triangles and **+3.1%** / **+4.2%** at 6,144 - about 3 to 14 us per extra submission at 1 GHz. Worth taking, and an order of magnitude cheaper than the cull above, so do not let merging delete a chunk you could have culled. Note also that a mesh's vertex precision is set by its own largest coordinate, so re-centre large chunks rather than only splitting them: see [Coordinates and units](3d-scenes.md#coordinates-and-units).
9. **What is drawn - budget the sprite layer.** These numbers predate faster sprite drawing, so read them as upper limits: a visible `Nearest` sprite or decal now fills about 2.7 to 6.6 times faster, and one hidden behind a wall about 20 times. Billboards were the most expensive object per object: **363-690 us each** at 1 GHz on a 1,500-triangle level, and 64 of them measured **+289.4%** renderer process CPU (**+298.7%** wall). Cost is coverage, not count: the same sprites at a quarter the area are **+77.3%**, at 4x the area **+1088.6%**. A sprite hidden behind geometry still pays for its setup and depth test - `visible=false` is the only full off switch (hiding all 64: **-74.2%**). Facing mode and `lit` are free; `Alpha` over `Cutout` is ~6%. See [Sprites and world UI](#sprites-and-world-ui).
10. **What is drawn - budget rope segments.** A `Rope3D` is not one object to the renderer: it draws one instance per segment, and each costs **105-131 us** at 1 GHz. One rope at the default `segments=16` measured **+18.8%** renderer process CPU (**+19.2%** wall) on a 1,500-triangle level; eight default ropes are **+124%**. Unlike sprites there is no coverage dial - a segment at a sub-pixel radius still costs the full amount - so use fewer, longer segments (4 is 0.5 ms, 63 is 7 ms). Hidden segments cost exactly what visible ones do. See [Rope segments](#rope-segments).
11. **Render rate.** A game that cannot reach 60 fps steadily often looks better at a steady 30: set `"render_fps": 30` in `blit-project.json`, or call `blit::set_render_rate(30)`. The simulation stays at 100 updates per second. Turn on motion interpolation to keep movement smooth; see [Frame pacing](frame-pacing.md).
12. **Reprojection.** For a camera that moves through a mostly static world, [3D reprojection](3d-reprojection.md) shows warped frames between rendered ones. It needs a [guard band](resolution.md#guard-band), which is extra pixels rendered on every frame: **+11.3%** renderer process CPU at 16 columns, **+21.3%** at 32, on a 1,480-triangle scene at 1 GHz. It still won its measurements there, but budget for the band rather than treating reprojection as free.

Taken together on the same 1,480 triangles, back-face culling + `Flat` + `Affine` is **-65.1%** renderer process CPU against the shipped double-sided Gouraud perspective defaults, and adding 160x120 takes it to **-76.0%**. Shadows sit on a different axis: that same disciplined scene costs **+70.9%** more when every instance casts. None of this needs a code change: all of it is project or component settings.

### Build settings for Linux handhelds

| CMake option | Effect |
| --- | --- |
| `BLIT3D_RENDER_THREADS=2` | Renders with a second thread on a different band of the screen. Use it on dual-core devices. The game still calls the renderer from one thread. Measured at 1,480 triangles on a Miyoo Mini Plus at 1 GHz: it costs **+4% to +9%** renderer process CPU and takes **43% less wall time**. Worth it; it is not free. |
| `BLIT3D_RENDER_WORKER_CPU=1` | Pins that second thread to one CPU core (Linux only). |
| `BLIT3D_BANDS` | Number of horizontal bands, default 8. It must divide the render height with at least 9 rows per band. Fewer bands means less per-band overhead: at 320x240, 4 bands cost **-7.1%** process CPU and **-11.8%** wall against the default 8 on a 1,480-triangle scene, and for a `Flat` or `Unlit` scene that change is pixel-identical (`Gouraud` scenes do change pixels with band height, so look at the result). Do not go below 2 bands with `BLIT3D_RENDER_THREADS=2`: the first band always stays on the game's thread, so a single band leaves the second lane idle and wall time rises **+63% to +69%**. |

Always time Release builds. Debug, sanitizer and profiling builds are not comparable with them.

## Culling large levels

The renderer skips geometry outside the view, and it is worth saying how much that is worth, because it changes what to write. Measured on a Miyoo Mini Plus at 1 GHz: pushing half the chunks of a 512-chunk level beyond the far plane, while still creating and submitting them, is already **-29.7%** renderer process CPU, and pushing all of them out is **-97.6%** - the 512 live, listed, rejected instances cost 816.7 us together, about **1.6 us each**. A frustum test in your own code therefore adds only the bookkeeping (~1.6 us per chunk) on top of what the renderer already declines; at half the level off screen it buys about 0.3% more. It is still worth writing for scene-work reasons - `max_draws`, and the per-object scene bookkeeping described in [3D scenes](3d-scenes.md) - and it is the mechanism you need for anything the renderer *cannot* see through, but do not expect a 30% saving from hiding chunks the camera already cannot see. The lever that does pay 36-48 us per chunk is hiding geometry that is on screen and not needed: behind a wall, inside the next room, an interior courtyard. The renderer cannot decline that, so it has to be your call - and the size of it is measured. Put one opaque wall across the view so the level behind it is inside the frustum and invisible, and drawing the hidden level costs **46.0 us per instance**, 29 times what an off-screen instance costs. Leave those same hidden chunks out of the list and the picture is byte-identical while the frame falls **-18.4%** (a quarter hidden), **-39.6%** (half hidden), **-94.4%** (all of it hidden, leaving just the wall). The wall itself is not a cost: over a fully drawn level it makes the frame **25.6% cheaper**, because hidden surfaces stop shading even though their setup and rasterisation are still paid for. Where the wall stands makes no difference once it covers the view - 4, 6 and 8 units out render the same frame within 0.4% of each other. `tools/three-d-checks/miyoo-occlusion.json` holds that ladder; `tools/three-d-checks/miyoo-offscreen-culling.json` holds the frustum one beside it.

For a level split into chunks, testing each chunk against the camera and setting `visible`
is the mechanism, with [[sdk::Frustum3D]]:

```cpp
#include "three_d_components.hpp"
#include "vec3d_math.hpp"

// Bounds of one level chunk, in world metres.
struct ChunkBounds {
  sdk::Vec3D min;
  sdk::Vec3D max;
};

void cull_chunk(const sdk::Camera3DValue &camera, const ChunkBounds &bounds, sdk::MeshRenderer3D &mesh) {
  sdk::Frustum3D view(camera);
  mesh.visible = view.intersects_box(bounds.min, bounds.max);
}
```

Writing the test is still the right thing to do for a large level: it is how you hide the on-screen-but-unneeded geometry the renderer cannot decline, how you keep `max_draws` and the scene's per-object bookkeeping small, and how a chunk that must stay for other reasons can be reasoned about. It is just not where the 30% is.

[[sdk::to_camera3d_value]] turns the scene camera's `Transform3D` and `Camera3D` into the `Camera3DValue` the frustum needs. A chunk that casts a shadow into the view must stay visible even when the chunk itself is outside it; widen its box along the light direction.

Culling is the largest lever left after the shading ones, and it is close to linear in the draws you remove - for geometry the renderer is drawing. Measured on a Miyoo Mini Plus at 1 GHz: hiding half the chunks of a 512-chunk level is **-49.6%** renderer process CPU (**-49.8%** wall); on a 185-instance imported model, drawing 37 of 185 is **-64.2%** / **-57.6%**. Price one saved draw at **21 to 48 microseconds** at 1 GHz. That is why splitting a level into chunks pays even though adding a submission that draws the *same* pixels costs only about 3.4 microseconds - the saving comes from the pixels a hidden chunk stops drawing, not from the bookkeeping. So split by what can be culled, not only by material: a level merged into a single mesh cannot be culled in parts at all. A heavily culled scene still keeps a floor - about 39% of the frame at one-eighth coverage is geometry setup, band preparation and clearing, which do not scale down. `tools/three-d-checks/miyoo-omitted-draws.json` holds the ladder. Sprites in the same hidden-behind-a-wall condition are worse off than meshes: nearer geometry rejects a mesh's shading through the depth buffer, but a sprite's corner math, clipping and span setup run before any test, so the author has to set `visible=false` instead. See [Sprites and world UI](#sprites-and-world-ui).

### Rooms and portals

A frustum test hides what is off screen; it cannot hide what is on screen behind a wall. For an
indoor level the second test is a room graph: label each chunk with the room it belongs to, put a
door or wall on each boundary between two rooms, then each frame work out which room the camera is
in and flood outward through the doors. Submit only the rooms you reach. `Zone3D`, `Portal3D` and
`ZoneMember3D` do that for you ([Rooms, portals and zones](3d-scenes.md#zone3d-portal3d-zonemember3d));
the numbers below are what the feature is worth and what it costs, measured on Miyoo hardware at
1 GHz (`tools/three-d-checks/miyoo-portals.json`):

| Rooms in the level, all boundaries sealed | Renderer process CPU vs no pass |
| ---: | ---: |
| 4 | **-41.5%** |
| 8 | **-56.2%** |
| 16 | **-69.3%** |
| 32 | **-74.0%** |
| 64 | **-81.5%** |

- **The pass is not the cost; the skipping is.** Locating the camera's room, box-testing every zone
  and flooding over the doors took 15 us a frame at four zones and 30 us at sixty-four - roughly
  0.25 us per extra zone, and well under 1% of these frames. So run it on every frame and do not
  try to be clever about skipping the skip.
- **Keep each room's draws together.** The rows above keep one room's submissions as one contiguous
  run, and at that shape rebuilding the submission list costs nothing measurable. If a room's
  objects are scattered through the list you pay a test per object instead of one range copy, and
  the pass stops being free. The scene does this sort once when the level loads, so authoring a
  room as one group is what earns the row; a room's objects scattered through the entity list is
  the shape that gives part of it back.
- **The camera has to be inside a room for the pass to decline anything.** The rows above stand in
  a room at one end of the chain. A camera that is inside no zone, or a level that submits geometry
  belonging to no zone, has nothing that says which room the player means, so the pass falls back
  to the frustum's answer and recovers only what is outside the view volume. Use
  `Zone3D.always_visible` for outdoor regions instead of leaving them unzoned, because unzoned
  geometry anywhere in the scene switches the whole pass to that fallback.
- **The win is the share behind a boundary.** A room the player can see straight down the corridor
  is not a saving; the percentages above are for a chain where the camera can see one room. The
  cost, by contrast, is paid on every frame whatever the level looks like, so an open-plan level
  pays the 15-30 us and banks nothing.
- **A sealed boundary has to be sealed.** The fixture puts a solid wall across every boundary the
  flood does not cross, which is why skipping the room behind it draws a byte-identical frame. If
  your wall has a gap the camera can see through, the room is visible and must stay submitted - in
  the shipped pass that gap is a `Portal3D` with `open` true, and a `Portal3D` the view volume
  cannot reach is not used whether or not it is open.
- **Beyond the far plane needs no portal.** Geometry past the far plane is already declined for
  about 1.6 us an instance, so an outdoor level whose chunks fall outside a tight far plane gets
  most of the same saving for free. The portal pass earns its keep on geometry that is inside the
  frustum but behind something else.

### Distance levels

The other way to draw less is to draw less *mesh*: `Lod3D` swaps an entity for a cheaper mesh past
a distance ([Lod3D](3d-scenes.md#lod3d)). Deciding costs nothing measurable - one comparison of
squared distance per entity per frame - and it never reads a file or allocates during play, because
every level is loaded, uploaded and instantiated at scene load. That prepare cost is the number to
budget for: a component with two named levels spends **three draws** from `max_draws` and holds three
meshes in the resource budget, whether or not the player ever gets far enough away to see the cheaper
ones. The saving is the same arithmetic as the per-draw records above, proportional to the triangles
the cheaper level does not have, and it is worth least on geometry that already covers few pixels.
Not priced on device as a swap: the records above are the basis for sizing it, and a measured swap
row belongs here once one is run.

## Sprites and world UI

Billboards are priced now (`tools/three-d-checks/miyoo-billboards.json`), and they change how the
sprite page's advice should be read. On a 1,500-triangle level at 1 GHz, with sprites about two
metres square at 320x240.

Sprite drawing has become faster since. On a Miyoo Mini Plus at 1 GHz, one core needs about 2.7 ms
for a `Nearest` `Alpha` sprite that fills the screen facing the camera, and about 5.2 ms for a decal
that fills it at an angle. Six such decals behind a wall cost 4.8 ms together. `PixelArt` sprites
gained little: an angled one that fills the screen still costs about 24 ms, so keep that filter for
small sprites. The table and percentages below were measured before this and are upper limits:

| Sprites | Renderer process CPU |
| ---: | ---: |
| 0 | 11,047.8 us |
| 8 | **+50.0%** |
| 16 | **+98.3%** |
| 32 | **+180.9%** |
| 64 | **+289.4%** |
| 128 | **+420.8%** |

- **A sprite is the most expensive object per object: 363-690 us each**, 8-20 times the 21-48 us of
  an omitted mesh draw, because the cost is the pixels a quad covers, not the bookkeeping. That also
  prices the 64-billboard renderer limit: at this coverage 64 sprites already quadruple the frame,
  so raising it is a frame-time decision.
- **Coverage, not count, is the dial.** The same 64 sprites at a quarter the area costs **+77.3%**;
  at four times the area it is **+1088.6%**. A full-screen `Ui3D` panel is the expensive case.
- **`visible=false` is the only off switch.** A hidden sprite is nearly free: hiding half of 64 is
  **-45.5%** CPU, hiding all of them **-74.2%**. A sprite behind a wall is not: the depth test
  rejects its pixels but not the sprite - behind something that hides them completely, 64 sprites
  still cost **+387.2%**, while marking them invisible costs nothing.
- **The look-you-want choices are free.** `Camera` facing vs `AxialY` is +0.5% and `Fixed` is
  -1.3% (inside measurement noise); `lit` is +0.1%. Pick them for behaviour. `Alpha` over `Cutout`
  costs about **+6.1%**, so prefer `Cutout` where hard edges are acceptable, but the frame-time
  reason to do so is small; the sorting behaviour is the real reason.

## Rope segments

A rope is the cheapest geometry per triangle the renderer draws (**4.4-5.4 us** per triangle against
the level's 7.4) and still one of the most expensive per feature, because one `Rope3D` buys
`segments` separate instances - the shipped default of 16, up to a ceiling of 63. Measured on the
same 1,500-triangle scene at 1 GHz with the shipped hexagonal prism geometry at the shipped default
shape (`segments=16` over 2 metres, `radius` 0.04), `tools/three-d-checks/miyoo-rope-segments.json`:

| Segments drawn | Renderer process CPU | us per segment |
| ---: | ---: | ---: |
| 0 | 11,135.5 us | - |
| 8 | **+9.1%** | 127.0 |
| 16 (one default rope) | **+18.8%** | 130.5 |
| 32 | **+35.6%** | 124.0 |
| 64 | **+65.4%** | 113.9 |
| 128 (eight default ropes) | **+124.4%** | 108.2 |
| 256 | **+240.9%** | 104.8 |

- **The bill is per segment.** Length and thickness barely matter: radius 0.01, small enough to be
  about one pixel wide, is **−1.0%** - inside measurement noise - and radius 0.2, five times the
  default, is only **+5.7%**. So the only dial is how many segments you ask for.
- **Geometry in front of a rope saves nothing.** Segments hidden behind a wall render a
  byte-identical frame and cost exactly the per-segment amount they cost in full view
  (**113.8 us vs 113.9 us**); inside the ladder, 32, 64 and 128 segments produce the **same image**
  and the 128 row costs **+65.5%** more than the 32 row. That is occlusion, not `visible`: a rope
  with `visible` set to `false` is not submitted at all, so it does cost nothing. Rope physics is
  not included in these figures either, so real cost is higher.
- Segments count against `max_draws` and consume instance slots, so four default ropes already
  exceed `Config3D`'s default `max_instances` of 64 - see [Setting up](3d-scenes.md#setting-up).
  `Lod3D` consumes instance slots the same way, one per level, whether or not the player ever sees
  the far levels.
- **A rope styles itself.** `Rope3D` carries its own `lighting`, `double_sided`, `cast_shadows`,
  `visible` and `r`/`g`/`b` tint, exactly as `Sprite3D` carries its own look. A `MeshRenderer3D` on
  the same entity does not style the rope, so the two cheapest visual levers - back-face culling
  (**-39.8%** on meshes) and `Flat` (**-34.8%**) - reach ropes when you set them on the rope. The
  shipped defaults keep the old look (`Gouraud`, double-sided, brown), so setting `double_sided` to
  `false` on a rope whose prism is closed is free money: **-16.2%** of the frame for 64 segments.

## Per-draw calls

The scene re-applies a draw's shading options and shadow flag only when `MeshRenderer3D` or `Rope3D`
changed, not every frame, while `Transform3D` and parented poses are handed over every frame. On
Miyoo hardware at 1 GHz, forcing the re-apply for every draw costs **+0.8%** of a disciplined
125-submission frame and scales with the *number of submissions*, not the triangles: the same 1,500
triangles pay **+0.1%** at one submission. Rope segments (24 triangles each) are the worst case at
**+0.5%** to **+0.7%**. Nothing in a game's own code should repeat this pattern: if you push render
state per object per frame, compare it first. `tools/three-d-checks/miyoo-render-sync.json`.

## Skinned characters

A mesh that deforms costs more than a mesh that only moves. Skeletal animation is drawn by
rewriting one mesh's vertices each frame, and on Miyoo hardware at 1 GHz that costs **273 ns per
vertex to blend two bones, 437 ns to hand the new shape to the renderer, about 772 ns for both**.
So the budget, not the file format, is what limits a character:

| Skinned vertices in the mesh | Cost per frame at 1 GHz |
| ---: | ---: |
| 128 | 0.10 ms |
| 512 | 0.36 ms |
| 1,024 | 0.72 ms |
| 2,048 | 1.48 ms |

A 16.7 ms frame has room for roughly **1,300 skinned vertices** if the skinning budget is 1 ms, so
a crowd of skinned actors needs cheap distant versions - use `Lod3D` with lower-detail meshes for
the ones far away, and leave `visible` false for anyone off screen. The blend maths is only a third
of the price: adding bones does not make a character slower, because each vertex follows at most
two of them. A skinned mesh still gets per-chunk view culling, but not the renderer's back-face
cone cull. `tools/three-d-checks/miyoo-skinning.json`; see
[3D animation assets](3d-animation-assets.md) for the rig files.

In a scene this is what `Animator3D` pays for you, and the same number is the scene's budget:
`Scene3DConfig::max_skinned_vertices` bounds skinned vertices across every rig in the scene, and a
scene that asks for more fails to load rather than shipping a frame that cannot hold it. Two things
make the bill smaller than a count of characters suggests. Only the nearest mesh of an entity
deforms, so a `Lod3D` level stops paying the moment the camera gets far enough away. And a rig with
nothing to animate rewrites nothing: a clip paused with `speed` 0, a non-looping clip at its end, or
`enabled` false skips the palette, the blend and the rewrite, so an idle guard in a corridor costs
zero rather than a share of the frame. Characters are skinned when a frame is
drawn, once however many fixed steps ran since the last one. [[sdk::Scene3D::stats]] reports
`skinned_vertices` for the newest frame - read it on a debug HUD to see what your cast actually costs.

## Characters, triggers and cameras

Moving a character, testing a trigger volume and pulling a camera in off a wall are queries against
the level's colliders, and their cost scales with how many colliders a level carries. Measured on
Miyoo hardware at 1 GHz, per 10 ms fixed step, with one character moved, one camera pulled in and one
hitscan fired:

| Colliders | Triggers | Cost per step | Share of the step |
| ---: | ---: | ---: | ---: |
| 1 | 0 | 11.0 us | 0.1% |
| 64 | 8 | 127.9 us | 1.3% |
| 256 | 8 | 350.0 us | 3.5% |
| 256 | 32 | 634.5 us | 6.3% |

Two things keep that affordable, and both are measured rather than assumed. A collider is measured
from the world pose it sits at and only re-measured when that pose changes, so a level with one moving
platform costs about a ninth of what re-measuring the whole level each step would. And every query and
overlap test first rejects against a plain six-float bounds array before it touches the collider's
full shape: without that reject, one character's move at 256 colliders costs 635.0 us instead of
44.3 us, because one move asks a dozen swept-sphere questions.

The practical limits:

- **Trigger count is what a large level runs out of first.** Each added `TriggerVolume3D` costs about
  12 us per step at 256 colliders, so 8 volumes are nearly free and 32 cost 284 us.
- **A long hitscan is the query that does not get cheaper.** A 200 m ray costs 118.2 us at 256
  colliders against 29.7 us at 64, because it genuinely reaches most of the level either way. Keep
  the collider count down, or split rooms with `Zone3D` and `Portal3D` and shoot inside a room.
- **Author walls as boxes.** A swept sphere is answered by growing a collider by the query's radius:
  exact for spheres and capsules, a box for boxes, but cylinders and convex hulls are answered as
  their world-aligned bounds - the same approximation the solver already makes.

`tools/three-d-checks/miyoo-spatial-query.json` holds the samples and the exact device commands.
[[sdk::Scene3D::stats]] reports `colliders` and `triggers` for the loaded scene, and
`trigger_events` for what the last update reported.

## Still cameras

Set [[sdk::Scene3DConfig::reuse_unchanged_bands]] when a scene often shows the same picture twice: a menu over 3D, dialogue, a fixed camera or a pause. The renderer then copies the horizontal bands of the picture that did not change instead of drawing them again, and the image stays exactly the same. On a Miyoo Mini Plus at 1 GHz a still 64-cube test frame fell from 2.4 ms to 0.03 ms, and one with a single moving object used about half the CPU time.

It saves nothing while the camera moves, and keeps one more frame of pixels (150 KB at 320x240), so it is off by default. `stats().session.reused_bands` shows how many bands the last frame copied.

## T113 class devices

The SDK compiles and links the 3D renderer for the T113-S3 (`tools/check-3d-devices.sh`), and the scene stack builds for it. No T113 frame rate, memory headroom, NEON throughput or timer measurement has been made. The Miyoo numbers above do not carry over: the CPU, memory and display path differ. Measure on the device before planning a T113 game around a frame rate.

The 32blit handheld (STM32) supports only the 160x120 and 320x240 render sizes, and the scene stack (`GameScene`, `GameScene3D`) needs a filesystem, so saved 3D scenes do not run on it. Use [[sdk::Renderer3D]] directly there.

## Common pitfalls

| Symptom | Cause and fix |
| --- | --- |
| The frame fails with "asset path changed; reload or restore" | A `mesh`, `material` or `asset` path was changed at runtime. Paths only change through a load or a save and restore; see [Changing materials at runtime](3d-materials.md#changing-materials-at-runtime). |
| "New 3D entity needs explicit reload/restore" | A 3D entity was created or spawned after the scene loaded. Author it in the scene and hide it with `visible`, or save and restore after spawning. |
| A black border appears around foliage | Export with a real alpha channel; an RGB PNG with black baked into it remains opaque. Mesh alpha uses a hard cutout, not blending. |
| "3D texture dimensions must be powers of two" | Resize mesh textures to 16, 32, 64 ... 2048 per side. Sprite sheets are exempt. |
| The scene is black or very dark | No enabled light, or the directional light points away from the scene. Add a `Light3D`, or use `Unlit`. |
| `InvalidCamera` on every frame | No active `Camera3D`, or more than one. |
| `InvalidLight` | More than one enabled directional light, or a point light with a value the renderer cannot use. Authoring more than four point lights is fine: the scene selects the four that reach the renderer each frame. |
| A vertex-colour gradient shows as solid faces | The mesh uses `Flat` or `Unlit`. Gradients need `Gouraud`. |
| Imported vertex colours look too dark or too light | FBX and OBJ colours are stored as they are, without colour-space conversion. Check the exporter's colour-space setting, or export glTF. |
| A model is sideways or 100 times too big | OBJ files have no unit or axis information, so they import as written. Reimport with **Scale** and the **Source up axis** and **Source forward axis** set, or export with Y up and metres; see [Meshes and model import](../editor/meshes-import.md#scale-and-axes). |
| Faces are missing with `double_sided` false | The model's triangles are not all wound the same way, or it has single-sided sheets. Keep `double_sided` true, or fix the winding in the modelling tool. |
| Textures bend on floors near the camera | `texture_mapping` is `Affine`. Use `Perspective` for large faces. |
| Pixel-art textures or sprites wobble as the camera moves | Use `filter` `PixelArt`, and size sprites to a whole number of screen pixels. |
| Atlas tiles show thin lines of their neighbours | Pad atlas tiles, or inset UVs by half a texel. |
| Two alpha sprites flicker in front of each other | Alpha billboards sort by centre distance. Use `Cutout` where edges can be hard. |
| A crash or stale data after a scene change | A `world.get` pointer or an entity handle was kept across a load, travel or restore. Look entities up again. |
| Frame time spikes when walking into a new area | The new scene's files are read and prepared on travel. Call `game.preload_scene` for neighbouring scenes so travel reuses their prepared assets. |
| The game is slow in the editor's Debug build | Time Release builds only. |
