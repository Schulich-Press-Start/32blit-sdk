# 3D & Renderer Runbook (`Blit3D` / Pip3D)

Use this before touching `libs/three_d/`, `libs/game_scene/scene_3d*`, `tools/three-d-checks/`, or 3D overlays. Full background and measurements: [docs/3DPerformance.md](../3DPerformance.md) and [docs/SDKConventions.md](../SDKConventions.md#optional-3d-rendering).

## 1. Public C++17 vs Private C++20 Boundary

- Consumers load `find_package(32BLIT CONFIG REQUIRED COMPONENTS ThreeD)` and link `Blit3D` (`PUBLIC cxx_std_17`).
- `Blit3DPip3D` and `Blit3D` internals compile as `PRIVATE cxx_std_20` with `libs/three_d/compiler_port.hpp` forced-included.
- **Never** leak Pip3D/PipCore headers, macros, or C++20 syntax into public headers (`three_d.hpp`, `physics_3d.hpp`, `scene_3d.hpp`).
- Ordinary 2D package loads (`COMPONENTS Scene`) must **not** fetch or compile Pip3D/PipCore.
- Vendor checkouts remain unmodified; all SDK adaptations live in staged private overlays under `libs/three_d/`.

## 2. Hash-Pinned Overlay Chain (`libs/three_d/Dependencies.cmake`)

`Dependencies.cmake` pins Pip3D `498ceee4...` and PipCore `9759d18f...` by archive SHA-256 (`SOURCE_SUBDIR _blit3d_no_upstream_cmake` skips upstream ESP-IDF CMake). Every overlay checks normalized-LF SHA-256 hashes before writing into `private/pip3d-staging`, then copies changed files to `private/pip3d`.

**Exact composition order (preserve when editing):**
1. Lighting shader fix in `Dependencies.cmake` (`Textured.hpp`) + `BlitRasterMath.hpp`
2. `ProjectionAspect498ceee4.cmake`
3. `MeshProjection498ceee4.cmake`
4. `AffineTransform498ceee4.cmake`
5. `Physics498ceee4.cmake`
6. `Billboard498ceee4.cmake` (stages `detail/billboard_span.hpp`; its per-pixel loop stays for fog, varying light and extreme perspective)
7. `TexturedSpan498ceee4.cmake`
8. `RasterSafety498ceee4.cmake`
9. `ThreadState498ceee4.cmake`
10. `RenderModes498ceee4.cmake`
11. `MeshFilter498ceee4.cmake`
12. `VertexColor498ceee4.cmake` (optional per-face-corner vertex colours; last `Instance.hpp`/`Pipeline.cpp` overlay)
13. `RasterSpans498ceee4.cmake`
14. `RasterProfile498ceee4.cmake`
15. `TexturePerspective498ceee4.cmake` (must run after `RasterSpans`; validates both ordinary and Lightmap paths)
16. `MeshCutout498ceee4.cmake`
17. `Occlusion498ceee4.cmake`
18. `TriangleSetup498ceee4.cmake` (last; edits the textured rasterizer and `Pipeline.cpp` as the others left them)

**Rules:**
- **Never** delete a hash check, accept arbitrary hashes, or update an expected hash just to unblock a build.
- Quoted `#include "..."` directives resolve relative to the `.cpp` directory; overriding a header may require copying its adjacent `.cpp` into staging.
- Local checkouts can be passed with `-DFETCHCONTENT_SOURCE_DIR_PIP3D=...` and `-DFETCHCONTENT_SOURCE_DIR_PIPCORE=...` (repo roots); hash checks still apply.

## 3. Profiles, Bands, Lanes & Diagnostics (`libs/three_d/CMakeLists.txt`)

| Option | Allowed values | Notes |
| --- | --- | --- |
| `BLIT3D_WIDTH` / `BLIT3D_HEIGHT` | `160/120`, `320/240`, `480/272`, `640/480` | One profile per executable. STM32 supports only `160x120` and `320x240`. Saved `render3d` in `blit-project.json` overrides stale `-D`/cache values. |
| `BLIT3D_RENDER_VARIANTS` | empty (default) or a list of `WIDTHxHEIGHT` sizes | Editor only. Replaces the single `Blit3DPip3D`/`Blit3D` build with `Blit3DPip3D_<size>`/`Blit3D_<size>` per listed size; each copy's symbols live in their own namespace (`BLIT3D_VARIANT`, see `render_variant.hpp`; Pip3D's `pip3D`/`pipcore` renamed by macro, sources and overlay patches unchanged) so all link into one program. Games never set it. |
| `BLIT3D_GUARD_BAND` | `0` (default), `16`, `32` | Games with threads only: an explicit value is an error with `BLIT3D_RENDER_VARIANTS`, on the 32blit (`Generic`) and on Emscripten; a project's `render3d.guard_band` is ignored with a warning on the 32blit and Emscripten. Renders `BLIT3D_WIDTH + 2*G` x `BLIT3D_HEIGHT + 3*G/2` while the screen stays `BLIT3D_WIDTH` x `BLIT3D_HEIGHT` (`Renderer3D::screen_width/height`); `Scene3D::render` crops a screen-sized target, `Reprojection3D` warps from the wider frame. `render3d.guard_band` in `blit-project.json` overrides it. Check with `-DBLIT3D_WIDTH=320 -DBLIT3D_HEIGHT=240 -DBLIT3D_GUARD_BAND=16`, filter `Reprojection3DGuardBand`. |
| `BLIT3D_OUTPUT_SCALE` | `1` (default), `2` | `2` needs a 160x120 or 320x240 size, and 160x120 on the 32blit (`Generic`) and Emscripten, where a project's `render3d.output_scale` is ignored with a warning instead; not with `BLIT3D_RENDER_VARIANTS`. `Renderer3D::screen_width/height` become twice the 3D size and `render_width/height` do not change. `Scene3D` and `Reprojection3D` render, warp and grade at the 3D size and call `upscale3d()` (`upscale_3d.hpp`, kernels in `detail/upscale_kernels.hpp`) exactly once per presented frame; `Overlap` enlarges straight from the finished frame and grades it in place, so such a slot is never a warp source. Check with `-DBLIT3D_WIDTH=320 -DBLIT3D_HEIGHT=240 -DBLIT3D_OUTPUT_SCALE=2`, with and without `-DBLIT3D_GUARD_BAND=16`, filter `OutputScale\|Upscale`. |
| `BLIT3D_BANDS` | `1..32` (default `8`) | Must divide the render height (with any guard band) exactly with `>= 9` rows/band (exposure sampling reaches `floor(3*band_height/4)+2`). |
| `BLIT3D_RENDER_THREADS` | `1` (default) or `2` | `2` adds a persistent worker claiming disjoint bands; band 0 stays on owner; `render()` finishes all writes before return. Public API remains single-owner-thread. |
| `BLIT3D_RENDER_WORKER_CPU` | `-1` (default) or `0..1023` | Linux + `BLIT3D_RENDER_THREADS=2` only. Pins worker once at startup; fails if CPU offline. Never pin the owner thread. |
| `BLIT3D_CPU_PROFILE` | `OFF` (default) / `ON` | Linux-only; requires `BLIT3D_CPU_PROFILE=1` at runtime before startup. |
| `BLIT3D_RASTER_PROFILE` | `OFF` (default) / `ON` | Work counters only (adds overhead); requires `BLIT3D_RASTER_PROFILE=1` at runtime. |
| `BLIT3D_FP_CONTRACT` | `off` (default), `fast`, `on` | GCC/Clang only; MSVC's default `/fp:precise` does not contract. Applies to the `Blit3DPip3D`/`Blit3D` renderer targets. `off` keeps float triangle setup bit-identical whether or not the NEON span kernels are selected: with `fast`, GCC contracts a different set of multiply-adds per inlining shape and the two paths disagree on pixels at diagonal triangle edges (56/230,400 bytes at 64 cubes). Cost of `off` on the Miyoo Mini Plus at 1 GHz: 2.6% wall / 1.0% process CPU in the 512-cube moving-camera fixture. Do not flip to `fast` without re-proving NEON/scalar capture parity (`docs/3DPerformance.md`, "Float contraction and span-path parity"). |

- `PIP3D_SIMD=0` is set for upstream Pip3D; it does **not** disable the SDK's own ARM NEON span helpers.
- MSVC Debug strips `/RTC*` only inside `libs/three_d/` so `/O2` works on the rasterizer; always use **Release** for timing comparisons.

## 4. Retained Correctness Invariants

- **Perspective UV (`TexturePerspective498ceee4.cmake`):** Perspective nearest mesh sampling reconstructs UVs at each pixel center (including near-clipped triangles and lightmaps). Constant-depth rows keep linear fixed-point stepping; affine stays screen-linear; PixelArt clamps footprints to 1 texel/axis.
- **Smooth/Phong fixed-point safety (`RasterSafety498ceee4.cmake`):** Floating edge accumulation + wide plane prep + conservative 4-corner range proof (covering one-past advances, unrolled gradient multiples, and 960 units of Bayer headroom) before entering the 32-bit kernel. Unproven halves take the wide fallback—never add saturation, modulo assumptions, or epsilon hacks.
- **RGB565 red-low:** SDK RGB565 puts red in the low 5 bits. Verify actual channel output on any pixel/span change.
- **Preparation & ownership:** Meshes, textures, per-instance caches, and the welded shadow geometry prepare outside `render()`. Shared geometry must keep per-instance mutable scratch isolated per lane.
- **Scene update & hierarchy:** Keep the first per-step component poll/validation/sync; skip only redundant post-motion sync when `Motion3D` changes nothing. Sampled ancestor poses must still propagate to descendants.
- **STM32 `-Wdouble-promotion`:** Widen `float` explicitly and keep double constants in named `constexpr double` values.

- **What the presenter draws (`screen_layers_3d.hpp`):** `ScreenLayers3D` carries one finished picture's screen effects, camera, sky and sun visibility, and travels with that picture, so an overlapped frame never shows the next frame's. The order is weather (only when warping), `PostFx3D`, lens flare, enlarging, then the game's HUD. `Off` and `Overlap` draw weather in the bands; `Adaptive` and `Always` leave it out of the source picture and draw it against the slot's depth or the warp's keys (depth + 1). Each band counts the sun's free points in its own byte (`Renderer3D::sun_visibility`). Check every mode with `Scene3D.OutputScale`, also with a guard band and an output scale.

## 5. Scoped Verification Commands

Start with `python tools/agent_check.py <files you changed>`. It catches hygiene leaks, trailing comments, lost content and missing doc comments, and prints the Blit3D tests that cover your files.

Configure and run only the targeted tests for your change via `tools/three-d-checks` (no SDL, no display server, no libdrm needed):

```sh
# 1. Host Release (1 lane, profiling off)
cmake -S tools/three-d-checks -B build/three-d-release \
  -DCMAKE_BUILD_TYPE=Release \
  -DBLIT3D_RENDER_THREADS=1 -DBLIT3D_CPU_PROFILE=OFF \
  -DBLIT3D_CHECKS_SANITIZERS=OFF
cmake --build build/three-d-release --target blit_three_d_tests blit_render_modes_tests blit_smooth_raster_tests blit_texture_mapping_tests --parallel 2
BLIT3D_CPU_PROFILE=0 ctest --test-dir build/three-d-release \
  -R 'Blit3D\.(PublicAPI|RenderModes|SmoothRaster|TextureMapping)' \
  --output-on-failure --no-tests=error

# 2. Linux ASan+UBSan (2 lanes, profiling on)
cmake -S tools/three-d-checks -B build/three-d-sanitized \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBLIT3D_RENDER_THREADS=2 -DBLIT3D_CPU_PROFILE=ON \
  -DBLIT3D_CHECKS_SANITIZERS=ON
cmake --build build/three-d-sanitized --parallel 2
BLIT3D_CPU_PROFILE=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
  ASAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir build/three-d-sanitized --output-on-failure --no-tests=error
```

Useful CTest filters (`-R`):
- Renderer/raster: `Blit3D\.(PublicAPI|RenderModes|SmoothRaster|TextureMapping|RasterEdges|GroundShadow|BillboardSpans|texturedSpan|MappedSpan|PixelArtSampling|Upscale|RenderWorker|RasterProfile|RenderProfile)`
- Physics: `Blit3D\.Physics`
- Scene3D & motion: `Scene3D\.(Assets|Runtime|OutputScale)|GameScene\.(MotionPoses|MotionRuntime)`

Procedural offscreen benchmark (excluded from default build and CTest):
```sh
cmake --build build/three-d-release --target blit_renderer_bench --parallel 2
BLIT3D_CPU_PROFILE=0 build/three-d-release/renderer-tests/blit_renderer_bench \
  --cubes 64 --frames 16 --moving-camera
# Add up to four forward point lights to price the per-pixel lighting term:
#   --lights 0|4   (see docs/3DPerformance.md "Forward point-light cost")
# Measure a real imported model instead of generated cubes (loads through
# ProjectAssets::mesh3d(); --cubes then counts model copies):
#   --mesh examples/three-d-workshop assets/mesh/pavilion.mesh.json
#   (see docs/3DPerformance.md "Imported-model render capacity")
# Price the shading ladder: --flat is per-face, --unlit is no shading at all
# (what a fully baked model uses). They are mutually exclusive.
# Price authoring options: --single-sided turns off the default double-sided draw
# (back-face culling), --pixel-art switches the texture filter to PixelArt,
# --affine switches texture mapping to Affine. All three are reported in the run
# metadata (double_sided=…, filter=…, mapping=…). --pixel-art and --affine need
# a texture, so they are rejected with --untextured.
# --texture-size 8..256 (power of two) resizes the procedural fixture's checker texture;
# geometry UVs are fixed, so a bigger texture means more texels per screen pixel, which is
# the oversized-asset case. It is rejected with --mesh: a loaded model's textures come from
# its asset, so there would be nothing for the flag to change. Runs report texture= for the
# procedural fixture only, and every size renders a different image.
# --draw N hands the renderer only the first N placed instances, which is how a scene drops
# invisible objects: they are left out of the list passed to render_scene(), not destroyed, so
# capacity, memory and handle lifetime stay identical along a ladder. Cube and copy indices
# rise with depth in the fixture, so a prefix is "stop drawing the far part of the level". It
# implies --render-list, because the all-slots call cannot omit an instance, and it is rejected
# with an explicit message above the number of instances the run places: with --meshes 1 a
# procedural level is a single instance and cannot be culled in parts. submitted_triangles is
# summed from the instances actually drawn, so a ladder reports the faces it rendered.
# --animate-texture calls Renderer3D::update_texture for every distinct texture the run
# created, inside the measured interval, immediately before each frame. That is what an
# author's animated water, screen or scrolling sign costs, and what GameScene3D does when a
# texture's pixels change (libs/game_scene/scene_3d.cpp:1587, :1653). It is inside the
# interval on purpose: excluding it would price the wrong thing. It re-sends the same pixels,
# so every pair keeps its checksum and the difference is pure cost. Runs report
# texture_uploads and texture_upload_bytes so cost is attributed to the copy, not guessed at;
# bytes per frame is width*height*2. Rejected with --untextured, since there would be
# nothing to upload.
# --depth-capture turns on the renderer's full-frame depth copy (Renderer3D::set_depth_capture),
# the prerequisite reprojection needs. It is enabled once, before the timed loop, which is what a
# scene does when it first leaves Off; the charge measured is the per-render copy each band makes
# into that buffer, and it sits inside the interval because every rendered frame pays it. Reported
# as depth_capture and depth_copy_bytes (render width x height x 2 per render). It cannot change
# the image - the copy reads the z-buffer after each band is drawn - so capture rows share their
# fixture's reference checksums, which is the check that the flag did not perturb the pipeline.
# --shift-z -2000..2000 translates procedural instances along the view axis, and --shift-from
# picks the first instance to translate, so a chosen number of chunks can sit beyond the far
# plane while the rest stay in view. It prices the renderer's own view rejection: nothing is
# destroyed and nothing leaves the list, so submitted_triangles and drawn stay fixed across the
# ladder and only automatic rejection can save anything. Reported as shift_z, shift_from and
# shifted_instances. Rejected with --mesh, because the imported fixture places its copies
# through per-copy scale and centring transforms that a whole-level shift would fight. Rows are
# not comparable across fixtures, and each one changes the image - the level moved.
# --occluder 4..8 places one opaque camera-facing quad (4 vertices, 2 triangles, untextured) as the
# FIRST instance, between the camera and the level, sized to cover the whole frame for the whole
# moving-camera path. The level then sits inside the frustum and fully hidden, which is the case the
# renderer cannot decline and portal culling exists for. Pair it with --draw: the rungs render the
# identical picture, so the difference prices hidden-but-submitted geometry. The accepted window is
# the verified one: --capture-prefix showed distances 4..8 leave exactly one colour across the frame
# while 2 and 3 leak the level through the quad, and 1, which does cover, is excluded as it sits close
# to the near plane. Anything outside 4..8 exits with the usage error, because a partial plate prices
# an uncontrolled mix of visible and hidden geometry. Rejected with --mesh (the plate is sized against
# the procedural layout) and with --shift-z (which moves the level out of the frustum, making a row
# impossible to attribute to either mechanism). Reported as occluder_z. The plate adds one mesh and
# one instance to the run, so --meshes and --capacity accounting include it.
# --billboards 1..512 places that many textured billboard quads on the procedural grid cells, one per
# cell in cube order, each --billboard-size world units square standing on its cell floor (pivot_y 0).
# Billboards reach the renderer only through render_scene(), so a run that places any uses the list
# form even without --render-list, and config.max_billboards is sized to the run. The remaining flags
# pick the axes the author guides offer: --billboard-mode fixed|axial|camera (AxialY default),
# --billboard-blend cutout|alpha (Cutout default), --billboard-lit, and --billboard-hidden N, which
# marks the first N invisible while leaving every billboard in the list - what a scene does with a
# hidden sprite. Reported as billboards, billboard_mode, billboard_blend, billboard_lit,
# billboard_hidden, billboard_size and billboard_triangles (2 per visible quad, so fill can be
# attributed). Rejected with --mesh (the grid is laid out against the procedural cells), and every
# billboard modifier is rejected without --billboards, so no row can look like a sprite measurement
# without being one; --billboard-hidden above --billboards exits with the usage error.
# --ropes 1..512 places that many instances of the shipped rope geometry - the hexagonal prism
# libs/game_scene/scene_3d.cpp:648-684 builds (12 side vertices, two 6-fan caps, 24 triangles), rebuilt
# vertex for vertex - on the procedural grid cells in cube order, 0.6 towards the camera so a segment
# hangs in front of its cube. One GPU mesh serves every segment, mirroring the runtime sharing one mesh
# across a rope's segments (scene_3d.cpp:1243-1252). Segment shape is the shipped default rope's: 0.125
# long (Rope3D spans 2 units at segments=16) and --rope-radius/100 wide (Rope3D::radius defaults to .04,
# so the default flag value is 4). The bench leaves every segment on the renderer's default
# MeshRenderOptions3D (Gouraud, perspective, double-sided) - the same struct Rope3D's own visual defaults
# give - so the option ladder can be measured against it. --rope-single culls back faces only;
# --rope-match applies the run's own full option set, which is what an author gets by setting the level's
# shading on the rope as well. The two modifiers are mutually exclusive. Reported as ropes, rope_radius,
# rope_single, rope_match and rope_triangles (24 per segment). Rejected with --mesh and with --draw (a
# prefix of a list where ropes come first is not the far part of the level), and every rope modifier is
# rejected without --ropes.
# --rooms 1..64 re-lays the procedural cubes as a chain of equal rooms along the view axis
# (room r's front layer at z = 9 + r*(depth+3)) so a zone is one contiguous run of submissions,
# which is the shape a portal pass needs. The same cube count stays the same workload: each room
# holds cubes/rooms cubes on its own grid_side grid, so per-room density matches the single-grid
# fixture at that count. --meshes must be a multiple of --rooms. Room 0's bounds run back behind
# the eye because the fixture's camera has always stood at the origin, and the far plane widens to
# cover the whole chain - otherwise the renderer's existing frustum cull already declines the far
# rooms and the rows measure the far plane, not the pass. --rooms 1 keeps the historic single grid,
# so it reproduces the pre-existing layouts and their checksums. Boundary walls: --portals 0..rooms-1
# makes that many boundaries doors (no wall at all, aperture = the whole cross-section) and the rest
# solid rects across the room, placed inside the room in front of them. The walls are what make an
# unreached room genuinely invisible: skipping a room behind a solid wall must draw a byte-identical
# frame, and a door-shaped hole in a closed boundary would leak it and turn the saving into a visual
# change. --visibility selects the arm: 0 no pass (what the scene does today), 1 pass runs every
# frame and the full list is still submitted (the mechanism's price alone), 2 pass runs and only
# reached zones plus unzoned submissions are handed over. The pass is the SDK's own culling
# primitive - sdk::Frustum3D(camera) and intersects_box - plus a flood fill over boundaries that
# are open, in view and lead to a zone in view, with no allocation per frame. Reported as rooms,
# room_side, room_layers, per_room, portals, walls, groups_per_room, visibility, zones_visible
# (+min/max), zone_submissions (+min/max), zone_triangles and room_far_plane, with a separate
# zone_pass_wall timing so arm 2's saving can be separated from its cost. --rooms rejects --mesh,
# --ropes, --billboards, --draw, --shift-z, --occluder and --sync, and --visibility requires --rooms.
# --sync 0|1|2 prices the scene's per-draw render-state re-apply. 0 sets each instance's options and
# shadow flag once at placement; 1 re-applies the identical struct before every measured frame (what the
# scene used to do); 2 re-applies while toggling vertex_colors and the shadow flag, so a renderer holding a
# per-instance options cache would miss and take the full setter walk. All three arms are pixel-identical
# by construction (the toggles are inert without --vertex-colors and --shadows, which --sync 2 therefore
# rejects), so the comparison is pure overhead. Note for re-deriving records: the shipped Renderer3D holds
# no such cache, so 1 and 2 time identically here - miyoo-render-sync.json's sync=2 rows come from the
# build that did, and that build no longer exists. Reported as sync.
# --capacity live..4096 raises Config3D::max_instances above what the run places, at
# identical geometry and identical pixels, to price render()'s walk over unused instance
# slots. Values below the live instance count are rejected with an explicit message rather
# than silently dropping geometry. --render-list switches the measured call to
# render_scene() with the placed handles, which is the form GameScene3D uses; it and
# render() must produce identical pixels at any capacity, so a checksum that differs between
# them is a bug, not a cost.
# --meshes 1..cubes splits the procedural fixture's cubes into that many contiguous groups,
# each becoming one mesh plus one instance, so mesh count and instance count move together
# the way merging moves them in a real scene. Cube positions are baked into the vertices, so
# every cube stays in the same world cell and only the submission count changes; renderer
# capacity (max_meshes, max_instances) is raised to cover the split. It is rejected with
# --mesh, since a loaded model is already one mesh per primitive. Splitting is not
# pixel-neutral: create_mesh quantises positions against each mesh's own largest coordinate,
# so each group snaps its vertices differently and runs report a different checksum.
# --shadows turns on ground shadows for every placed instance. The fixture's default
# directional light {0,0,1} is parallel to a horizontal receiver and casts nothing, so
# --shadows implies --sun (a unit downward light); compare --sun against
# --sun --shadows to change exactly one thing. Runs report light= and shadows=.
# --cubes takes any count from 1 to 512; copies sit on the smallest cubic grid that
# holds them, so an exact triangle budget is expressible (--cubes 125 is 1,500
# procedural triangles; 1/64/512 keep their historical 1x1/4x4/8x8 layouts).
# See docs/3DPerformance.md "A Nintendo DS triangle budget at one gigahertz".
# Compare checksums only between builds with identical BLIT3D_WIDTH, BLIT3D_HEIGHT and
# BLIT3D_BANDS, and at the same --frames. --frames matters because the fixture drives the
# camera from the frame index (phase = i * 0.075) and reports the checksum of the LAST
# rendered frame, so a frames-16 run and a frames-8 run of one build end at different
# camera poses (the same 160x120 configuration is 4eae12660f9e4b91 at 16 and
# e3affe509182dfc9 at 8). BLIT3D_RENDER_THREADS never changes the framebuffer. BLIT3D_BANDS
# changes pixels only on Gouraud paths, in steps of band height (double-sided Gouraud model
# at 320x240 frames 16: d31435388955435c at bands 1/2/4, 870003750815221e at 8,
# 95cfc79a78691696 at 16); a Flat or Unlit scene is pixel-identical at every band count.
# A default host build (8 bands, 1 lane) is therefore a valid parity partner for a
# 4-band 2-lane ARM build only for Flat/Unlit configurations.
```

After adding or editing anything in `tools/three-d-checks/*.json`, re-audit the records:
they are the evidence `docs/3DPerformance.md` quotes, and every stored percentage must
still follow from its own samples.

```sh
python3 tools/three-d-checks/audit_records.py
```

A new comparison must name both sides with `base_config` and `compared_config` covering
every option axis; comparing by checksum alone is rejected, because configurations proved
pixel-identical share a checksum.

Bare device compile/link check (Linux/WSL; STM32 160x120 & 320x240, T113 320x240):
```sh
bash tools/check-3d-devices.sh build/three-d-devices
```

*(Windows multi-config generators: pass `--config Release` to `cmake --build`, `-C Release` to `ctest`, and keep `BLIT3D_CPU_PROFILE=OFF` and `BLIT3D_CHECKS_SANITIZERS=OFF`.)*

## 6. Performance & Stopping Rules

- **Correctness first:** A faster run that alters pixels, depth, lighting, shadows, or simulation is a bug, not an optimization.
- **Like-for-like only:** Never compare Debug, sanitizer, `BLIT3D_CPU_PROFILE=1`, or `BLIT3D_RASTER_PROFILE=1` runs against an uninstrumented Release baseline.
- **Never conflate metrics:** `blit_renderer_bench` measures offscreen `render()` capacity only (no presenter, no simulation, no LCD). Owner/worker lane wall times overlap—never sum them to get frame time.
- **Stop and revert when:** an optimization fails any scoped correctness/sanitizer check, changes band-count rounding without approval, or shows parity/regression on target hardware.

## 7. Upgrading Pip3D & Adapting New Upstream Features

When pulling a newer Pip3D/PipCore revision (e.g., skeletal animation, new lighting/shadows, or upstream particles/physics):

1. **Stage locally first:** Clone the candidate upstream commit outside the SDK and pass `-DFETCHCONTENT_SOURCE_DIR_PIP3D=...` (and `PIPCORE` if updated) to a fresh build dir. Never edit vendor files in place.
2. **Audit the explicit source list (`libs/three_d/CMakeLists.txt`):** Diff upstream's new `.cpp` files and add only what `Blit3DPip3D` needs. Keep `SOURCE_SUBDIR _blit3d_no_upstream_cmake`—never pull in ESP-IDF component registration, FreeRTOS/DMA drivers, or upstream asset prebuilds.
3. **Walk the overlays in order (`libs/three_d/Dependencies.cmake`):**
   - For each overlay whose upstream file changed, **diff the upstream file first**.
   - **Drop** an overlay only if upstream genuinely fixed the same bug/invariant (verify with the existing regression test—never assume).
   - **Re-port** still-needed overlays under the new commit suffix (e.g., `*<new8hex>.cmake`), updating both normalized-LF input and output SHA-256 pins after reviewing the generated diff.
   - Check `ThreadState*` carefully: any new upstream global/static mutable cache or scratch buffer must be isolated per lane for `BLIT3D_RENDER_THREADS=2`.
   - Check `TexturePerspective*` and `RasterSafety*`: verify both ordinary and Lightmap paths, plus Smooth/Phong wide fallback.
4. **Expose new features cleanly across the C++17 boundary:**
   - Keep all Pip3D/PipCore types private inside `three_d.cpp` / `physics_3d.cpp`.
   - Expose new capabilities through plain value structs and opaque handles in `three_d.hpp` / `physics_3d.hpp` (no exceptions, no per-frame heap allocation, explicit `Error3D` + capacity budgets, prepare outside `render()`).
   - Mirror editable scene properties in `libs/world/three_d_components.*` and `libs/game_scene/scene_3d.*`, then update editor inspection/previews only after headless `Blit3D` + `Scene3D` tests pass.
5. **Gate before keeping:**
   - Pass Section 5 Host Release + Linux 2-lane ASan/UBSan (`Blit3D.*`, `Scene3D.*`, `GameScene.Motion*`) and `tools/check-3d-devices.sh` (STM32 + T113 compile/link).
   - Add focused regressions for the new feature (plus pixel/depth checks if rendering changed).
   - Run like-for-like 1 GHz target-device checks before claiming any speedup; update `Dependencies.cmake` archive URLs + SHA-256 pins only once all gates pass.
