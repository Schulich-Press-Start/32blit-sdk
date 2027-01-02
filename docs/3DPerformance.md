# 3D performance engineering

This reference covers the public SDK software renderer, scene update path and their regression checks. It distinguishes correctness invariants from performance observations: a faster run is not an optimization if it changes the image, simulation, resource ownership or presentation contract. See [SDK conventions](SDKConventions.md#optional-3d-rendering) for the public API and saved project settings.

## Retained design and invariants

| Area | Retained mechanism and reason | Preserve when changing it |
|---|---|---|
| Preparation and ownership | Prepare meshes, textures, per-instance caches, queues and sprite timings before publication. Share immutable decoded assets and prepared clip timings; retain validated scene assets within the cache budget. | No asset decoding, uploads or new scratch allocation in rendering/playback. Failed preparation/reload leaves the previous world and resources usable. Reload creates a new asset generation; cache reuse must not bypass validation of new data. Payload budget is not total RAM. |
| Mesh projection | `MeshProjection498ceee4.cmake` retains chunk-granular vertex caches, including meshes spanning several chunks. Prepare each visible chunk once instead of thrashing one window across bands. | World positions/normals follow the instance pose; screen projections follow every camera frame. Shared geometry does not mean shared mutable instance scratch. Preserve clipping, lighting, depth, sampling and draw order. |
| Vertex colours | `VertexColor498ceee4.cmake` reads an optional renderer-owned RGB8 array per face corner (source face order) once per face; uncoloured instances select the original face body once per chunk. See [Vertex colours](#vertex-colours). | Meshes without colours add no storage and no per-face or per-pixel work, and render byte-identically. White corners multiply by exactly 1.0. Smooth (Gouraud) feeds per-corner colours into the existing per-corner lighting; Flat/Unlit/Phong/lightmap use the rounded corner average once per face. No per-frame allocation. |
| Shiny metal | `MetalReflection498ceee4.cmake` and `detail/reflection.hpp` turn each corner's mirror direction into a place in a small picture and draw it with the ordinary textured spans. See [Shiny metal: one picture, looked up at the corners](#shiny-metal-one-picture-looked-up-at-the-corners). | Instances without a reflection take the code they took before, chosen once per instance. Compare the machine code of `drawMeshInstanceBanded` and `fillTexturedCorners` with the old build after any change here. Strength 0 is the normal material to the last bit. Pictures are filled at load or when the sky changes, and a few rows per frame while a painted sky turns; both lanes only read them. |
| Ground shadows | `detail/ground_shadow.hpp` projects each caster once per pose and light, picks the faces to draw once per view, and marks covered pixels in a one-bit mask per band. The mask is shaded after all casters. See [Ground shadows: fewer faces, one mask](#ground-shadows-fewer-faces-one-mask). | Horizontal ground receivers only, explicit directional light and independent instance caches. Do not reject a visible projected shadow merely because its caster is outside the source frustum. A ground pixel darkens at most once per frame. Respect opaque/cutout foreground depth; no new point-light or arbitrary-receiver semantics. |
| Textured spans | `TexturedSpan498ceee4.cmake` specializes the simple base-texture path; `RasterSpans498ceee4.cmake` connects its real inner loop to the scalar/NEON helper. Triangles with no covered rows skip reciprocal/UV setup after the original degeneracy check. Perspective texture coordinates are corrected separately from same-image optimizations below. | Preserve coverage, depth/light/mip subdivision boundaries (at most 16 pixels), RGB565 channel rounding, wrapping, depth comparisons and return semantics. Varying perspective UV must follow the pixel-centre projective planes, not a linear chord between chunk endpoints. Preserve affine and PixelArt behavior and the general mip/fog path. |
| Billboard spans | `detail/billboard_span.hpp` draws sprites and decals eight pixels at a time; `Billboard498ceee4.cmake` chooses it once per triangle and keeps the per-pixel loop for fog, light that varies over the triangle and perspective outside the helper's limits. See [Billboard spans](#billboard-spans-eight-pixels-at-a-time). | Pixels and depth equal the per-pixel loop's, including the rounding of its running sums and divisions. Alpha billboards read depth and never write it. |
| Shadow shading | `detail/shadow_mask.hpp` tests and blends the covered pixels of a band in groups of eight, scalar or NEON. | Receiver depth must match the ground within `ground / 256 + 4` in both directions, and cleared pixels never match. Keep the packed-channel blend rounding. Depth is read, never written. Each lane owns its mask, reserved with the renderer and empty between bands. |
| Raster bounds | `RasterSafety498ceee4.cmake` uses floating edge accumulation and clips before narrowing. A shallow screen-bounded edge can overflow the upstream signed 16.16 slope. | This is correctness, not a removable safety tax. Exercise shallow/near-horizontal edges and all supported profiles; leave shading and depth semantics intact. |
| Two rendering lanes | The existing persistent worker and owner claim remaining disjoint bands from a bounded atomic counter. Band zero stays with the owner to preserve frame-epoch setup; immutable geometry/textures are shared and mutable renderer/instance scratch remains private. | `render()` completes all writes before return. Worker stop drains work before join. Public API/session ownership remains one calling thread. Single-lane production builds do not gain a renderer thread dependency. No new threads, per-frame allocations or per-band barriers. |
| Scene update | Retain the first complete per-step component poll/validation/synchronization. An object whose live component bytes equal its checked copies skips the per-component checks, and world poses are rebuilt only for objects whose transform, parent link, liveness or parent pose changed. After the `Motion3D` loop, follow only the transforms it wrote. | External component edits, hierarchy changes, invalid data and removals must still be observed. Actual SDK motion still requires synchronization before physics/animation consumers. Never infer an unchanged world merely from an empty motion pool: games write component memory directly, so every poll reads all of it. Code that writes an object's transform or world pose calls `pose_changed()`, and a failed rebuild keeps those marks. Physics, sprite animation and fixed-step counts stay intact. |
| Timing and interpolation | Fixed 10 ms simulation is independent of render targets. Late render slots are skipped; deadlines are rebased rather than adding an unnecessary full-slot sleep. Optional pose history derives render poses from completed simulation endpoints. | No reduced tick rate or catch-up drawing bursts. Interpolation never mutates authoritative world/physics state, adds at most one update interval of visual history, and resets on scene replacement, teleports and camera cuts. Paused modal UI resets the clock instead of accumulating paused debt. |
| Sampled render hierarchy | Reuse the already validated authoritative world matrix when a local pose and its ancestors are not sampled away from that state. | Still poll/validate live components and invoke the sampler. A sampled ancestor must move descendants with unchanged local poses. Reparenting, interpolation disable/reset and invalid later edits must remain observable. |
| Native framebuffer wake | `FramebufferWait` borrows the backend descriptor. On millisecond-or-coarser kernels, measure two successful standard framebuffer vblank waits during display initialization; select vblank only when its predicted arrival precedes the timer's predicted wake. Successful sleeps calibrate the shared timer-tick phase. | High-resolution kernels retain timed sleep. Unsupported/non-progressing probes and later driver failures fall back to sleep; interrupted waits return without retrying and interrupted sleeps do not train the phase. Reset discards calibration. No thread, spin loop, heap storage, panel mode change or proprietary API. DRM keeps its event-based wait. |
| Diagnostics | Linux-only `BLIT3D_CPU_PROFILE` is a private implementation/build option, off by default, with a second runtime opt-in. Accumulate summaries rather than logging each frame. | No profiling clock reads or summary output with the runtime switch disabled. Keep vendor types/macros and C++20 private; consumers remain C++17. |

Resolution, texture filter, lighting, culling, shadows, render target and lane count are separate controls. A quality reduction can be a valid game setting, but is not evidence that an equivalent renderer got faster. The measurements below did not lower resolution, quality or simulation frequency.

### Pixel Art sampling and reprojection edges

Repeated power-of-two mesh UVs preserve their fractional texel and wrap the bounded integer part with a mask instead of calling `fmod`. Coordinates outside the signed-int conversion range retain the original `fmod` fallback. Atlas clamps, boundary footprints, premultiplied alpha and RGB565 rounding are unchanged; do not remove opaque normalization merely because its coverage is mathematically one. Floating-point normalization affects channel half-ties, so that shortcut was rejected rather than changing the image for speed.

The mesh Pixel Art rasterizer also prepares the three projective-plane row origins once per row rather than recalculating them after every depth-buffer store. Pixel-centre perspective division and per-pixel footprints remain unchanged. The versioned overlays retain their full input/output hash chain; downloaded vendor sources are not modified.

An isolated Cortex-A7 sampler comparison at 1 GHz measured approximately 509 ns before and 355 ns after over 150,000 calls, with matching checksums. A separate 200,000-sample comparison found no output differences. These are sampler costs, not whole-frame timings or LCD frame rates. Measure a running scene separately with reference-frame capture disabled: diagnostic reference renders add substantial work and age the frames used for reprojection.

A four-channel NEON/FMA accumulation experiment matched 1,310,720 colour/alpha comparisons but was slower in every measured sampler fixture on this CPU. Wrapped opaque sampling was approximately 267 ns scalar versus 311 ns NEON in that separate fixture. It was not retained; exact SIMD output alone is not evidence of a speedup.

In a textured scene at 1 GHz, two rendering lanes, Gouraud lighting and a 352x264 render cropped to 320x240, reference-capture-disabled native Pixel Art rendering measured 44.9 ms before versus 44.4 ms after. That small short-run difference does not establish a substantial game-level gain. The final nearest-filter run measured 23.9 ms per native render. Pixel Art completed approximately 59.7 presentations per second through reprojection, not 60 newly rendered 3D frames per second. The sampler microbenchmark improvement must not be presented as a corresponding whole-scene speedup, or as proof that guard exhaustion is solved by performance alone.

Reprojection also checks current-camera ground bounds before borrowing neighbouring pixels for an edge crack. An unfilled edge pixel looking beyond the mapped ground must receive the background, not stretched ground, even when both crack neighbours contain pixels. Existing splatted foreground remains untouched. Horizontal, vertical and diagonal camera motion have focused regression coverage. This does not reconstruct hidden geometry or guarantee artifact-free warping after an arbitrarily large movement exhausts the guard band.

Quality-aware reprojection inspects raw keys before any fill. Its broad-gap defaults require both a span larger than 8 screen pixels and unreliable missing coverage larger than 5% before refreshing. With one criterion disabled by 0, the remaining criterion decides; both 0 disable the policy. Known background and single-pixel cross-neighbour cracks are excluded. Decisions are stateless: rejecting one candidate never forces a later acceptable candidate to wait. A stationary old image is not rejected for its age.

A rejected candidate is replaced immediately by a fresh current-camera render, without prediction, followed by current dynamic overlays. The pending packet is submitted once, worker failure propagates without retries, and colour/depth are cropped together. Existing scene/camera-cut checks still invalidate old source images independently. `QualityRefresh` (trace kind 5), `missing_pixels` and `fill_span_px` distinguish this wait from ordinary warping. This can lower presentation cadence in difficult areas; it is not free frame generation or an adaptive reduction in rendering quality.

Inspection shares the fill's ground-ray rules, skips four already-filled keys at a time, and uses constant scratch (four small column summaries for vertical inspection), not an image-sized work buffer. Preparation reserves packet and overlay storage for both ordinary and refresh paths. No hot-path allocation or per-frame logging is introduced.

**Rejected policy, retained as regression evidence:** the original 4-pixel OR 2% gate also latched into native rendering until two half-limit assessments passed. It rejected harmless Nearest gaps and caused a feedback loop: waiting reduced cadence, increased inter-frame motion, and encouraged more refreshes. The following short 1 GHz checks used that obsolete policy, two lanes, four bands, Gouraud lighting, a 352x264 render cropped to 320x240, native audio and reference capture disabled:

| Camera/workload | Filter | Completed presentations/s | PCM underruns |
|---|---|---:|---:|
| Stationary textured scene | Pixel Art | 59.7 | 0 |
| Horizontal camera motion, lighter map | Pixel Art | 22.9 | 0 |
| Vertical camera motion, heavy map | Nearest | 19.8 | 0 |
| Vertical camera motion, heavy map | Pixel Art | 9.0 | 0 |

These are short checks, not thermal or scanout guarantees. No accepted warp exceeded either configured limit in those traces. Two rejected heavy-map frames were captured separately and matched their fresh native reference images byte for byte, including the character overlay. Small accepted warps remain approximations; the gate does not detect every reprojection error. A scripted connected-map crossing completed its seam in 39.7 ms with no PCM underruns.

Fresh-frame waiting initially starved the native audio producer (65 underruns in a short moving-camera check). The optional owner-thread `wait_service` now feeds that backend outside the render queue lock during waits; the corresponding check and the normal-motion cases above then had zero underruns. Do not move game audio callbacks onto an arbitrary worker or hide this with increased buffering. A separate unrestricted heavy-map comparison reached 59.7 presentations/s but had 79 PCM underruns, so it is not an acceptable full-system performance result. Startup asset preloading also produced two underruns with zero 3D frames; servicing reprojection waits does not service unrelated blocking asset loads.

**Correction:** monitoring without forced refreshes showed why the old policy was over-sensitive: at 59.7 presentations/s, the known-good Nearest case had a 90th-percentile span of 6 pixels and missing coverage about 3.6%; Pixel Art reached 18 pixels and about 8%. The replacement 8-pixel AND 5% policy has no native-render latch. At 1 GHz it kept Nearest at 59.7 presentations/s with zero quality refreshes in both the moving heavy-area test and a sweep through the former peak-triangle location. The corresponding Pixel Art run reached 27.0 presentations/s, with 24 quality refreshes among 146 post-warmup presentations, instead of remaining stuck at the old 9.0. No accepted warp exceeded both criteria. The two Nearest runs had zero PCM underruns; the Pixel Art run recorded one. These thresholds are empirical reconstruction-risk heuristics, not a promise of perfect images or proportional FPS scaling.

A separate private visual comparison replaced the 48-triangle tree models with original-art camera-facing cutout sprites (2 triangles/tree before clipping), preserving roots and gameplay. It was not the unrecovered old 12,492-triangle mesh scene. Linked overworlds required up to 489 entities, 375 total billboards and 541 material-primitive draws before culling; the isolated comparison executable reserved 512 entities/objects, 1024 draws and 1024 shared billboards. Ordinary game defaults were unchanged.

Using that same higher-capacity executable at 1 GHz, the cube/sprite Nearest cases completed 38.8/38.3 presentations/s; Pixel Art completed 19.7/19.4. The comparison recorded substantial PCM underruns (104 to 188) and is an experimental visual test, not a production-ready performance improvement. The ordinary-capacity Nearest control still completed 59.7 but recorded 51 PCM underruns in that later run; audio cannot be claimed reliably clean, and its cause was not isolated here. The comparison therefore cannot be used to claim that lower triangle count alone improves full-game throughput, or that its slowdown requires more reprojection correction; it needs separate runtime/audio profiling. Native image captures confirmed the original sprite silhouettes and transparency in the running 3D scene.

CPU-stage profiling at 1 GHz isolated two general SDK costs behind the Pixel Art and large-entity slowdowns: perspective Pixel Art fell back to the unspecialized raster loop (68.4 ms vs 35.9 ms on Nearest; 49.1 ms vs 30.1 ms on sprite trees), and `Scene3D::runtime_values` re-queried all 14 component pools, re-ran 10 membership scans and re-validated unchanged components for all 489 entities on every 100 Hz tick and frame (~2.5 ms/tick + 3.4 ms/frame). Routing perspective Pixel Art through the fast span loop with an opaque sampling fast path, skipping re-validation on byte-identical cached components, gating structural scans on `World::structure_version()`, and returning unchanged poses directly in `MotionInterpolation::sample` raised 1 GHz throughput to **59.7** (default Nearest, 0 refreshes), **47.9** (default Pixel Art, up from 27.0, 8 refreshes), **49.2** (sprite-tree Nearest, up from 38.3), and **40.1** (sprite-tree Pixel Art, up from 19.4) presentations/s. Default Pixel Art captures showed no top-edge smear; flat camera-facing tree billboards still produce occasional localized vertical disocclusion streaks (25–65 px, under the 5% area gate), and PCM underruns remain unresolved under load (14–174 across 12 s runs).

### Backend-specific boundary

The measured Miyoo presenter is a deployment-specific hybrid: exact CPU integer 2x nearest scaling and NEON colour conversion, followed by MI GFX conversion/copy with 180-degree rotation. Rendering is 320x240 and the physical framebuffer is 640x480. The helper validated RGB24 and SDK RGB565 at both source sizes before use, used reusable buffers and synchronous DMA completion, and did not change panel mode or pan. This is context for the measurements, not a new portable SDK HAL or a redistributable vendor implementation.

SDK RGB565 has red in the low five bits. Do not substitute a similarly named vendor pixel format without checking actual channel output. CPU integer scaling also keeps exact nearest-neighbour replication independent of hardware-scaler conventions. Backend changes need generated primary-colour/checker patterns, dimension/stride/rotation checks, and completed-transfer validation, not just a successful API return.

## Rejected alternatives and interpretation traps

- **BGR565 shortcut:** the vendor call returned success but the colours were wrong. It was removed. Success/fence completion proves neither colour layout nor the intended image.
- **Contiguous fixed band assignment:** the earlier tested alternative did not establish an improvement. The new shared-remaining-band schedule is different from both fixed contiguous and fixed alternating assignment.
- **Pinning the renderer owner:** not retained. Preserve OS placement of the calling/game thread. Worker-only Linux affinity remains an explicit deployment option (`BLIT3D_RENDER_WORKER_CPU`, default `-1`); the measured private configuration selected CPU 1. Do not hard-code that CPU for other devices or CI.
- **Treating completion wait as the bottleneck:** the measured worker wait consumed very little CPU and the owner did more rendering work. Waiting includes unfinished worker execution, not just lock/notification overhead. A shorter wait alone is not a faster frame.
- **Removing all scene synchronization:** invalid. The retained optimization removes only demonstrably redundant second synchronization, not the first validation/poll or simulation work.
- **Busy-spinning to hide coarse sleeps:** not the SDK policy. Opportunistic framebuffer vblank wakes reduce avoidable sleeping without burning a core or changing the 100 Hz simulation. Proper high-resolution timer support remains an OS bring-up concern.
- **Blind per-loop vblank waiting:** the first trial with post-update frame timestamps fell to about 31 completed presentations/s at 1.2 GHz. Waiting for the next refresh after a late frame can lose an entire extra refresh. Retain the earlier timer wake when appropriate, and timestamp the whole frame before fixed-update work, not only its render callback.
- **Calling duplicate presentation or interpolation a new motion frame:** a held image or second copy of the same pixels does not increase unique scene updates. Interpolation still rerenders geometry and cannot make an over-budget software render fit 16.67 ms.
- **Reading a DMA fence as vblank:** MI GFX completion says the copy finished, not that the LCD scanned a complete new image. Without scanout evidence, use completed presentation throughput, not unique displayed FPS.

## Measurement definitions

| Metric | Definition and caveat |
|---|---|
| Completed-frame rate | `completed_intervals * 1e9 / elapsed_ns`, measured from an already-completed anchor presentation to the final completed presentation. Exclude warmup explicitly. It is not necessarily panel refresh or unique scanned-out images. |
| Fixed-update rate | Fixed steps in the same interval divided by elapsed time. Count steps, not calls to a tick wrapper that may catch up several updates. Short-window boundary effects can put it slightly above/below 100 Hz. |
| Stage wall time | Elapsed monotonic time, including preemption, stalls and waits. Record clock resolution. Summaries nested inside scene/runtime/renderer totals overlap; do not sum them as independent work. |
| Thread CPU time | Time executing on the measured thread, excluding sleeping/descheduling. Divide a stage's `cpu_ms` by its `cpu_samples` only when those samples cover the intended scope. A CPU delta must be taken on the same thread. |
| Process CPU time | CPU consumed by all process threads. The procedural benchmark uses `CLOCK_PROCESS_CPUTIME_ID` on POSIX and `GetProcessTimes` on Windows. It can exceed frame wall time with two lanes; it is not presentation time or owner-thread time. |
| Worker start latency | Wall time between submission and worker start. Cross-thread thread-CPU subtraction is meaningless; the profile reports no CPU samples for this stage. |
| Renderer capacity | Completed offscreen renders per measured time, without the presenter or normal pacing. CPU-only capacity is not game-loop capacity or displayed FPS. |
| Real-presentation capacity | Completed render plus the real copy/conversion/IPC/fence path, with intentional render limiting removed for diagnosis. Still not proof of unique LCD frames. |
| Frame consistency | Distribution of completed interval/work durations, with sample count, warmup, median, p95, p99, maximum and missed-deadline count. Aggregate averages and one maximum do not supply a percentile distribution. |

The Linux profiler reports total calls, wall/CPU totals, CPU sample count, maximum wall duration and both clock resolutions. It reports at teardown; its lifetime may include warmup even when a separate presenter sampler excludes warmup. Compare counts before combining records. Owner/worker lanes overlap in wall time; renderer total CPU covers the owner, not the sum of both lanes. Likewise `tick`, `game_update`, `Scene3D update_total` and its substages are nested.

On the measured stock Miyoo kernel, `CLOCK_MONOTONIC` reported **10,000,000 ns** resolution and thread CPU time reported **1 ns**. Eight-sample sleep probes requesting 1, 2 and 5 ms averaged approximately 10 ms; a 10 ms request averaged approximately 20 ms. These are short local probes, not a universal sleep guarantee. Nanosecond units/decimal formatting do not imply nanosecond wall-clock accuracy. Check kernel `CONFIG_HIGH_RES_TIMERS`, the clock source and actual wakeup behaviour on a new OS image.

### Compiler and profile controls

Use Release for performance comparisons and retain compiler ID/version, full flags, target architecture/ABI, build configuration, sanitizer state, vendor revisions and SDK revision. Blit3D's private implementation requires C++20; its public interface and benchmark consumer use C++17. Compiler-specific optimization/runtime-check choices can make Debug unsuitable for timing comparisons. Sanitizers establish correctness coverage, not representative device speed. Do not compare sanitizer or profiling-on throughput to an uninstrumented baseline as if only the optimization changed.

**Existing vendor warning:** a native GCC 15.2 Release build of the unchanged pinned Pip3D source reported `Pip3D/Physics/Collision/GJK.hpp:80:28: warning: 'void* __builtin_memcpy(void*, const void*, long unsigned int)' writing between 288 and 77309411292 bytes into a region of size 144 overflows destination [-Wstringop-overflow=]`. The reported assignment is `tmp[i] = simplexBuf[i]`, after `GJKVertex tmp[4]` at line 78. This pre-existing vendor-code warning needs independent review: it is neither evidence that the SDK optimization introduced a failure nor established to be a false positive or a runtime fault. Related scoped physics/scene ASan+UBSan checks passed in the recorded local verification, which does not prove every GJK input safe. The public Release headless build may emit the same diagnostic; no warning suppression or weakened correctness check is part of this reference.

One executable has one framebuffer/band profile: 160x120, 320x240, 480x272 or 640x480. Bands must divide the height, with at least nine rows each. The public headless driver defaults to the SDK profile unless overridden; specify width, height and bands explicitly in performance experiments. A saved project's `render3d` choice can override stale CMake cache values in game builds. Record effective values, not just requested flags. `PIP3D_SIMD=0` does not mean the SDK's own ARM NEON span helpers are disabled.

Build Linux diagnostics with `-DBLIT3D_CPU_PROFILE=ON`, then set the environment variable to exactly `BLIT3D_CPU_PROFILE=1` **before process startup**. The runtime opt-in is cached. An ON build without runtime opt-in should remain quiet; an OFF build cannot be enabled by the environment. Keep the final normal executable uninstrumented when making a normal-game throughput claim.

Raster work counts are a separate diagnostic: build with `-DBLIT3D_RASTER_PROFILE=ON` and opt in with `BLIT3D_RASTER_PROFILE=1` before startup. This adds read-only depth/receiver observations and row/chunk histograms, not a faster renderer. It deliberately adds work; never use its FPS as a performance result. Both build-time profile options default OFF. The pinned overlay checks the vendor source before inserting observations; changing the vendor revision requires revalidation, not relaxing its hashes.

`tools/three-d-checks/linux_pmu.hpp` provides optional Linux user-space hardware-event pairs for diagnostic harnesses, without linking them into games. Select cycles/instructions, cache references/misses, or branches/misses separately; limited PMUs may not schedule a large group. It enumerates existing threads before warmup, excludes kernel/hypervisor execution and reports enabled/running times. Only positive-time groups with at least 95% running coverage and a nonzero primary count are marked usable. Check `usable=1` on every included thread; do not treat uncounted zeros as evidence. Thread creation after attachment requires a new measurement. Kernel support and permissions remain device-specific.

## Observed local evidence

These are sanitized numerical extracts from local `miyoo-presentation-study/results.json` and `miyoo-cpu-study/{results.json,update-cpu-savings.json,profile-moving.json,profile-static.json,final-normal-moving.json}`. They describe a private game workload, not a redistributable benchmark fixture. No ROM-derived image, asset, source or raw private log is required or included here. The records do not supply a complete compiler/commit manifest; therefore these historical samples are context, not a fully reproducible public performance baseline.

All rows below used a **1 GHz** Miyoo setting, not the separate 1.2 GHz capacity method described later. The renderer/presenter path was 320x240 to 640x480, with a 60 Hz requested render target and fixed 10 ms updates.

| Observation | Before | After / observed | Sample boundary |
|---|---|---|---|
| Static completed-presentation throughput | 33.106/s, 724.947 ms | 50.675/s, 473.610 ms | 24 completed intervals per variant; short, different runs |
| Separate static image-check throughput | 42.016/s, 285.605 ms | 46.467/s, 258.246 ms | 12 intervals per variant; source image bytes identical |
| Moving presentation sample | — | 51.693/s over 928.555 ms | 48 intervals; not the post-update-optimization sample |
| Scene update moving CPU/step | 1.45723 ms | 0.80233 ms; 44.94% less | Mean per fixed step from local before/after profile aggregation |
| Scene update static CPU/step | 1.45060 ms | 0.79250 ms; 45.37% less | Mean per fixed step from local before/after profile aggregation |
| Final normal moving run | — | 50.923 completed presentations/s; 99.458 fixed steps/s | 64 intervals over 1256.807 ms; profiling build disabled |

These rates are ratios over each sample, not the mean of per-frame instantaneous FPS. Do not merge the 12-, 24-, 48- and 64-interval windows or infer a sustained 60 FPS claim. Identical static source bytes establish the measured source-image check, not tear-free scanout, moving-image identity, or a correctness guarantee for every future workload.

The pre-optimization moving diagnostic profile accumulated **67 renderer frames** and **127 fixed steps** across its lifetime, while its completed-presentation window covered **64 intervals** after three warmup completions. Owner-lane CPU total was 540.589330 ms (about **8.07 ms/frame**), worker-lane CPU total was 413.004831 ms (about **6.16 ms/frame**), and owner-wait CPU total was 0.286660 ms (about **0.0043 ms/frame**). This supports investigating rendering work/load balance rather than claiming completion synchronization dominates. It does not show that removing the entire worker wait would remove worker execution time. The static diagnostic similarly reported about 7.72 ms owner CPU and 6.25 ms worker CPU per renderer frame.

The local records also report scoped ASan/UBSan checks with one/two lanes, profile ON/OFF checks, extra band configurations and unchanged static source bytes. Those are historical observations, not the result of a fresh CI run on a later revision. Hardware testing of the T113 is explicitly false in the presentation evidence.

## Public headless correctness and procedural benchmark

Requirements: CMake 3.21+, a supported C/C++ toolchain with private C++20 support, and network access to hash-pinned FetchContent archives on first configure. No SDL development packages, Python asset packer, local checkout overrides, display server, private project or vendor board library is needed. The driver uses real SDK Surface/scene code without a display HAL, plus the native port's headless timing/panel checks on Linux; those checks do not require libdrm.

From the SDK root, these are the two CI configurations (POSIX shell):

```sh
cmake -S tools/three-d-checks -B build/three-d-release \
  -DCMAKE_BUILD_TYPE=Release \
  -DBLIT3D_RENDER_THREADS=1 -DBLIT3D_CPU_PROFILE=OFF \
  -DBLIT3D_CHECKS_SANITIZERS=OFF
cmake --build build/three-d-release --parallel 2
BLIT3D_CPU_PROFILE=0 ctest --test-dir build/three-d-release \
  --output-on-failure --no-tests=error
cmake --build build/three-d-release --target blit_renderer_bench --parallel 2
BLIT3D_CPU_PROFILE=0 build/three-d-release/renderer-tests/blit_renderer_bench \
  --cubes 64 --frames 4 --moving-camera

cmake -S tools/three-d-checks -B build/three-d-sanitized \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBLIT3D_RENDER_THREADS=2 -DBLIT3D_CPU_PROFILE=ON \
  -DBLIT3D_CHECKS_SANITIZERS=ON
cmake --build build/three-d-sanitized --parallel 2
BLIT3D_CPU_PROFILE=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
  ASAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir build/three-d-sanitized --output-on-failure --no-tests=error
cmake --build build/three-d-sanitized --target blit_renderer_bench --parallel 2
BLIT3D_CPU_PROFILE=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
  ASAN_OPTIONS=halt_on_error=1 \
  build/three-d-sanitized/renderer-tests/blit_renderer_bench \
  --cubes 64 --frames 4 --moving-camera
```

CPU profiling is Linux-only; sanitizer support in this driver requires a GCC-compatible GNU/Clang frontend. For a multi-config generator, add `--config Release` to the build, `-C Release` to CTest and the `Release/` executable subdirectory; configure profiling OFF on Windows. Do not request Linux-only options there.

The workflow runs all tests in this focused driver, not the entire SDK suite: public 3D/render modes, raster/span/profile checks, worker lifecycle, physics, Scene3D and GameScene including update hooks, render timing and motion interpolation/runtime tests, and UI integration. No host-speed threshold, board-time expectation or image golden tied to a CPU is a pass criterion. Configure still enforces the existing dependency archive and versioned-overlay hashes.

The named `blit_renderer_bench` target is excluded from normal builds. It generates geometry and uses the public `Renderer3D` path, not a private board runtime. `--cubes` accepts any count from 1 to 512, laid out on the smallest cubic grid that holds
them (`1`, `64` and `512` land on the historical 1×1, 4×4 and 8×8 layouts); `--frames` is
1–120 (default 16), with four fixed warmups. `--moving-camera` varies the view; `--untextured` drops the checker texture (untextured Gouraud is the Smooth path), `--flat` selects Flat lighting and `--vertex-colors` gives every cube-face corner a different vertex colour; `--capture-prefix` writes a generated PPM after timing. `--mesh PROJECT_ROOT NAME` replaces the generated cubes with a real imported model: it loads `NAME` (a project-relative `.mesh.json`) through `sdk::ProjectAssets::mesh3d()`, the same loader a running scene uses, then uploads one mesh per primitive and places one instance per primitive per `--cubes` copy, keeping each primitive's authored material tint and texture. `--cubes` then counts model copies, and reported `submitted_triangles`/`meshes`/`instances` come from the loaded asset. For example, a short heavier offscreen comparison is:

```sh
build/three-d-release/renderer-tests/blit_renderer_bench --cubes 512 --frames 16 --moving-camera
```

Its versioned single-line `key=value` output includes compiler/build/profile/lane metadata, submitted workload, checksum and render wall/process-CPU min/median/p95/p99/max in microseconds. Percentiles use nearest rank; an even-sample median averages its middle pair. Small samples deliberately smoke execution and metadata, not statistically stable tails. There is no presenter, simulation or physical LCD in this benchmark, so its output is **offscreen renderer capacity**, never displayed FPS. Compare output correctness separately before interpreting speed; checksums only compare like-for-like deterministic workload/settings.

Benchmark wall samples surround `render()` only: camera changes, fixture setup, guard checks, checksum, capture and sorting are outside that interval. Process CPU surrounds the wall interval and therefore includes clock-call overhead as well as all rendering threads. Windows `GetProcessTimes` can quantize short samples to zero; retain the emitted clock identity instead of interpreting zero as free rendering. The checksum is 64-bit FNV-1a over final active RGB565 bytes, excluding padding. Capture decodes SDK red-low RGB565; it is a final generated frame, not an LCD capture. The benchmark is intentionally not registered in CTest, so the explicit named-target build and run above are required.

## Capacity and consistency experiment methods

Use a repeatable, publication-safe procedural scene for shared reproduction. Private game diagnostics may establish local deployment behaviour, but must remain outside the public source/artifact set. Preserve resolution, quality, fixed-step rate, input sequence and presentation path across before/after runs. Warm up before opening a measured interval; capture images/log summaries outside that interval. State separately whether the probe includes startup or warmup.

1. **Configured 1.2 GHz capped game:** record requested and observed clock/governor, normal uninstrumented executable and actual backend. Keep the intended render cap and 100 Hz updates. Measure completed-presentation intervals, elapsed time, fixed steps and missed deadlines over a defined repeatable moving input. This measures the configured game's achieved throughput, not the uncapped ceiling. Do not extrapolate the 1 GHz samples above by multiplying clock ratios.
2. **Diagnostic uncapped capacity:** perform two distinct runs: (a) compute-only/offscreen rendering and (b) rendering plus the real presentation path through completed copy/fence. Remove intentional backend pacing and raise the diagnostic render target above the measured capacity; retain simulation semantics and record both overrides. The local probe requests 240 Hz and removes the backend's 16,667 us minimum period; it is not mathematically unlimited. Restore normal cap/pacing afterward. Label both results capacity, not unique physical LCD frames. Do not substitute the MI fence for scanout timing or publish proprietary presenter binaries.
3. **Frame-time consistency and heavier workload:** record individual intervals or a bounded histogram suitable for documented percentiles, not just an average rate. Repeat the same scripted movement and increase a named workload dimension (instances/triangles/coverage/shadow casters), keeping other settings fixed. Record median, p95, p99, maximum, over-budget counts and duration/count. Include thermal/clock changes and distinguish update, render and presentation durations. The procedural benchmark's 1/64/512 cube settings provide a public renderer-only comparison; they are not substitutes for complete-game consistency measurements.

### Observed capped, capacity and consistency results

These observations predate the native pacing correction below.

The following short on-device samples use the same uninstrumented Release executable, two render lanes, four bands, 320x240 rendering, 640x480 output, interpolation enabled, nearest-filtered ground and deterministic movement at the unchanged 100 Hz simulation rate. Each row measures 120 completed intervals after six warmup completions. CPU/profile instrumentation is compiled out. GFX completion includes the real conversion/copy/IPC/fence path; RAM completion skips presentation entirely but retains rendering and game updates.

| Workload / mode | Clock | Completed intervals/s | p50 ms | p95 ms | p99 ms | Maximum ms | Intervals over 16.667 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Town, normal 60 Hz target | 1.0 GHz | 50.785 | 18.421 | 26.157 | 31.316 | 33.463 | 109/120 |
| Town, normal 60 Hz target | 1.2 GHz | 49.675 | 19.933 | 24.604 | 27.252 | 27.441 | 114/120 |
| Town, normal target, repeat | 1.2 GHz | 50.033 | 19.937 | 23.507 | 25.430 | 25.863 | 113/120 |
| Town, diagnostic RAM | 1.2 GHz | 95.144 | 10.337 | 11.618 | 12.662 | 13.253 | 0/120 |
| Town, diagnostic GFX | 1.2 GHz | 64.265 | 14.877 | 19.570 | 19.724 | 21.376 | 26/120 |
| Route, diagnostic GFX | 1.2 GHz | 38.684 | 25.628 | 27.961 | 30.908 | 34.025 | 120/120 |
| Route, normal 60 Hz target | 1.2 GHz | 38.848 | 25.582 | 26.617 | 30.080 | 30.421 | 120/120 |

Raw interval sums match the logged elapsed nanoseconds for every included row; percentiles use nearest rank. Fixed updates remain approximately 100/s (99.877–100.482/s over these short windows). The governor and observed starting CPU frequency were checked for each case; the existing 1.2 GHz ceiling and original `ondemand` policy were restored after every run. No thermal sensor was exposed at the standard thermal-zone paths, so thermal stability is not established.

The normal-versus-diagnostic Town comparison exposes pacing/wakeup losses; the coarse-sleep probes above support investigating OS timer behaviour. It does not isolate a particular kernel change or justify busy-spinning. Raising the CPU clock alone did not recover 60 Hz under normal pacing. Diagnostic GFX exceeds 60/s on average but misses the budget in 26 intervals: neither stable 60 FPS nor 64 unique LCD frames/s is established. Route remains over budget without intentional pacing, so a timer-only change cannot solve that workload. RAM versus GFX measures different completion boundaries, not an isolated presenter-stage subtraction.

Town and Route use fixed starting positions and the same scripted movement rule, but differ in scene content and geometry. Their comparison is an integration stress case, not a controlled triangle-count scaling test. Use the public procedural benchmark's 1/64/512 cube workloads for that controlled comparison. The first attempted Town sample ran concurrently with an installed interactive demo and was excluded; the demo was stopped before the included runs. Private raw logs/CSV remain local; sanitized numerical records are retained in `miyoo-capacity.json`. None of these short samples establishes sustained thermal performance or T113 performance.

The public benchmark was also run directly on the Miyoo at 1.2 GHz with Release GCC 15.3.0, profiling off, two lanes, worker CPU 1, **eight bands**, 320x240 output, four warmups and eight measured frames. These are offscreen `render()` timings with a moving camera, Gouraud lighting, perspective mapping, nearest filtering, double-sided triangles and no shadow pass. One combined mesh/instance is used in each case; the intended changing dimension is the number of generated cubes, which also changes coverage. Submitted triangles are not a measured visible-triangle count.

| Generated cubes | Submitted triangles | Median render wall ms | Maximum render wall ms | Median process CPU ms |
|---:|---:|---:|---:|---:|
| 1 | 12 | 0.363 | 0.557 | 0.659 |
| 64 | 768 | 4.610 | 4.755 | 8.793 |
| 512 | 6,144 | 30.290 | 30.528 | 59.299 |

Process CPU includes both lanes, so it can exceed wall time. Eight samples are execution/scaling evidence, not reliable tail or sustained-speed estimates. This fixture has no game update or presentation cost and is not equivalent to the private scenes. Its full versioned output and checksums are retained in the sanitized record above.

### Native pacing correction

The stock kernel rounded relative `nanosleep`, `ppoll`, absolute `clock_nanosleep`, `timerfd` and `select` requests of 1 or 5 ms to approximately 10 ms in bounded probes. Reducing per-process timer slack did not fix that. Standard `FBIO_WAITFORVSYNC` did work: consecutive waits were approximately 16.74 ms. It is a refresh notification, not proof that a particular copied image was scanned out without tearing.

The retained fix has two parts:

1. The Linux loop timestamps a frame before fixed-update work and uses that timestamp for its cadence. Varying catch-up cost no longer shifts the start of the measured frame. Render deadlines, the backend minimum interval and missed-frame skipping remain enforced.
2. The framebuffer waiter measures the refresh interval at initialization on coarse-timer kernels. During idle it estimates the next vblank and the requested sleep rounded to the reported clock quantum, then uses the earlier wake source. The estimate is not a real-time guarantee. This avoids unconditional refresh waits after a late frame. High-resolution timers, unsupported drivers and failures retain the old timed wait; `EINTR` returns to the loop so shutdown remains responsive.

The normal fbdev backend and the private GFX deployment adapter reuse the same waiter. There are no game/Pip3D changes, extra renderer threads or per-frame allocations. Fixed simulation still catches up in 10 ms steps. The private capacity diagnostic bypasses intentional pacing separately; normal operation does not raise its requested 60 Hz target.

Final executable comparisons below use identical quality, scripted movement, 320x240 rendering, two lanes/four bands, real GFX completion, six warmup frames and 120 measured intervals. Timer-only versus selected-wake rows use the **same executable**, with only the private adapter's vblank opt-in changed. Both include the whole-frame timestamp correction; the older capacity record remains the separate pre-fix context.

| Workload / wake selection | CPU | Completed intervals/s | p50 ms | p95 ms | p99 ms | Maximum ms |
|---|---:|---:|---:|---:|---:|---:|
| Town, timer only | 1.2 GHz | 50.090 | 19.982 | 20.485 | 23.480 | 24.914 |
| Town, selected wake | 1.2 GHz | 55.837 | 17.008 | 24.102 | 25.660 | 34.210 |
| Town, selected wake, repeat | 1.2 GHz | 56.368 | 16.854 | 20.543 | 27.038 | 27.790 |
| Town, timer only | 1.0 GHz | 52.462 | 18.188 | 25.809 | 29.996 | 33.272 |
| Town, selected wake | 1.0 GHz | 53.162 | 17.321 | 26.132 | 27.252 | 27.611 |
| Route, selected wake | 1.2 GHz | 38.769 | 25.582 | 27.854 | 28.587 | 28.765 |

This improves normal Town throughput and its median interval; tail latency does **not** improve uniformly, and stable 60 FPS is not established. The 1 GHz gain in this short final comparison is small. The heavier Route remains rendering-bound. A separate final capacity sample completed 65.442 intervals/s at 1.2 GHz; it is not the normal mode or measured unique LCD FPS. The actual native CPU fbdev path also completed a 24-interval smoke at 44.995/s, separately from GFX; that is compatibility evidence, not a paired speed comparison.

Raw intervals, exact totals and settings are retained in `miyoo-pacing.json`. These are short local measurements, not sustained thermal results or T113 performance evidence. Focused deterministic waiter tests cover precise timers, coarse wake selection, late-frame fallback, unsupported/non-progressing drivers, interruption, runtime failure/reopen and zero/closed-display waits. Existing cadence tests retain 30/60 Hz rendering with 100 Hz updates.

### Coarse timer phase calibration at 1 GHz

The Town sensitivity investigation found an error in the earlier wake estimate:
rounding a relative timeout to 10 ms does not mean sleeping for 10 ms from now.
The stock kernel expires timers on a shared tick grid. Six observed baseline
timer sleeps lasted 2.745-7.818 ms, with wake timestamps within 0.109 ms of the
same 10 ms grid. The old estimate could therefore select a later vblank instead
of an earlier timer wake. Small render-cost changes alter this phase relationship;
one traced row-capture comparison reversed the earlier Town ordering. That is
not proof that either short FPS difference is an intrinsic renderer regression.

`FramebufferWait` now retains the last successful timer-wake timestamp and
rounds the requested timeout from that phase when comparing wake sources. Before
calibration it uses the previous conservative estimate. One additional timestamp
is stored per waiter, and successful coarse-timer sleeps take one extra clock
reading. Interrupted/failed sleeps do not calibrate; reset clears the timestamp.
Precise-timer kernels, unsupported drivers, display failures and the unchanged
100 Hz simulation retain their existing behavior. There is no spinning, new
thread, per-frame allocation, render-cap relaxation or image-quality change.

Matched normal builds exclude the private per-event trace and stage/CPU/raster
profilers; the existing completed-interval sampler remains enabled. Both use
active 48 kHz mono audio, 1 GHz, four bands, two rendering lanes, unchanged
scripted movement, 320x240 rendering to the real 640x480 GFX presenter, six warmup
frames and the unchanged 60 Hz render target. Each workload used two runs per
variant in reversed order. Pooled throughput divides total intervals by total
elapsed time; pooled percentiles use nearest rank over raw intervals.

| Workload at 1 GHz | Intervals per variant | Baseline completed intervals/s | Calibrated completed intervals/s | Baseline p95 ms | Calibrated p95 ms |
|---|---:|---:|---:|---:|---:|
| Moving Town | 192 | 54.827 | 56.020 | 26.060 | 23.890 |
| Moving Route | 128 | 35.795 | 35.762 | 31.305 | 32.194 |

Town gained about 2.2% throughput and improved p95 in both short pairs. Its pooled
median was essentially unchanged, and 135/192 calibrated intervals still exceeded
16.667 ms. Route throughput was essentially unchanged and its tails did not
improve; this is a pacing correction, not a faster rasterizer or a stable-60 claim.
Fixed updates remained approximately 100/s. Static Town and Route source pixels
and actual framebuffer captures matched their respective controls exactly.

The new earlier-timer regression fails against the original waiter. All 13 waiter
and 11 render-cadence tests passed in both Release and ASan+UBSan, including the
existing 30/60 Hz rendering with real 100 Hz updates. New cases cover phase-based
selection, timeout rounding, interrupted sleep and clearing calibration on reset.
Normal and traced results, settings, source/binary identities and raw intervals
are retained in `miyoo-timer-phase.json`.
These short samples do not establish thermal stability, unique LCD scanout or
T113 performance; timer and vblank predictions are not real-time guarantees.


### One-gigahertz renderer optimization

The acceptance clock for this pass is **1 GHz**; 1.2 GHz is diagnostic only. The committed `d8ad2ce369` baseline already contained isolated span helpers and their tests/benchmarks, but its production textured and planar raster bodies still used scalar loops rather than dispatching to those helpers. This pass connects them through the hash-pinned `RasterSpans498ceee4.cmake` adaptation, retaining general filtering/fog/mip fallbacks. Previous private experimental builds should not be inferred from that committed-baseline finding.

Existing 1 GHz diagnostics attributed about 11.72 ms of a Town interval and 24.14 ms of a Route interval to the game render callback, plus about 3.88 ms to real GFX presentation. Route recorded no idle waits in that window. Before optimization, renderer owner/worker CPU means were approximately 19.72/13.15 ms per Route renderer call: computation and uneven band work, not the small completion-wait CPU cost, were the useful targets. These CPU totals cover the profiler lifetime, while phase means cover the post-warmup measurement window; do not add nested stages or confuse them with unique scanout frames.

A bounded, separate single-lane instruction-sampling diagnostic located textured pixels and planar-shadow spans among the main hotspots (254 Route samples and 125 Town samples, no overflow). It is not a two-lane speed comparison. The retained changes are actual span dispatch, early rejection of pixel-empty triangles before unused setup, reuse of unchanged sampled world poses, and shared work across the **same two** rendering lanes. No game code, assets, resolution, quality or fixed-update frequency changed.

Each normal comparison below measures 120 completed intervals after six warmup frames, with Release instrumentation compiled out, 320x240 rendering to 640x480, four bands, two lanes, the same scripted movement, nearest filtering, interpolation and real GFX completion. Final ranges are two separate runs, not an averaged FPS result.

| Workload at 1 GHz | Before intervals/s | Final intervals/s | Before p95 ms | Final p95 ms |
|---|---:|---:|---:|---:|
| Moving Town | 54.887 | 56.810–57.295 | 25.740 | 22.026–23.786 |
| Moving Route | 32.936 | 37.434–37.544 | 31.412 | 29.064–29.140 |

Static source **and actual framebuffer** captures for both scenes are byte-identical to their pre-change counterparts with the retained four-band configuration. Dynamic hierarchy/interpolation and per-band completion remain separate correctness-test obligations. Eight bands were rejected for this deployment: they were slower in the short comparison and changed some Town raster rounding; Route happened to match. Do not silently substitute that band profile into a same-image speed claim.

Diagnostic 1.2 GHz runs reached 59.170 Town and 44.131 Route completed intervals/s. They are not acceptance results. Stable moving 60 FPS is **not established at 1 GHz**, and Route still exceeds the frame budget substantially. The existing coarse-kernel caveats, shared-host noise and absence of thermal validation still apply. Sanitized exact totals, raw intervals, binary/source identities, intermediate/rejected cases and profiling summaries are retained in `miyoo-oneghz.json`; private images and game sources remain local.

### Bounded one-gigahertz frame-budget assessment

This pass adds diagnostics and a decision record, **not another production fast path**. It keeps the retained four bands, two lanes, 320x240 render to 640x480 GFX, interpolation, nearest filtering, shadows and fixed 100 Hz simulation. Every device case below used 1 GHz. The private workload and reference images remain private; sanitized totals, intervals, hashes and measurement modes are in `miyoo-budget.json`.

The low-overhead pass measures process CPU and nonoverlapping top-level phases over the same 96 completed intervals after six warmup frames. Per-band CPU clocks and raster counters are compiled out. Times below are wall milliseconds per completed interval, not summed owner/worker CPU. Small unclassified loop overhead accounts for the remaining total.

| Moving workload | Update | Render callback | Real presentation | Idle/display wait | Total | Completed intervals/s |
|---|---:|---:|---:|---:|---:|---:|
| Town | 1.64 | 10.11 | 3.88 | 2.37 | 18.07 | 55.34 |
| Route | 2.22 | 20.41 | 3.88 | 0.00 | 26.55 | 37.66 |

Separate compiled-out controls reached 56.77 Town and 37.86 Route intervals/s; these short, noninterleaved samples are not a precise profiling-overhead estimate. Town has an average pacing opportunity, but its tail latency still prevents a stable-60 claim. Route's render callback alone exceeds 16.67 ms: removing presentation or changing the kernel cannot close that gap by itself.

An optimistic **same-work CPU model**, not a silicon maximum, makes the scheduling boundary explicit. Let `U = tick_owner_cpu_ns / elapsed_ns` be the observed update cost in cores, and `W = (process_cpu_ns - tick_owner_cpu_ns) / completed_intervals` be non-update application CPU seconds per render. With two perfectly utilized cores, the necessary CPU condition is `U + fps * W <= 2`. It assumes the observed per-render work mix and update CPU rate remain fixed; it ignores helper-process CPU, serial dependencies and memory-resource contention.

For moving Route, `U = 0.08319`, `W = 34.8747 ms`, giving an optimistic model ceiling of **54.96 FPS**. At 60, the application would have only 31.9469 non-update CPU milliseconds per render: at least **8.4% less non-update application CPU work** is necessary under this model, and is not sufficient. Profiling noise and changed camera/update mixes can move these estimates. This is not a formal compute/bandwidth roofline: peak throughput, memory bandwidth and operational intensity were not measured.

Separate detailed timing attributes about 21.59 CPU ms per renderer call to mesh bands and 8.90 CPU ms to shadow bands, summed across lanes. Those lifetime averages include warmup and cannot be substituted into the aligned top-level table. Band CPU means were roughly 14.78, 6.79, 4.29 and 5.63 ms on Route; shared scheduling already balances whole bands reasonably, so another scheduling rewrite is not the first candidate.

Separate moving-Route work counts found 16,053 textured rows per frame; 21.9% were one-pixel rows and 41.3% were one to three pixels. One-pixel subdivision chunks were 17.6% of chunks but only 2.2% of tested pixels: do not confuse subdivision tails with tiny rows or equate either fraction with time. About 32.4% of texture samples failed depth, while existing vector paths already handled 79.3% of tested texture pixels. Only 5.9% of tested shadow pixels changed a receiver; 83.6% failed depth, 10.5% were already flagged, and 90.6% of shadow rows changed nothing. Counter runs include warmup and perturb moving-camera timing; fixed-camera checks support the same broad rejection finding, not identical numerical work mixes.

Paired PMU samples reported aggregate user IPC about 0.597, generic cache misses/references about 0.78%, and branch misses/branches about 35.3%. These are different runs and implementation-defined generic events, not a FLOP limit or measured memory-bandwidth utilization. Initial large groups attached but counted zeros; those samples are explicitly rejected.

| Priority | Candidate and evidence | Gate before retention |
|---|---|---|
| 1 (tested) | Conservative coarse shadow-receiver rejection. Most tested shadow work changes nothing, and the independently timed stage is substantial. | The 16x4 depth-range cache below was rejected after a real-game slowdown. Do not retain or retry that implementation unchanged. |
| 2 (measured; later retained) | Separate textured triangle/row setup from pixel work. The replay benchmark and sampled instructions below identify substantial per-row work. | Keep the opt-in benchmark. Value capture was initially held after mixed capped-game results; the corrected final combination below retains it after separate same-image normal-game checks. Neither microbenchmark gains nor this small local gain imply stable 60. |
| 3 (retained) | Town wakeup/pacing. Coarse timer-phase calibration above corrects the earlier full-quantum estimate. | Retained after normal 1 GHz Town throughput/p95 gains, matched images and focused regressions. Route did not improve; do not treat this as a rendering fix or a stable-60 result. |

Stopping rule: test one candidate against its isolated cost first; discard it if savings are within repeated-run noise or it adds disproportionate complexity. Retain only after focused correctness, unchanged-quality image checks, and repeated normal moving samples at 1 GHz. Recompute the budget after a retained change. If the measured removable cost cannot close the remaining deadline gap, stop promising 60 and choose an explicit quality/workload tradeoff with the user rather than adding speculative fast paths. Stable 60 requires deadline distributions, not a single average; unique panel scanout and thermal stability remain unmeasured.

Diagnostic verification includes scalar/vector counter agreement with actual span writes, histogram boundaries and subdivision-tail separation. Instrumented and compiled-out builds reproduced the accepted static source and actual framebuffer images exactly for both scenes. Compiled-out controls remained silent even with all runtime opt-ins set. No launchable device app was replaced by a profiling build.

**Scoped correctness limit:** at 320x240, the one-lane uninstrumented Release run passed all 15 selected renderer/scene/UI/motion regressions. The two-lane CPU/raster-profiled ASan+UBSan run passed 14/15; `Scene3D.Runtime` stopped in the rope-rendering case on signed fixed-point overflow at `Smooth.hpp:117` (`133 * -18187308`). That generated smooth-raster header is byte-identical to the retained pre-assessment baseline (SHA-256 `68599c4e18f89121d62bdc3829c80ef71704303b350afa98cb80de686c437b45`), not changed by the new raster observers. The new counter checks passed on both the host and actual ARM NEON device. The existing smooth-raster defect remains unfixed in this diagnostic-only pass; do not describe the complete sanitizer selection as passing.

### Rejected coarse shadow-depth cache

Tested a fixed-storage 16x4 receiver-depth cache after opaque geometry, rebuilt
per band and used only during planar shadows. It rejected a whole span only when
every touched tile was disjoint from a conservative projected-depth interval.
Surviving spans retained the original scalar/NEON rounding schedule. No quality,
resolution, geometry, simulation or shadow settings changed. The range array used
1,200 bytes per 320x60 band, plus a small ABI-dependent view.

The procedural microbenchmark matched the measured short-span density: 4,620
spans and 29,400 tested pixels per band. Actual moving Route measurements had
about 18,419 shadow spans and 117,261 tested pixels per full frame, averaging only
6.37 pixels per span. Timings included cache construction and equal reset costs;
four alternating samples used 16 bands each at 1 GHz. Thread CPU time excludes
descheduling; CPU affinity was inherited because `taskset` was unavailable.

| Procedural pattern | Baseline CPU microseconds/band | Cache CPU microseconds/band | Change |
|---|---:|---:|---:|
| Rejection-heavy, constant depth | 1017.64 | 776.69 | -23.68% |
| All matching depth | 1116.06 | 1707.06 | +52.95% |
| Mixed flagged/clear/matching | 886.87 | 1299.02 | +46.47% |
| Coherent sloped depth | 1117.98 | 2190.07 | +95.89% |

The favorable microcase did **not** translate into a game improvement. Complete
uninstrumented comparisons used the same private native game wrapper, active
audio from the fixed audio branch, 320x240 to 640x480 GFX, four bands, two lanes,
1 GHz, and 64 completed intervals after six warmup frames. PCM capture and the
diagnostic tone were disabled; successful 48 kHz mono PCM initialization was
checked in every case. These audio-enabled numbers are not a controlled comparison
against older audio-disabled or silent-fallback samples.

| Workload at 1 GHz with audio | Baseline completed intervals/s | Cache completed intervals/s |
|---|---:|---:|
| Moving Town, one short pair | 54.079 | 52.770 |
| Moving Route, two runs in reversed order | 36.392-36.503 | 34.049-34.092 |
| Fixed Route, uncapped RAM capacity, 16 intervals | 49.335 | 46.641 |

Route throughput fell about 6.5%, and its p95 interval increased from roughly
29.9-30.0 ms to 31.7-32.0 ms. RAM capacity also fell, so this was not solely a
presentation/pacing effect. The cache's construction and per-span checks cost
more than the saved pixel work for these scenes; a high raw rejection fraction
does not establish profitable coarse rejection, especially for such short spans.

The prototype passed standalone scalar ASan+UBSan checks and real ARM NEON
differential checks. Static source and actual framebuffer images were byte-exact
for both scenes. **Rejected and removed:** no cache, extra counters, test targets
or runtime toggle remain in the SDK. Production renderer source snapshots were
restored; the private prototype and raw evidence were archived outside the
temporary build folder. Sanitized measurements and source/binary identities are
in `miyoo-shadow-cache.json`.
The rebuilt ARM executable was byte-identical to the frozen baseline. A fresh
1 GHz device smoke matched its source and actual framebuffer images, and all
seven selected Release renderer/caller regressions passed after removal.


The next ranked measurement was mesh triangle/row setup versus pixel work,
reported below. The failed cache is not reopened as another variant.


### Mesh setup versus pixel work at one gigahertz

The opt-in `blit_raster_setup_bench` compares the actual pinned textured
rasterizer with replay of its exact already-computed pixel packets. Capture uses
a uniquely named test-only rasterizer clone; the timed full path is unmodified.
Recording is outside timing. Full color and depth buffers must match across
normal rendering, recording and replay; exhausted capture storage still renders
normally and reports overflow. Both timed paths include identical buffer resets.
Packet bandwidth, dispatch and cache locality differ, so subtracting replay from
full time is **not** an exact additive stage percentage or a game-FPS prediction.
Mesh decoding, projection, culling and vertex lighting are outside this fixture.

These are private C++20 implementation checks, excluded from default builds;
games still use the public C++17 API. No clocks, counters, packet storage or
recording hooks were added to normal game rendering, and the benchmark links
neither a display HAL nor the full vendor implementation archive.

The existing guarded ARM `ITIMER_PROF` sampler supplied an independent coarse
check of the real game's hot locations. It requires exactly one native thread,
so these **diagnostics only** used one render lane and no audio. They are not
normal two-lane/audio-on performance comparisons. Both scenes used 1 GHz, four
bands and 64 post-warmup intervals. A requested 1,000 us timer interval produced
243 stored Route samples and 117 Town samples, with no overflow; the request is
not proof of 1 kHz delivery on this kernel. Inline source frames were classified
against the exact sampled shader hash, with unresolved/other samples retained.

| Sampled workload | All samples | Textured setup/row work | Textured pixel kernel | Dispatch/fallback boundary |
|---|---:|---:|---:|---:|
| Route | 243 | 69 | 45 | 4 |
| Town | 117 | 15 | 33 | 1 |

The Route setup/row group contains 14 triangle-setup/dispatch, 14 edge-walk and
41 span-setup/subdivision samples. These small, timer-driven sample populations
locate work; they do not establish precise two-core stage times. ARM disassembly
also showed outlined row operators loading triangle inputs through reference
captures. This supported testing row state ownership, rather than assuming that
another NEON pixel rewrite would address all remaining mesh cost.

The public procedural fixtures used 96 triangles, a generated 64x64 RGB565
texture, no fog/mips, perspective mapping, and the actual NEON span backend.
All three render paths matched exactly on ARM and on host scalar checks. Four
alternating timing samples used 64 batches each, including equal reset cost.

| Fixture | Full raster CPU us/batch | Exact pixel replay CPU us/batch | Value-capture full CPU us/batch |
|---|---:|---:|---:|
| Thin, flat lighting | 321.00 | 90.28 | 304.79 |
| Thin, gradient lighting | 334.53 | 111.01 | 323.21 |
| Broader triangles | 1184.54 | 740.72 | 1146.37 |
| Depth-rejection-heavy | 312.74 | 80.51 | 291.48 |

The thin fixtures have more short rows than the private game; the emitted row,
chunk and pixel counts make that distinction explicit. The measurements show
substantial setup work for small primitives, not that those fixture ratios can
be multiplied into the game's total frame time.

The small candidate changed only the row lambda from reference capture to value
capture with private mutable light accumulators. It added no cache, allocation,
quality setting or compiler-specific optimization flag, and changed no coverage
or interpolation formulas. It improved these isolated full-raster CPU samples
by roughly 3-7%, and passed exact image checks, but the normal game comparison
was mixed. All comparisons below used 1 GHz, 320x240 to 640x480, four bands, two
lanes, active 48 kHz mono audio, no capture/profiling, and unchanged game settings.

| Workload/window | Baseline completed intervals/s | Value capture completed intervals/s |
|---|---:|---:|
| Moving Route, aggregate of three 64-interval runs | 36.186 | 37.104 |
| Moving Town, aggregate of three 64-interval runs | 56.756 | 55.680 |
| Final moving Route, 192 intervals | 36.576 | 37.794 |
| Final moving Town, 192 intervals | 55.882 | 54.567 |
| Fixed Route RAM capacity, 16 intervals | 50.171 | 51.075 |
| Fixed Town RAM capacity, 16 intervals | 93.465 | 97.573 |

Aggregates use total intervals divided by total elapsed time, not averaged FPS.
RAM capacity removes intentional render limiting and panel work; it is not LCD
FPS. Capped Town's short runs varied widely and the longer final pair was lower;
the data does not establish a general nonregression or explain that pacing
interaction. **Historical decision: hold the candidate.** No value-capture
change or toggle was enabled in production at that stage. The benchmark and
evidence were retained; the later corrected combination below is a separate
retention decision, not a reinterpretation of those mixed samples or an unconditional
claim of faster rendering or 60 FPS. Source/actual framebuffer comparisons were
byte-exact for Town and Route; six focused Release renderer/caller checks and
scalar ASan+UBSan plus actual ARM replay checks passed for the candidate.

After holding the candidate, the restored normal ARM game was byte-identical to
the frozen baseline and passed a fresh 1 GHz audio-enabled source/framebuffer
comparison. Final Release and ASan+UBSan benchmark verification passed, including
zero-capacity capture and invalid CLI arguments. The final ARM benchmark binary
was byte-identical to the one used for the recorded fixture measurements.

To reproduce the public fixture on the host (use the appropriate toolchain and
record the actual device clock separately for board measurements):

```sh
cmake -S tools/three-d-checks -B build/raster-setup -DCMAKE_BUILD_TYPE=Release -DBLIT3D_WIDTH=320 -DBLIT3D_HEIGHT=240 -DBLIT3D_BANDS=4
cmake --build build/raster-setup --target blit_raster_setup_bench --parallel 2
build/raster-setup/renderer-tests/blit_raster_setup_bench --verify-only
build/raster-setup/renderer-tests/blit_raster_setup_bench 64
```

The private game and its sampled executable are not distributed. Sanitized
sample locations, fixture measurements, all normal comparison windows, hashes
and the exact held transform are in
`miyoo-mesh-setup.json`.

### Perspective texture motion: correction versus optimization

The ordinary nearest and Lightmap rasterizers previously reconstructed UV at
16-pixel chunk endpoints and linearly stepped between them. When reciprocal
depth varies across a row, that chord is not the true projective mapping. A
moving tilted generated grid exposed texture deformation beyond the inherent
nearest-neighbour threshold shimmer. The sprite-billboard sampler was already
per-pixel perspective; this finding does not justify changing its behavior or
claiming that nearest sampling can eliminate all temporal aliasing.

The correction evaluates the projective UV planes at pixel centres while
retaining the original depth, lighting and mip chunk boundaries. For simple
nearest spans, shared depth/light work remains independent of the address
policy: flat lighting uses the measured scalar path; gradient lighting retains
the existing NEON depth/light/gather path with scalar exact addresses. A row
with exactly zero reciprocal-depth gradient can keep the linear fixed-point
span because its perspective mapping is mathematically linear. There is no
small-gradient epsilon, UV bias, reduced resolution or lower-quality filter.

Before scaling, all three vertex UVs use one common whole-texture origin;
wrapping occurs before integer narrowing. The origin uses truncation, not floor:
flooring a tiny negative UV and subtracting that origin can round away its sign.
Constant attributes also need exact preservation rather than reconstruction
through products/divisions that can underflow or cancel. The regression includes
negative denormals, large and negative UVs, both triangle diagonals, fast/general
paths, Lightmap base/atlas coordinates, depth and shadow/foreground flags.

An independent double-precision ray/plane oracle over 24 generated moving frames
found **104,720 / 1,604,722** wrong nearest samples in the old mapping versus
**27 / 1,604,722** in the scalar corrected prototype. All 27 residuals were within
0.000249 texel of an analytic integer boundary; the 0.001-texel classification
tolerance does not modify sampling. Depth was unchanged. These are prototype
analytic results, not a claim that the old and corrected images are identical.

The frozen second full-game prototype was measured before final SDK integration.
Both sides used normal capped presentation, active 48 kHz mono audio, 1 GHz,
320x240 to 640x480, four bands, two lanes, interpolation, unchanged scripted
movement and 100 Hz simulation, with all stage/CPU/raster/event profiling off.
Two reversed-order runs per variant used six warmup completions. Rates divide
pooled intervals by pooled elapsed time; percentiles pool the raw intervals.

| Pre-integration workload | Intervals per variant | Old mapping with value capture, intervals/s | Corrected v2, intervals/s | Old / corrected p95 ms |
|---|---:|---:|---:|---:|
| Moving Town | 192 | 55.850 | 54.777 | 20.689 / 20.364 |
| Moving Route | 128 | 37.021 | 31.208 | 29.212 / 34.628 |

The correction adds about **0.351 ms/Town interval** and **5.032 ms/Route
interval** in these pairs, reducing throughput by about 1.9% and 15.7% respectively.
It is a visual-correctness change with a real cost, **not an equal-output
speedup**. One corrected Route run reported one audio underrun; it remains in
the record rather than being discarded. Every included run opened real 48 kHz
mono PCM. These short windows do not establish thermal stability or stable 60.

Separate old-mapping value-capture controls remain equal-output measurements:
Town pooled 55.006 to 55.527 intervals/s, and Route 35.968 to 37.487. Town p95
did not improve uniformly. Fresh static source and actual framebuffer images
matched exactly for both scenes. That result must not be added to, or confused
with, the mapping correction's intentionally changed pixels.

#### Final integrated correctness and normal-game result

The final native shader checks passed at **160x120/8 bands, 320x240/4,
480x272/8 and 640x480/8**, using the real ARM compiler and an observed 1 GHz.
They retain the independent ray/plane, both-diagonal, fast/general, constant-row-q,
large/tiny/negative/denormal UV, Lightmap, mip/filter, depth and foreground/shadow
checks without relaxing assertions. The negative-denormal case now preserves
the exact constant coordinate instead of losing its sign through underflow.

The actual game-profile ARM check also caught a separate one-green-level
fast/general discrepancy far from a texture boundary. Different permitted
floating-point contraction choices crossed a lighting quantization threshold.
The retained fix gives RGB gradient origins one shared, localized rounding
contract. It does **not** disable contraction across the rasterizer, UV/depth
planes, Lightmap or physics, and does not disable NEON. Broad shader-wide control
was not retained. GCC host and ARM were verified. Reachable MSVC 19.50.35730
also passed the C++17 mapped-span check (2,640 cases) and a focused gradient
threshold/caller-policy-restoration probe under `/O2 /fp:fast /arch:AVX2`.
The full MSVC shader suite and legacy policy branch were not run. No Clang
compiler was found in the inspected toolchain directories, so that policy
remains uncompiled; this is a scoped coverage limit, not a claim that the
Windows toolchains are generally unavailable.

The final ARM procedural motion fixture found **104,724 wrong samples before
versus 29 after, out of 1,604,722**. Those are native results, distinct from the
earlier scalar prototype's 27 residuals. Every native residual was within
0.000201 texel of an analytic integer boundary; sampling itself has no tolerance
or epsilon. Across **84 full depth buffers / 6,451,200 stored pixels**, old versus
final had **zero depth changes, zero coverage changes and maximum depth delta
zero**. Consequently those observed z values cannot change a strict depth
comparison for an identical initial buffer. This is a fixture-scoped result,
not a universal claim about every possible triangle or depth winner.

After the final source edit, normal audio-enabled matched comparisons used the
same clock, quality, simulation, presentation and warmup contract above. Each
variant has 192 Town or 128 Route intervals pooled from two runs in reversed
order; the reference and value variants have the **same corrected mapping**.

| Final corrected workload | Reference capture, intervals/s | Retained value capture, intervals/s | Reference / value p95 ms | Retained intervals over 16.667 ms |
|---|---:|---:|---:|---:|
| Moving Town | 53.422 | 54.180 | 20.464 / 20.300 | 189 / 192 |
| Moving Route | 30.507 | 31.031 | 35.664 / 34.762 | 128 / 128 |

Retain value capture for this verified combination: short-window throughput
rose about **1.42% Town / 1.72% Route**, with byte-identical static source and
actual framebuffer images for both workloads. The panel images also matched
exact 2x nearest replication, RGB565 bit expansion and 180-degree rotation,
with zero mismatches across 307,200 panel pixels per workload. The value variant's
p99/maximum intervals were worse, so this is not a uniform tail-latency win or
evidence of stable 60. All 16 final normal runs opened real 48 kHz mono PCM,
reported zero underruns and retained approximately 100 fixed steps/s.

Contemporaneous **old-mapping** value-capture controls completed 56.540 Town /
37.317 Route intervals/s. The final corrected renderer's 54.180 / 31.031 is
therefore still a **quality correction with a material cost**, separately from
the 1.42% / 1.72% same-image gain. Final static images intentionally changed
14 Town and 243 Route source pixels versus the old mapping; they matched the
corrected v2 static images exactly. Do not combine old/new mapping throughput
into a same-quality speedup or substitute this short comparison for sustained
thermal or unique LCD scanout evidence.

The final actual game-profile mapped test passed 2,640 full color/depth/state
cases with rejected-address laziness; fixed/mapped packet capture/replay passed
all six fixtures and zero-capacity overflow. The one-lane Release selection
passed 13 checks. The two-lane ASan+UBSan selection passed 11 and retained the
known `Scene3D.Runtime` rope failure in unchanged `Smooth.hpp:117`
(`133 * -18187308` signed overflow); it was neither fixed nor suppressed here.
Do not describe that sanitizer selection as completely passing. Mapped replay
also removes perspective-address reconstruction, and has different packet
bandwidth/locality: full-minus-replay is not an additive row-setup percentage
or a game-FPS prediction.

The rejected experiments remain rejected: a redundant singleton-row branch
helped isolated single pixels but made broader rows roughly 1% slower; shadow
pair NEON was approximately noise in its short-span mix and 20–28% slower on
flagged two/three-pixel spans; NEON projective-address/register-plane variants
regressed the tested native cases; cached per-pixel reciprocal flags slowed
varying gradient spans by roughly 10%. None is an additional production toggle.
An approximate adaptive subdivision prototype is not the selected correction.

A separate final **stage diagnostic**, not a normal-FPS comparison, aligned
96 Town and 64 Route intervals with low-overhead top-level phase counters.
CPU/raster/event profiling remained off. These are wall milliseconds per
completed interval; unclassified loop/audio overhead is included in the total.

| Corrected workload at 1 GHz | Update | Render callback | Real presentation | Idle/display wait | Total |
|---|---:|---:|---:|---:|---:|
| Moving Town | 1.629 | 12.464 | 3.883 | 0.000 | 18.432 |
| Moving Route | 2.620 | 24.792 | 3.862 | 0.000 | 32.210 |

The final Route render callback alone exceeds 16.67 ms; both scenes recorded
zero idle/display waits in this window. A kernel/pacing change cannot remove
the measured rendering work. The original uninstrumented normal binary was
restored byte-identically after collecting the diagnostic.

Using the earlier explicitly optimistic **same-work two-core CPU model**, this
corrected Route sample has update cost 0.08073 cores and 41.93175 non-update
application CPU milliseconds per render. Its modeled necessary CPU condition
allows about 45.77 renders/s; reaching 60 would require at least **23.7% less
non-update application CPU work** under the fixed observed mix, and that is not
sufficient. This excludes the helper process, assumes perfect use of both cores
and ignores serial dependencies/contention. It is not a silicon maximum,
formal roofline, universal bound or prediction for a changed workload.

Per-pixel projective divisions/address reconstruction are a substantial cost;
batching depth/light work avoids paying the entire span setup per pixel but
does not make the divisions free. The rejected short-span/vector/cache variants
are not reopened. Further substantial gains require evidence-backed generic
visibility/preparation or an explicit workload/quality tradeoff, not a promise
that another unproven special case or OS change will establish stable 60 FPS.

Sanitized numerical evidence, raw intervals and source/binary identities are in
`miyoo-perspective.json`. Private
game assets, images, logs and vendor binaries are not distributed. Interactive
launchers were preserved rather than replaced by diagnostics.

### Generic preparation work avoidance: rejected branch reorder

This pass investigated **one** candidate, without changing production renderer
source or any quality setting. Source review found that `MeshProjection` already
prepares visible chunks once, retains bounded full-mesh vertex windows, reuses
unchanged world poses and reprojects for moving cameras. The composed render-mode
pass already skips lights/normals/probes for Unlit and calculates camera-space
depth only where needed. Recreating those caches or reopening rejected pixel and
shadow variants was not part of this pass.

The remaining candidate moved the existing projected near/band/viewport rejection
ahead of world-space triangle backface arithmetic. Currently a triangle in a
multi-band chunk can pay that arithmetic even in bands it does not touch. The
reorder needs no cache, allocation, approximation or extra rendering policy, but
backfaces that used to exit immediately must instead pay projected rejection.

The original public [procedural fixture](../libs/three_d/tests/mesh_reject_bench.cpp)
isolates that tradeoff with 256 cached triangles and four 320x240 bands. Both
orders matched an independent long-double determinant/bounds oracle on **6,144
face/band cases plus 96 boundary/culling cases**. Final-source C++17 Release and
ASan+UBSan checks passed. These are classification checks, not rendered image or
depth-buffer comparisons; no production renderer change was made.

Actual Miyoo ARMv7 measurements used static GCC 15.3, Cortex-A7/NEON hard-float,
CPU-0 affinity and `CLOCK_THREAD_CPUTIME_ID`. Two short runs each used five samples
per order, alternating order, 16 warmup iterations and 200 measured iterations
per sample. CPU minimum/maximum were both 1 GHz with the performance governor;
all four before/after observations were **1,000,000 kHz**. The original
400/1200 MHz, ondemand policy was restored exactly afterward.

| Procedural classification mix | Run 1 reference / reorder median ms | Run 2 reference / reorder median ms |
|---|---:|---:|
| Narrow, front-facing | 27.050 / 18.896 | 27.435 / 19.130 |
| Narrow, approximately 25% backfaces | 23.915 / 18.876 | 23.979 / 18.898 |
| Narrow, approximately 50% backfaces | 20.665 / 19.355 | 19.734 / 18.765 |
| Broad, approximately 50% backfaces | 21.275 / 30.469 | 21.396 / 30.532 |
| Near-plane mix, approximately 50% backfaces | 18.492 / 17.996 | 18.394 / 17.999 |
| Culling disabled | 17.380 / 16.519 | 17.635 / 16.632 |

**Reject the reorder:** broad/backface-heavy work regressed **43.21% and 42.70%**,
well beyond the 5% stopping gate, despite roughly 30% narrow/front-facing gains.
In the broad fixture it saves only 188 of 1,024 backface evaluations while adding
524 projected evaluations. No workload-dependent branch, production adaptation,
hash update or second candidate was retained. Host measurements are separately
identified in the record and are not device evidence.

This fixture has **one lane, no presenter/backend and no PCM of its own**, unlike
the normal game's two lanes, four bands, GFX, 320x240-to-640x480 presentation and
48 kHz mono PCM contract. Existing menu/audio/key services stayed active; ambient
PCM remained 8 kHz stereo. Process summaries and aggregate CPU ticks are recorded,
but thread timing does not remove shared-resource interference. No moving
Town/Route comparison, sustained thermal test or LCD scanout measurement was
warranted after this target-device rejection. It establishes no game-FPS gain
or 60-FPS claim and does not close the corrected Route rendering budget.

Exact source/binary identities, compiler commands, restoring clock commands,
raw samples and sanitized environment metadata are in
`mesh-reject.json`. Only the original
procedural source and sanitized numerical record are public; temporary device
uploads were removed and launchable applications were not replaced.

### Renderer fixed interpolation safety at 1 GHz

The earlier `Scene3D.Runtime` rope overflow above describes the **historical
snapshot**, not the current result. The retained safety adaptation fixes affine
multiply/add cancellation, gradient multiples and row/span stepping in the
shared Smooth/Phong rasterizer. It does not alter game content, simulation,
resolution, texture mapping, filters, shadows or presentation quality.

Plane preparation and offscreen affine cancellation remain wide. A **single
typed raster kernel** uses 32-bit row/span/shader arithmetic only after a
conservative four-corner range proof over the full framebuffer-width/half-height
rectangle. The proof includes one-past row/span advances, unrolled gradient
multiples and 960 units of Bayer headroom; it rejects large slopes before forming
its own sums. The affine x multiply/add stays wide even on this proven narrow
path. Unproven halves retain the general wide fallback, without saturation,
modulo assumptions, epsilon, input-specific exceptions or quality toggles.
The public API remains C++17 and the vendor implementation private C++20.

After the final production/test edit, **five Release, five ASan+UBSan and five
actual Miyoo ARM Release checks passed**: `PublicAPI`, `RenderModes`,
`SmoothRaster`, `RasterEdges` and the actual `Scene3D.Runtime` rope caller.
Host Release used 320x240/four bands/one lane; sanitizers and ARM used the same
resolution/bands with two lanes. Host selections took 0.49 s and 2.02 s.
The focused regression checks independent color/depth results with high slopes,
large positive/negative origins, packet tails, row/range/Bayer boundaries,
clipped and thin triangles, strict depth/shadow-flag preservation, and equivalent
Phong homogeneous attributes exceeding 32 bits. Sanitizers had no suppression.

Static ARM GCC 15.3 checks observed **1,000,000 kHz before and after every
caller**. The original 400/1200 MHz, ondemand policy was restored exactly.
Headless checks did not replace launchable apps or alter menu/audio services;
temporary uploads were removed.

An isolated CPU raster control used a 63-pixel row, 12,000 iterations per sample,
seven retained samples per run and two runs per variant in
selected/narrow/narrow/selected order. Monotonic wall-time medians were
**33.220 ms selected versus 33.298 ms defined narrow control**, with identical
checksums. The 0.99766 ratio is **parity/noise, not a speedup**. The earlier
always-wide control took 65.571 ms versus 33.513 ms narrow (1.957x); that
unnecessary common-case penalty is absent in the final safe fixture. Unproven
cases still pay the wide fallback. These are isolated CPU-work measurements,
**not game-frame/FPS, LCD throughput or sustained thermal evidence**.

Pinned normalized upstream/final Smooth identities, the frozen five-file
source manifest, exact scoped commands, all verification scopes, raw control
samples and limits are in
`smooth-fixed.json`. Vendor files and
source/output hash guards remain intact. New MSVC/Clang compilation, other
resolution profiles, ARM sanitizers and full-game performance were not checked.
The separate C++17 mesh-reject benchmark is excluded from the default build,
links no renderer/HAL and has no default CTest timing threshold; its rejected
production reorder remains rejected.

### Vertex colours

`.mesh.json` may carry an optional per-vertex `colors` stream ([SDK conventions](SDKConventions.md#saved-3d-project-data)); `Mesh3DView::colors` passes it to `create_mesh`. `Vertex3D` does not grow. At creation the renderer expands the stream to one RGB8 triple per face corner, in source face order, which Pip3D's chunk builder preserves. That costs three bytes per index, counted in the resource budget. A per-vertex attribute would have had to enter Pip3D's chunked UV/normal deduplication. Meshes without colours allocate nothing extra.

`VertexColor498ceee4.cmake` composes after `MeshFilter498ceee4.cmake`. An instance borrows its mesh's corner array. Mesh drawing picks a face-body instantiation once per chunk: uncoloured instances run the original body, unchanged, and coloured ones add the following once-per-face work:

| Path | Behaviour with colours | Added per-pixel work |
|---|---|---|
| Smooth (Gouraud, untextured or textured) | Each corner's base colour is material colour × vertex colour, replacing faceR/G/B. The corner is then lit as before, and the existing per-corner RGB interpolation draws the gradient. | None on untextured Smooth, which already interpolates RGB. Textured Gouraud loses the rasterizer's equal-corner-light (`flatLight`) shortcut once its corners differ, as with any varying lighting. |
| Flat, Unlit, Phong, lightmapped | The rounded integer average of the three corners multiplies faceR/G/B once per triangle. One solid colour per face. | None |

The face pays nine table lookups and multiplies (Smooth) or three (Flat). `c / 255` comes from an exact constant table, so a white vertex colour multiplies by exactly 1.0 and an all-white stream renders byte-identically to no stream. Importers should still prefer one submesh per colour for faces that are uniformly coloured. That costs nothing at runtime, and only real gradients need the stream.

Desktop measurement used the procedural benchmark's new `--untextured`, `--flat` and `--vertex-colors` options (`--vertex-colors` gives each cube-face corner a different colour). Build: Windows, MSVC 19.50 Release, 320x240, four bands, one lane, moving camera, 120 measured frames. Each value is the median of five runs' median render wall time. Baseline is the unmodified renderer built before this change, interleaved run for run with the new build on the same host.

| Cubes | Path | Baseline us | No colours us | With colours us | Checksum, no colours |
|---:|---|---:|---:|---:|---|
| 64 | Smooth untextured | 1134.5 | 1130.0 | 1138.4 | identical |
| 64 | Flat untextured | 576.8 | 583.9 | 585.0 | identical |
| 64 | Gouraud textured | 1767.4 | 1771.9 | 2002.8 | identical |
| 64 | Flat textured | 1356.6 | 1366.6 | 1366.7 | identical |
| 512 | Smooth untextured | 7681.1 | 7694.9 | 7744.8 | identical |
| 512 | Flat untextured | 3836.8 | 3845.6 | 3867.5 | identical |
| 512 | Gouraud textured | 10800.6 | 10815.5 | 12120.2 | identical |
| 512 | Flat textured | 7865.8 | 7957.9 | 7955.2 | identical |

Every uncoloured checksum matched the baseline, including the default textured Gouraud workload. Uncoloured timing moved by −0.4% to +1.2%, with Smooth paths flat and Flat paths slightly slower. The uncoloured face body is the original code, so this is consistent with code layout, but it was not separately isolated. Coloured Smooth and Flat cost about 1% or less over the uncoloured mesh. Coloured textured Gouraud costs about 12%, which is the textured rasterizer's varying-light path, not the colour lookup. These are desktop numbers. Miyoo numbers follow; **T113 measurements are still pending.**

Miyoo Mini Plus at an observed **1 GHz** (checked before and after every run), static GCC 15.3 Release, 320x240, four bands, two lanes, worker CPU 1, moving camera, four warmups and 64 measured frames. Each value is the mean of two runs' median render wall time, the two runs in reversed order. Both runs of every configuration produced the same checksum.

| Cubes | Path | No colours ms | With colours ms | Change | No colours process CPU ms | With colours process CPU ms |
|---:|---|---:|---:|---:|---:|---:|
| 64 | Smooth untextured | 4.468 | 4.784 | +7.1% | 8.75 | 9.40 |
| 64 | Flat untextured | 1.963 | 2.008 | +2.3% | 3.81 | 3.89 |
| 64 | Gouraud textured | 5.713 | 6.188 | +8.3% | 11.17 | 12.15 |
| 64 | Flat textured | 4.520 | 4.562 | +0.9% | 8.83 | 8.90 |
| 512 | Smooth untextured | 30.119 | 32.867 | +9.1% | 59.01 | 64.23 |
| 512 | Flat untextured | 12.286 | 12.671 | +3.1% | 24.10 | 24.87 |
| 512 | Gouraud textured | 34.499 | 37.446 | +8.5% | 67.64 | 73.44 |
| 512 | Flat textured | 26.040 | 26.428 | +1.5% | 51.07 | 51.84 |

On the Cortex-A7 the Flat paths stay cheap (+0.9% to +3.1%), as on the desktop. Coloured Smooth paths cost 7–9%, untextured included, unlike the desktop's ~1% for untextured Smooth. The per-face lookup is the same on both, so the ARM difference is in the per-pixel colour interpolation. It is consistent with the corners no longer being equal, but that was not isolated. Flat untextured renders in 41–44% of the Smooth untextured time, and Flat textured in 75–79% of the Gouraud textured time.

The same gradient test on the real Pokémon scene is in [Lighting, texturing and presentation](#lighting-texturing-and-presentation-on-the-miyoo-at-1-ghz) below.

### Lighting, texturing and presentation on the Miyoo at 1 GHz

This pass measured the private Pokémon slice's deployed configuration: 320x240 rendering to the 640x480 panel through the MI GFX helper, four bands, two lanes, 48 kHz mono audio, interpolation, nearest filtering, shadows, a 100 Hz simulation and the scripted Town/Route camera path. The CPU was at an observed 1 GHz. Every row pools two 128-interval runs (256 intervals) after six warmup frames, with the runs interleaved and in reversed order. Rates divide total intervals by total elapsed time. p50/p95 are nearest-rank over the raw intervals. Lighting and texturing variants were produced by editing copies of the scene and material data: every `MeshRenderer3D` was forced to `lighting=1` (Flat) or `lighting=0` (Unlit), and the untextured materials took each texture's average colour. The executable did not change. Fixed updates stayed at 99.6–100.3/s.

**The presenter, not the renderer, was the largest remaining cost.** The installed page-flip helper called `FBIOPAN_DISPLAY` before replying to the game. On this driver the pan blocks until the next vblank, about 16.7 ms. The game therefore waited for the pan inside `present()` and then waited again in the loop's own vblank/timer pacing. An 18 ms Town frame was held for three refreshes, giving a constant 50.28 ms interval (19.9 fps). The retained helper replies right after the blit to the hidden page and pans afterwards. It reads the next request only after the pan returns, so every blit still targets the hidden page. With that helper, the loop's 60 Hz cap is removed so the blocking pan alone paces the output (`SPS_CAPACITY_UNCAPPED=1`). Static source and actual panel captures were byte-identical to the synchronous helper and to unflipped presentation.

| Town variant | Synchronous flip fps (p50 / p95 ms) | Async flip, vblank-paced fps | p50 ms | p95 ms | Unflipped fps |
|---|---:|---:|---:|---:|---:|
| Gouraud textured (shipped) | 19.9 (50.28 / 50.29) | 54.3 | 18.19 | 20.27 | 54.8 |
| Flat textured | 19.9 (50.28 / 50.30) | 58.9 | 16.77 | 18.25 | 54.3 |
| Unlit textured | 19.9 (50.28 / 50.31) | 59.5 | 16.74 | 18.20 | 55.3 |
| Gouraud untextured | 24.8 (33.52 / 50.28) | 59.7 | 16.75 | 16.95 | 57.8 |
| Flat untextured | 29.2 (33.52 / 33.64) | 59.7 | 16.76 | 16.90 | 58.4 |

| Route variant | Synchronous flip fps (p50 / p95 ms) | Async flip, vblank-paced fps | p50 ms | p95 ms | Unflipped fps |
|---|---:|---:|---:|---:|---:|
| Gouraud textured (shipped) | 17.3 (50.28 / 67.04) | 31.8 | 31.20 | 34.01 | 31.2 |
| Flat textured | 19.3 (50.28 / 67.03) | 34.2 | 29.00 | 31.73 | 34.0 |
| Unlit textured | 19.2 (50.28 / 67.03) | 35.1 | 28.35 | 31.03 | 34.6 |
| Gouraud untextured | 19.5 (50.28 / 67.02) | 38.9 | 25.41 | 28.10 | 38.5 |
| Flat untextured | 19.9 (50.28 / 50.29) | 53.4 | 18.53 | 20.27 | 53.8 |

**Async flip and loop pacing phase-lock.** If the async helper keeps the loop's 60 Hz cap and vblank waiter, frames shorter than 16.7 ms lock to two refreshes. The game finishes early, the next present waits for the pending pan, and then the loop waits for another vblank. Town Flat untextured fell to 30.06 fps (p50 33.52 ms), and Town Flat textured had a p95 of 37.20 ms. Turning off only the loop's vblank waiter left 10 ms timer quantization: 49.98 fps for Flat untextured. Only uncapped, pan-paced output delivered 59.4–59.7 fps for sub-budget frames. Do not combine a blocking flip with another per-frame vblank wait.

The unflipped path blits to the visible page during scanout. It is structurally prone to tearing, where one refresh shows parts of two frames; scanout was not measured here. The async flip keeps double buffering with the same throughput.

A pipelined helper variant was rejected. It replied after the CPU copy and deferred the fence wait as well as the pan. Route improved by 3.8% (31.7 to 32.9 fps), but Town tails worsened: p95 rose from 20.0–20.2 to 22.3–23.0 ms and the maximum from 24 to 40–44 ms. A present that arrives while the previous fence and pan are still pending waits up to a refresh.

**Flat textured as a game option.** Flat textured changes 46–68% of pixels in the static captures, but only slightly: mean absolute channel difference 1.7 (Route) to 3.2 (Town), 99th percentile 21 levels. The scenes are mostly horizontal ground and box geometry, so per-face lighting reads almost the same as Gouraud. Unlit textured is visibly washed out (mean difference 34–50). With the corrected presenter, Flat textured takes Town from 54.3 to 58.9 fps (p95 20.27 to 18.25 ms) and Route from 31.8 to 34.2 fps (+7.5%). Route remains far over budget: its cost is textured raster and planar shadows, not lighting. Untextured Flat reaches 53.4 fps on Route, which shows texturing is Route's dominant cost; that is a large look change, not an equivalent renderer.

**Real-scene gradient vertex colours.** A scratch build backported the vertex-colour patch onto the game's SDK base. Every diorama mesh got a per-vertex gradient colour stream from its normalized position, mapped to 160–255 per channel. Textures stayed on. Same contract and pooling as above, with the async helper vblank-paced and the synchronous flip for comparison:

| Workload / variant | Vblank-paced fps | p50 ms | p95 ms | Synchronous flip fps |
|---|---:|---:|---:|---:|
| Town, Gouraud, no colours | 53.9 | 18.34 | 20.42 | 19.9 |
| Town, Gouraud, gradient colours | 52.5 | 18.69 | 20.73 | 19.9 |
| Town, Flat, no colours | 58.3 | 16.87 | 19.26 | 19.9 |
| Town, Flat, gradient colours | 58.6 | 16.81 | 18.72 | 19.9 |
| Route, Gouraud, no colours | 30.9 | 32.09 | 35.38 | 16.7 |
| Route, Gouraud, gradient colours | 29.2 | 34.19 | 37.50 | 15.5 |
| Route, Flat, no colours | 33.9 | 29.27 | 32.24 | 19.4 |
| Route, Flat, gradient colours | 33.7 | 29.47 | 32.39 | 19.5 |

Gradient colours cost about 2.5% (Town) and 5.6% (Route) frame rate under Gouraud, consistent with textured Gouraud losing its equal-corner-light shortcut. Under Flat they are within run-to-run noise.

**Hotspots.** Bounded single-lane `ITIMER_PROF` sampling of the shipped Gouraud workload and its Flat variant (no audio, 256 intervals, 514–1,149 samples) attributed most samples to known costs:

| Sampled share | Route Gouraud | Route Flat | Town Gouraud | Town Flat |
|---|---:|---:|---:|---:|
| Textured triangle fill (both instantiations) | 50.7% | 48.9% | 51.2% | 48.5% |
| Planar shadow triangles and bands | 21.1% | 21.4% | 14.8% | 14.6% |
| Banded mesh instance drawing, including vertex lighting | 10.8% | 6.5% | 5.9% | 3.9% |
| Scene runtime values, `World::get`, name comparisons, pose normalization/validation | 8.4% | 8.5% | 10.1% | 12.5% |

A phase sample of the two-lane game, async helper, attributed 24.6 ms of Route's 31.6 ms interval to the render callback (19.9 ms owner CPU), 2.6 ms to fixed updates and 3.9 ms to presentation (0.33 ms CPU, the rest waiting for the GFX fence). Town took 12.5, 1.7 and 4.0 ms. Textured fill and planar shadows are the large single costs, and earlier passes already optimized or rejected changes there (perspective correction, shadow-depth cache, shadow pair NEON, span variants). Banded drawing exceeds 10% only under Gouraud, where Flat lighting is the existing remedy. The scene-side group spans several functions, none above 4.2% on its own. No new renderer change was justified, and none was made.

These are short samples. They do not establish sustained thermal behaviour, unique LCD scanout or T113 performance. Sanitized numbers are in `miyoo-lighting-presenter.json`.

### Forward point-light cost at one gigahertz

`blit_renderer_bench` gained `--lights 0..4`, which installs that many static forward
point lights (`Renderer3D::set_point_light`, the renderer's fixed four slots) around
the cube grid at range 8 and intensity .9, alongside the usual directional light. The
fixture is otherwise unchanged: offscreen `render()` capacity only, no presenter, no
simulation, no audio, 320x240, four bands, two lanes pinned to CPU 1, Gouraud
perspective-textured cubes.

The question this answers is whether the per-pixel lighting term is large enough to
justify replacing the forward path with Pip3D v1.0.0's per-band deferred lamp pass.
Device: Miyoo Mini Plus, dual Cortex-A7, governor `performance` with min/max pinned to
an observed 1 GHz (`cpuinfo_cur_freq` read back as 1000000 before and after). Build:
`t113.toolchain` (Bootlin `armv7-eabihf`, GCC 15.3.0), Release, `BLIT3D_WIDTH=320`,
`BLIT3D_HEIGHT=240`, `BLIT3D_BANDS=4`, `BLIT3D_RENDER_THREADS=2`,
`BLIT3D_RENDER_WORKER_CPU=1`, guard band 0. Medians are nearest-rank over 32 frames
after four warmups; three interleaved passes per case.

Medians below are per-cell medians of three interleaved passes, taken with float
contraction disabled (see "Float contraction and span-path parity" below).

| Workload | Lights | Wall median us | Process CPU median us |
|---|---:|---:|---:|
| 512 cubes (6,144 triangles), moving camera | 0 | 35,483 / 36,053 / 36,057 | 66,817 / 66,849 / 67,019 |
| 512 cubes (6,144 triangles), moving camera | 4 | 39,738 / 39,772 / 39,902 | 74,984 / 74,992 / 75,209 |
| 64 cubes (768 triangles), static camera | 0 | 5,925 / 5,970 / 6,023 | 11,017 / 11,044 / 11,060 |
| 64 cubes (768 triangles), static camera | 4 | 6,929 / 6,960 / 6,968 | 12,950 / 12,977 / 12,990 |

**Four point lights cost 10.3% wall / 12.2% process CPU at 6,144 triangles, and
16.6% / 17.5% at 768.** The share rises as geometry falls because lit-pixel count does
not scale with triangle count. Checksums are stable per configuration across all three
passes (moving-camera 512-cube: `256fd52780dba8bd` with no lights, `747a9bae0756f2da`
with four), so the delta is not a rendering-order artifact. The same experiment run on
the contracting build gave 13.4% / 13.0%; that pass is recorded as superseded in the
JSON rather than discarded.

This keeps the earlier attribution intact: at shipped scene settings textured fill and
planar shadows dominate, and per-pixel lighting never appears as a sampled hotspot.
Forward point lights are affordable but not free, so the practical authoring rule is
to keep lit area bounded rather than to rewrite the lighting stage. A per-band
deferred lamp pass is **not** justified by these numbers: the geometry in the sampled
workloads is already cheaper to rasterize than the pixels lights touch, and v1.0.0's
lamp pass carries a Z-curve/`ScreenProjector` encoding that does not exist at the
pinned `498ceee4`. Revisit only if a real scene shows lighting dominating
`cpu_profile.hpp` samples with lights enabled.

Sanitized numbers are in
`miyoo-point-lights.json`. This is
renderer-only capacity at a pinned clock on Miyoo hardware; it is not displayed FPS,
not a game frame time, and not T113-S3 evidence.

### Float contraction and span-path parity

`blit_renderer_bench` was built three ways at 320x240 on the same source: ARM with the
NEON span kernels, ARM with `-DBLIT3D_SCALAR_SPANS`, and x86-64. The NEON capture did
not match the other two: **56 of 230,400 framebuffer bytes at 64 cubes, 48 with Flat
lighting, 52 with vertex colours, 137 at 512 cubes.** The untextured Smooth fixture
matched exactly, and so did the moving-camera case.

What the differences were not:

- **Not nondeterminism.** Three repeats of one binary produced byte-identical captures.
- **Not the span kernels.** A randomized probe of `draw_reference` against
  `draw_selected` (200,000 chunks, Flat and Gouraud, random depth patterns including
  shadow-flagged and zero entries) found **zero** mismatches.
- **Not NEON depth narrowing.** `vshrn_n_s32` in `depths4` matched the scalar
  `static_cast<uint16_t>(z >> 14)` at every extreme probed, including `INT32_MIN` and
  `INT32_MAX`.
- **Not the `fp-contract=off` guard in `detail/perspective_span.hpp`.** Widening that
  guard from `gradient_origin` to the whole header changed nothing (56/48/137/52,
  identical). The guard stays as it was.

The cause was **GCC's default `-ffp-contract=fast` inside the pinned pip3d rasterizer
translation unit** (`Pipeline.cpp.o` holds 2,995 `vfma`/`vfms` in the contracting
build). Choosing the scalar span kernels changes inlining, GCC then contracts a
different set of triangle-setup multiply-adds, and float setup rounds differently
before it is converted to fixed point. The differing pixels sit on diagonal triangle
edges and swap a dark texel for a lit one, which is what a one-texel address change
looks like.

The renderer targets now build with `-ffp-contract=${BLIT3D_FP_CONTRACT}`, defaulting
to `off`. With that default, **all 11 bench configurations are byte-identical across
the ARM NEON, ARM scalar and x86-64 paths**, and `ctest -R Blit3D` passes 13/13 under
qemu-arm and 13/13 on the Windows host. Setting `-DBLIT3D_FP_CONTRACT=fast`
reproduces the original 56/137-byte divergence exactly, which confirms both the
mechanism and the lever.

Contraction is a real optimization, so its cost was measured on the Miyoo Mini Plus at
an observed 1 GHz, 512 cubes, moving camera, three alternating passes: **disabling it
costs 2.6% wall and 1.0% process CPU** (contraction off: wall 35,483-36,057 us,
process CPU 66,817-67,019 us; contraction fast: wall 34,974-35,694 us, process CPU
66,103-66,183 us). That is
cheaper than having two renderer paths disagree on pixels, so `off` is the default.
`fast` remains available as a documented knob; re-enabling it requires re-proving
NEON/scalar pixel parity first. MSVC's default `/fp:precise` does not contract, so the
MSVC branch needs no option.

Sanitized numbers, the falsified hypotheses and the parity matrix are in
`miyoo-fp-contract.json`. This is
renderer-only capacity at a pinned clock on Miyoo hardware; it is not displayed FPS,
not a game frame time, and not T113-S3 evidence.

### Imported-model render capacity at one gigahertz

Every measurement above used the bench's generated cubes. `blit_renderer_bench
--mesh PROJECT_ROOT MESH_NAME` now loads a real imported model instead: the
descriptor is read by `sdk::ProjectAssets::mesh3d()` — the same loader a running
scene uses, including vertex/normal/index validation and material and texture
resolution — then uploaded as one mesh per primitive and placed as one instance per
primitive per `--cubes` copy, keeping each primitive's authored tint and texture.
`--texture-size 8..256` resizes the procedural fixture's checker only, and is rejected
with `--mesh`, since a loaded model's textures are fixed by their asset.
`--unlit` selects `LightingMode3D::Unlit`, the mode a fully baked model uses;
`--single-sided` disables the default double-sided draw, and `--pixel-art` switches the
texture filter. `--affine` selects affine texture mapping. `--shadows` turns on ground
shadows for every placed instance; the fixture's default directional light `{0,0,1}` runs
parallel to a horizontal receiver and casts nothing, so `--shadows` implies `--sun`, a unit
downward light, which makes `--sun` against `--sun --shadows` a one-variable comparison.
`--cubes` accepts any count from 1 to 512, so an exact triangle budget
can be placed; for a loaded model it counts copies, one instance per primitive per copy.
The fixture is `examples/three-d-workshop`: `assets/mesh/pavilion.mesh.json`, 84
vertices, 5 primitives, 40 triangles per copy, four materials, one 8x8 texture shared
by two primitives and uploaded once. Each copy sits in the same grid cell a cube
would occupy (model AABB centre to the cell origin, longest axis to 1.6 world
units), so the two fixtures are comparable at the same `--cubes`.

Device: Miyoo Mini Plus, dual Cortex-A7, governor `performance`, observed 1 GHz
read back before and after; `t113.toolchain` GCC 15.3.0, Release, 320x240, 4 bands,
2 lanes, worker CPU 1, contraction `off`, four warmups, medians over 16 or 32 frames.

| Fixture | Copies | Shading | Lights | Vertex colours | Textured | Triangles | Passes | Wall median us | Process CPU median us |
|---|---:|---|---:|---:|---|---:|---:|---:|---:|
| cubes | 64 | Flat | 0 | no | yes | 768 | 5 | 4,965 | 8,937 |
| cubes | 64 | Gouraud | 0 | no | yes | 768 | 3 | 5,958 | 11,120 |
| cubes | 64 | Gouraud | 0 | yes | yes | 768 | 3 | 6,426 | 11,719 |
| pavilion | 64 | Unlit | 0 | no | yes | 2,560 | 5 | 7,608 | 13,362 |
| pavilion | 64 | Flat | 0 | no | yes | 2,560 | 8 | 8,586 | 15,245 |
| pavilion | 64 | Gouraud | 0 | no | no | 2,560 | 8 | 12,699 | 22,820 |
| pavilion | 64 | Gouraud | 0 | no | yes | 2,560 | 8 | 14,098 | 25,186 |
| pavilion | 64 | Gouraud | 4 | no | yes | 2,560 | 5 | 17,451 | 30,901 |
| cubes | 512 | Unlit | 0 | no | yes | 6,144 | 5 | 26,536 | 47,119 |
| cubes | 512 | Unlit | 0 | yes | yes | 6,144 | 5 | 25,430 | 48,026 |
| cubes | 512 | Flat | 0 | no | yes | 6,144 | 5 | 27,463 | 51,635 |
| cubes | 512 | Gouraud | 0 | no | yes | 6,144 | 3 | 35,204 | 67,394 |
| cubes | 512 | Gouraud | 0 | yes | yes | 6,144 | 3 | 37,742 | 70,574 |
| pavilion | 512 | Unlit | 0 | no | yes | 20,480 | 5 | 47,233 | 86,236 |
| pavilion | 512 | Flat | 0 | no | yes | 20,480 | 3 | 55,090 | 100,415 |
| pavilion | 512 | Gouraud | 0 | no | yes | 20,480 | 6 | 94,628 | 173,510 |
| pavilion | 512 | Gouraud | 4 | no | yes | 20,480 | 5 | 106,931 | 196,007 |

What that says about authored content:

- **The model is not slower than cubes per triangle.** Process CPU per submitted
  triangle is 8.47-9.84 us for the pavilion at 2,560-20,480 Gouraud triangles, against
  10.97 us for 6,144 Gouraud cubes. Loading and authored shape are not costs of their
  own; triangle count and lit pixels are.
- **Shading mode is the largest single lever, and it is far larger for real models than
  the cube fixture suggested.** `--unlit` (no shading at all, which is what fully baked
  vertex colour would be drawn with) makes the ladder measurable:

| Workload | Unlit us | Flat us | Gouraud us | Gouraud over Unlit |
|---|---:|---:|---:|---:|
| pavilion, 2,560 triangles | 13,362 | 15,245 | 25,186 | +88.5% |
| pavilion, 20,480 triangles | 86,236 | 100,415 | 173,510 | +101.2% |
| cubes, 6,144 triangles | 47,119 | 51,635 | 67,394 | +43.0% |

  Gouraud therefore costs 88.5% / 101.2% more process CPU than no shading on the real
  model, against 43.0% for cubes. Flat already captures most of that win — the
  Flat-to-Unlit step is only 14.1% (2,560 triangles) and 16.4% (20,480) — so moving an
  authored scene off Gouraud recovers about half the raster cost immediately, and the
  last 14-16% only becomes available once vertex colours genuinely carry the lighting
  instead of the shader computing it. That strengthens the Phase 1b plan (bake colour,
  shade flat or unlit) rather than weakening it.
- **Removing the texture saves only 9.4% process CPU** (8.91 vs 9.84 us per triangle),
  which keeps hand-written untextured NEON spans (P2) unpromising.
- **Forward point lights behave the same on real geometry:** four lights cost 22.7%
  process CPU at 2,560 triangles and 13.0% at 20,480, matching the cube measurements
  (17.5% at 768, 12.2% at 6,144). Still no case for a deferred lamp pass.
- **Back-face culling is the biggest zero-tooling win, and it is off by default.**
  `--single-sided` sets `double_sided=false`. Process CPU for the pavilion:

| Workload | Double-sided us | Single-sided us | Saving |
|---|---:|---:|---:|
| pavilion, 2,560 triangles | 25,186 | 14,757 | 41.4% |
| pavilion, 20,480 triangles | 173,510 | 100,251 | 42.2% |
| cubes, 6,144 triangles | 67,394 | 43,052 | 36.1% |

  `MeshRenderOptions3D::double_sided` defaults to `true`, so the bench default is the
  expensive setting and any closed model pays for drawing its own inside faces. It
  composes with shading: single-sided Unlit on the model costs 53,157 us against
  173,510 us for double-sided Gouraud at 20,480 triangles. That is the lever the
  NDS-budget slices rely on, and it needs no engine change.
- **PixelArt sampling costs more than Nearest.** +9.3% process CPU on the model at
  2,560 triangles, +5.4% at 20,480, +26.8% on 6,144 cubes. It stays an aesthetic
  option, not a performance default.
- **The vertex-colour stream is cheap.** Turning it on costs 1.9% process CPU under
  Unlit and 4.7% under Gouraud (6,144-triangle cube fixture), so baked content adds
  little runtime cost over the shading it replaces. Note that the shipped example
  meshes carry no `colors` array, so `--vertex-colors` is a no-op with `--mesh`; the
  colour-stream cost above is measured on the procedural fixture.
- **Parity holds for real assets, all options.** Every configuration — procedural and
  `--mesh`, across all three shading modes, with back-face culling and with PixelArt
  sampling — is byte-identical across ARM NEON, ARM scalar (`-DBLIT3D_SCALAR_SPANS`)
  and x86-64 at matched 320x240, and every device checksum reproduced under qemu-arm
  at the same `--frames`. A host build at 160x120 differs by render size, not by pixel
  path, so parity comparisons must pin `BLIT3D_WIDTH`/`BLIT3D_HEIGHT` on both sides.
  Checksums also depend on `--frames`, because the moving-camera run ends at a
  different camera position: compare captures only at identical frame counts.

Two limits are worth knowing before sizing an imported-model benchmark: the mesh
descriptor accepts at most 64 primitives, and `Renderer3D` rejects any capacity above
4,096, so the largest honest placement is 64 primitives x 64 copies. The bench fails
with that message instead of silently dropping copies. A single-copy (40 triangle)
lighting pair was measured and discarded: at sub-millisecond frame times the
pass-to-pass spread (589 us minimum, 9,194 us maximum in one pass) exceeds the
lighting term, so it is not evidence either way.

Twenty-five configurations were timed on the device across shading, texturing,
lights, back-face culling and texture filter; the record lists each with its checksum,
pass count and process CPU per submitted triangle, plus the excluded measurement
above. Numbers are in
`miyoo-imported-model.json`. This
is renderer-only capacity at a pinned clock on Miyoo hardware; it is not displayed
FPS, not a game frame time, and not T113-S3 evidence.

### A Nintendo DS triangle budget at one gigahertz

The 3D roadmap sizes its handheld slices against Nintendo DS budgets — at most 1,500
visible triangles after culling. `--cubes` previously accepted only 1, 64 and 512, so
that budget was not expressible; it now takes any count from 1 to 512, placing copies on
the smallest cubic grid that holds them. `1/64/512` keep their historical `1x1/4x4/8x8`
layouts and checksums, and `--cubes 125` is 1,500 procedural triangles while
`--cubes 37` on the pavilion is 1,480 triangles in 185 instances through the real asset
loader. Timed on the Miyoo Mini Plus at an observed 1 GHz, 320x240, four bands, two
lanes, moving camera, ten passes, renderer only (an earlier version of this section timed
the same fixture in five passes; every number below is the ten-pass battery):

| Fixture | Options | Wall median us | Process CPU us | us per triangle |
|---|---|---:|---:|---:|
| model, 1,480 tris | defaults (Gouraud, double-sided) | 9,435 | 17,057 | 11.53 |
| model, 1,480 tris | single-sided, Gouraud | 5,706 | 10,275 | 6.94 |
| model, 1,480 tris | single-sided, Flat | 3,572 | 6,694 | 4.52 |
| cubes, 1,500 tris | defaults (Gouraud, double-sided) | 11,230 | 21,176 | 14.12 |
| cubes, 1,500 tris | single-sided, Gouraud | 7,380 | 13,794 | 9.20 |
| cubes, 1,500 tris | single-sided, Flat | 5,818 | 10,682 | 7.12 |
| model, 1,480 tris | single-sided, Flat, 1 point light | 3,611 | 6,901 | 4.66 |
| model, 1,480 tris | single-sided, Flat, 4 point lights | 3,816 | 7,315 | 4.94 |
| model, 1,480 tris | single-sided, Flat, PixelArt | 4,752 | 8,683 | 5.87 |
| model, 1,480 tris | defaults, 4 point lights | 10,946 | 20,610 | 13.93 |
| cubes, 1,500 tris | single-sided, Flat, 4 point lights | 5,993 | 11,095 | 7.40 |
| model, 1,480 tris | single-sided, Flat, Affine | 3,241 | 5,947 | 4.02 |
| cubes, 1,500 tris | single-sided, Flat, Affine | 4,982 | 9,299 | 6.20 |
| model, 1,480 tris | single-sided, Flat, PixelArt, Affine | 4,297 | 8,183 | 5.53 |
| model, 1,480 tris | defaults, Affine | 8,832 | 16,442 | 11.11 |
| model, 1,480 tris at 160x120 | defaults (Gouraud, double-sided, Perspective) | 6,556 | 12,231 | 8.26 |
| model, 1,480 tris at 160x120 | single-sided, Flat, Affine | 2,210 | 4,094 | 2.77 |
| model, 1,480 tris | single-sided, Flat, vertex colours | 3,550 | 6,726 | 4.54 |
| model, 1,480 tris | single-sided, Unlit | 3,242 | 6,132 | 4.14 |
| model, 1,480 tris | single-sided, Unlit, vertex colours | 3,251 | 6,169 | 4.17 |
| model, 1,480 tris | single-sided, Flat, downward light, **shadows** | 6,777 | 11,440 | 7.73 |
| cubes, 1,500 tris | single-sided, Flat, downward light | 5,814 | 10,693 | 7.13 |
| cubes, 1,500 tris | single-sided, Flat, downward light, **shadows** | 8,540 | 15,122 | 10.08 |
| cubes, 1,500 tris at 160x120 | defaults (Gouraud, double-sided, Perspective) | 7,010 | 13,099 | 8.73 |
| cubes, 1,500 tris at 160x120 | single-sided, Flat, Affine | 2,781 | 5,415 | 3.61 |

- **The budget fits with room to spare.** 1,480 triangles through the loader is 3.57 ms
  wall at the disciplined end against a 16.7 ms frame budget at 60 FPS and 33.3 ms at 30
  FPS. This is the renderer alone: a real scene adds update, physics, audio, 2D/UI
  overlay and present on top of it.
- **Options, not triangles, decide the cost at this size.** Back-face culling removes
  39.8% of process CPU on the model (34.9% on cubes); Flat on top of culling removes a
  further 34.8% (22.6%). Single-sided plus Flat is **60.8% below** the shipped
  double-sided Gouraud default on the model. The same 1,500-triangle budget therefore
  costs a factor of 2.9 per triangle depending only on options the editor already
  exposes.
- **Back-face culling is not pixel-preserving, so it is an authoring call per asset.**
  Diffing full captured frames at matched options with and without `--single-sided`
  changes 0.94% of pixels on the pavilion at 37 copies (722 of 76,800, mean maximum
  channel difference 0.65 of 255), 1.00% at 64 copies, and 4.23% on `floor.mesh.json`
  (mean 1.52). Against the 16,25,45 clear colour no pixel appears or disappears on any
  fixture — each difference is the same pixel drawn with a different colour or depth
  winner — which is inside-face and silhouette-edge behaviour, and means culling is
  picking the geometrically correct face on these assets. Culling removes faces outright
  on genuinely two-sided or open geometry (flat planes seen from behind, ribbons, cards,
  leaves) and on inconsistently wound assets, so verify the picture after switching, not
  only the frame time.
- **Affine texture mapping is cheaper, as documented, and now measured.** `--affine`
  removes the per-pixel perspective divide: **11.2%** less process CPU on the model at the
  budget on top of single-sided plus Flat (6,694 → 5,947 us), 12.9% on cubes, and 3.6%
  against the shipped Gouraud defaults with nothing else changed. Single-sided + Flat +
  Affine together take the 1,480-triangle model to **65.1% below** the shipped
  double-sided Gouraud perspective default (5,947 vs 17,057 us). Affine does not buy back
  the PixelArt price: PixelArt still costs +37.6% over Nearest once mapping is affine.
- **Ground shadows are bigger than resolution, and the guide's old ranking had them
  fifth.** Enabling `cast_shadows` on every instance at the budget costs **+70.9%** process
  CPU and **+88.3%** wall on the model (6,695.2 → 11,440.2 us) and +41.4% / +46.9% on
  cubes. From the other side, a level where everything casts recovers **41.5%** by turning
  shadows off. That 41.5% is not directly comparable with the option ladder below: the
  ladder steps *down* from the shipped defaults with shadows off throughout, while this adds
  shadows on top of an already-disciplined scene. It is the biggest single change measured
  from either side. The earlier framing this replaces ("planar shadow drawing took 14.8% of
  Town and 21.4% of Route sampled render time") is a share of one scene render with some
  casters, not a whole-scene delta with every instance casting; both are correct for what
  they measure.
- **Shadow cost does not track shadow visibility.** At this budget the 185 copies stand on
  the receiver and hide it: turning shadows on changed **2 pixels of 76,800** while costing
  +70.9%. One copy at the same options changes 1.15% of pixels, eight copies 5.12%. A dense
  field of props resting on the ground is the worst case — full price, no visible shadow.
  Cast per mesh and look at the result. The fixture needs a downward directional light to
  cast at all: `--sun` swaps the bench's default `{0,0,1}` (parallel to a horizontal
  receiver, so no shadow) for a unit downward direction, and `--shadows` implies it, which
  makes `--sun` versus `--sun --shadows` a one-variable comparison. Shadows are off by
  default, so every configuration without `--sun` keeps the forward light and reports
  `light=forward shadows=0`. `Stats3D::submitted_triangles` counts mesh and billboard faces
  only, not ground-shadow triangles (up to four per face after receiver and near clipping),
  so microseconds-per-triangle is not comparable across `shadows=0` and `shadows=1`.
- **Resolution buys less than its pixel count suggests, and less than culling or Flat.**
  320x240 to 160x120 is a quarter of the pixels but only **28.3%** less process CPU on the
  model at the shipped defaults and 31.2% once single-sided + Flat + Affine is already
  applied (38.1% / 41.8% on cubes). Ranked as steps down from the shipped defaults, shadows
  off throughout: **back-face culling 39.8%, Flat 34.8%, halving the render size 28.3%,
  Affine 11.2%** — shadows are an axis you add rather than remove, and are priced above.
  The model shrinks less than the cube fixture does, so a larger
  share of the model's frame is resolution-independent; `blit_renderer_bench` does not
  split that residual into setup versus raster, so the split is not established here.
  Everything combines: single-sided + Flat +
  Affine at 160x120 is 4,094 us process CPU and 2.21 ms wall, **76.0% below** the shipped
  default at 320x240.
- **The cube fixture is conservative here.** At equal triangle counts the imported model
  is cheaper per triangle under every option combination, so sizing a budget on cubes
  overstates model cost. The conservative direction is not uniform, though: on resolution
  the cubes lose *more* than the model (see the ranking above), so cube-based sizing also
  overstates the sensitivity of real scenes to render size.
- **The per-vertex colour stream is free on a real model; the shading mode it unlocks is
  not.** `--vertex-colors` on the 1,480-triangle imported model costs **+0.4%** process
  CPU under Flat and **+1.0%** under Unlit over ten passes (wall -0.5% / +0.2%), against
  the +5.4% / +4.7% measured on procedural cubes — that cube cost does not reproduce on a
  185-instance imported model. So a vertex-colour bake is not worth doing to avoid
  colour-stream cost; it is only worth doing to switch a model from `Gouraud` or `Flat` to
  `Unlit`. With back-face culling already on at this budget that switch is worth **8.9%**
  process CPU (6,700.4 → 6,105.5 us, wall 3,567.0 → 3,243.4 us on the colour-probe fixture
  the claim is anchored to; the shipped asset gives the same answer, 6,694.3 → 6,131.8 us),
  which is smaller than the
  14.1% and 16.4% Flat-to-Unlit steps recorded in
  `miyoo-imported-model.json` at
  2,560 and 20,480 double-sided triangles. Both sets are correct for their own contracts;
  reach for the smaller number when the scene is already disciplined.
  A `colors` array is inert unless vertex colour is enabled: the colour-carrying probe
  renders byte-identically to the shipped asset with `--vertex-colors` off
  (`a81ecf3d323620aa`), and that identity still holds after the point-light change below.
- **Point lights reach Flat as well as Gouraud now — this is a behaviour change.** The
  pinned Pip3D Flat path used to have no `LIGHT_POINT` case:
  `Shading::calculateFaceLighting` → `calculateLambert` handled only
  `light.type == LIGHT_DIRECTIONAL`, unlike the Gouraud path's `calculateLighting`. Four
  point lights under Flat therefore changed **no pixels at all** (`a81ecf3d323620aa` at
  both `--lights 0` and `--lights 4`) while still costing **+4.1%** process CPU, because
  `collectActiveLightsForBounds` ran in both modes; the same identity held for cubes and,
  checked independently on x86, for `floor.mesh.json`. That gap has been closed: the
  overlay's `calculateLambert` now has a `LIGHT_POINT` branch that samples each face's
  centre with the same quadratic falloff and range test Gouraud uses, and the banded
  single-colour path passes the instance centre. Flat lights four costs **+9.3%** process
  CPU (**6,694 → 7,315 us**) and now changes pixels; one light alone is **+3.1%** and
  changes 8,064 of 76,800 pixels (10.5% of the frame, captured with `--capture-prefix` and
  diffed). On the cube fixture four lights go from +0.4% (invisible) to **+3.9%**. Gouraud
  is unchanged by this and is still the most expensive place to put them: **+20.8%**.
  `Unlit` still takes the uniform-colour path and skips shading, so an Unlit frame with a
  light stays **byte-identical** to none — the shipped model's Unlit checksum and the
  colour-probe Unlit checksum match across the change (`4a9a04e9bcbe2ac0`), which is the
  cleanest statement of what is still inert. Flat samples once per face, so a lamp lights
  a whole large face at one step rather than fading across it; smooth lamp falloff still
  needs Gouraud or smaller faces. `Shading.hpp` is one of our versioned overlay files, so
  the fix is an overlay change and the whole pin chain (RenderModes → MeshFilter →
  VertexColor) was re-derived to carry it. **Every existing Flat scene with a point light
  now renders differently**; this was not gated behind an option. The practical rule is
  unchanged: switch unused point-light slots to intensity 0. The public guides
  (`docs/site/src/start/3d-lighting.md`, `docs/site/src/api/three_d.md`) said Flat ignored
  point lights, and are corrected alongside this record.
- **A Flat face's centre is now built only when the light list holds a point light, and it
  saves nothing measurable.** That centroid exists purely as the sample position for the new
  branch, so a directional-only Flat scene was paying three adds, three multiplies and a
  `Vector3` per face for a value nothing read. The overlay now scans the (at most five) light
  entries for `LIGHT_POINT` first and leaves the sample pointer null when there is none, which
  is provably pixel-neutral: the pointer stays null exactly when the shading loop would never
  have dereferenced it. Measured against the unguarded build on the device at a pinned 1 GHz,
  five passes per arm, byte-identical at every light count on ARM and x86: **+0.3%** and
  **−0.1%** process CPU at 6,144 triangles (no point light / four point lights), **0.0%** and
  **+0.1%** at 1,500, against a five-pass sigma of 33-77 us. Nine operations per face are
  cheaper to leave in than the scan that avoids them, so this stays as dead-work removal and is
  not a lever. The cost of Flat point lights is the lighting term itself, which the guard does
  not touch: four lights measured **+3.9%** at 1,500 triangles (10,807 → 11,233 us) and **+3.2%**
  at 6,144 (32,116 → 33,147 us). Samples and pairs are in
  `miyoo-lambert-guard.json`; the overlay's
  `Shading.hpp` output pin moves with it (chain: ThreadState → RenderModes → MeshFilter →
  VertexColor).
- **PixelArt at the budget is expensive too:** +29.7% process CPU on the model
  (6,694 → 8,683 us) on top of single-sided plus Flat, matching the +26.8% measured on
  6,144 cubes.
- **Parity holds.** All thirty-two configurations — 320x240, 160x120, and the colour-stream probe set — are byte-identical
  across ARM NEON, ARM scalar (`-DBLIT3D_SCALAR_SPANS`) and x86-64 at matched render
  settings, and every device checksum reproduced under `qemu-arm -cpu cortex-a7` at the
  same `--frames`. Parity needs `BLIT3D_WIDTH`, `BLIT3D_HEIGHT` and the bench's `--frames`
  to match: the fixture drives the camera from the frame index (`phase = i * 0.075`) and
  reports the checksum of the *last* rendered frame, so the same 160x120 configuration is
  `4eae12660f9e4b91` at `--frames 16` and `e3affe509182dfc9` at `--frames 8`. An earlier
  revision of this section blamed such a mismatch on `BLIT3D_BANDS` and
  `BLIT3D_RENDER_THREADS`; that attribution was wrong and is corrected below and in
  `miyoo-bands.json`. `BLIT3D_RENDER_THREADS` never changes the
  framebuffer at all. A guard-banded t113
  cross-build (`-DBLIT3D_GUARD_BAND=16`, render size 352x264) also configures, builds
  `--mesh` and renders; its checksum differs by render size, not by pixel path.

Thirty-two configurations, each with checksum, pass count and process CPU per triangle,
are in `miyoo-nds-budget.json`; a comparison
pair must carry `base_config` and `compared_config` naming every option axis, because a checksum can
legitimately be shared by two configurations that were proved pixel-identical and can then
no longer say which row a comparison meant. All 197 comparisons across the seventeen
sample-schema records (246 samples) are anchored that way; the twelve older records use a
different schema.
The option axes a pair can name include `texture`, `meshes`,
`instances`, `instance_capacity`, `render_call`, `drawn`, `texture_uploads`,
`texture_upload_bytes`, `shift_z`, `shift_from`, `shifted_instances`, `occluder_z`, `billboards`,
`billboard_mode`, `billboard_blend`, `billboard_lit`, `billboard_hidden`, `billboard_size`,
`billboard_triangles`, `ropes`, `rope_radius`, `rope_single`, `rope_match`, `rope_triangles`,
`sync`, `rooms`, `portals`, `walls`, `visibility` and `room_far_plane`, which is what caught six
texture-size rows becoming ambiguous the moment the first of those records landed. Samples in these
records are unique by configuration rather than by checksum, because two configurations
that are proved pixel-identical share one.
Renderer-only
capacity at a pinned clock on Miyoo hardware; not displayed FPS, not a game frame time,
not T113-S3 evidence.

### Render band count and lane count at one gigahertz

`BLIT3D_BANDS` (default 8) and `BLIT3D_RENDER_THREADS` (default 1) are build options with
no measured price until now. Device medians, Miyoo Mini Plus, observed 1 GHz, 320x240,
moving camera, ten passes of sixteen frames, single-sided Flat already applied, process CPU
(wall in brackets), against the 4 bands / 2 lanes contract every record here uses:

| Bands / lanes | Imported model, 1,480 triangles | Cubes, 1,500 triangles |
| --- | ---: | ---: |
| 1 / 2 | −10.3% [+69.4%] | −12.3% [+62.9%] |
| 2 / 2 | −6.9% [+2.7%] | −6.1% [−7.9%] |
| 4 / 2 (contract) | 6,656.0 [3,501.3] | 10,668.5 [5,744.2] |
| 8 / 2 (default bands) | +7.1% [+11.8%] | +10.7% [+36.8%] |
| 16 / 2 | +26.0% [+26.1%] | +30.3% [+29.3%] |
| 4 / 1 (default threads) | −8.3% [+74.7%] | −4.1% [+78.5%] |
| 8 / 1 (both defaults) | −2.2% [+86.4%] | +9.3% [+103.5%] |

- **The default band count is a cost.** 320x240 with `BLIT3D_BANDS=8` (the default) costs
  **+7.1%** process CPU and **+11.8%** wall over 4 bands on the model, and **+10.7%** /
  **+36.8%** on cubes; 16 bands is +26.0% / +30.3%. Per-band setup and synchronisation is
  not free. The saving is pixel-identical for Flat and Unlit scenes — see the pixels point
  below — so it is the cheapest lever measured on those paths.
- **Never go below two bands with two lanes.** Band 0 stays on the owner thread, so one band
  leaves the worker idle and wall time rises **+69.4%** (model) / **+62.9%** (cubes) even
  though process CPU falls. Two bands is the cheapest CPU setting that still fills both
  lanes; four bands is the fastest wall time measured.
- **The second lane costs CPU to buy wall time.** At 4 bands, one lane uses **8.3%** less
  process CPU on model (**4.1%** on cubes) and takes **74.7%** longer in wall (78.5% on
  cubes). That is the quantified price of the guides' "use `BLIT3D_RENDER_THREADS=2` on
  dual-core devices": a few percent of renderer CPU for roughly half the frame.
- **Bands can change pixels; lanes never do.** Single-sided Flat renders `a81ecf3d323620aa`
  and 125 cubes render `fe1af4bb65bfa755` at bands 1, 2, 4, 8 and 16 with one or two lanes,
  on the device. The shipped default is not invariant: the same model drawn double-sided
  Gouraud with perspective mapping gives `d31435388955435c` at 1, 2 or 4 bands,
  `870003750815221e` at 8 and `95cfc79a78691696` at 16 — in steps of band height, and the
  x86 ladder fills in the same way (bands 3 and 6 both give `2f5a1fce88dde879`, 10 gives
  `13f2e7634b38aa5d`). Frame diffing the default at 4 against 8 bands at 320x240:
  **1,257 of 76,800 pixels** differ (1.64%, mean channel difference 0.043 of 255). The
  mechanism was not traced to a line; exposure sampling reaching
  `floor(3*band_height/4)+2` rows into a band is consistent with the step pattern.
- **Corrected claim.** A caveat published with the resolution-axis and shadow records said
  parity requires matching `BLIT3D_BANDS` and `BLIT3D_RENDER_THREADS`, citing
  `9c1e4ebc5cba6def` at 4 bands / 2 lanes against `a714fcb81c21ef90` at 8 bands / 1 lane at
  160x120. Neither checksum reproduces at 160x120 at `--frames` 5, 8, 16 or 32 in either
  build, and the mechanism was misattributed: lanes never change pixels, and the variable
  that actually differed was `--frames`, because the checksum is of the last frame and the
  camera pose is indexed by frame number. No stored percentage in any record is affected —
  every timing pair held bands, lanes and frames fixed at 4 / 2 / 16.

Samples, derived pairs and commands are in
`miyoo-bands.json`. Renderer-only cost at a
pinned clock on Miyoo hardware; not displayed FPS, not a game frame time, not T113-S3
evidence.

### Mesh and instance count at one gigahertz

The guides say to merge many small meshes that share a material into one, without pricing
it. `--meshes` cuts the procedural fixture's cubes into that many contiguous groups, each
becoming one mesh, one instance and one submission. Cube positions are baked into the
vertices, so instance transforms stay identity and every cube occupies exactly the same
world cell at every split: triangles and textured screen area are fixed and only the
submission count moves. Device medians, Miyoo Mini Plus, observed 1 GHz, 320x240, four
bands, two lanes, single-sided and Flat, moving camera, ten passes of sixteen frames,
against the one-mesh configuration every earlier record uses:

| Submissions | 1,500 triangles: process CPU us | vs 1 | Wall us | 6,144 triangles: process CPU us | vs 1 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 10,606.7 | — | 5,679.7 | 31,898.2 | — |
| 8 | 10,749.3 | +1.3% | 5,726.9 | 32,169.3 | +0.8% |
| 32 | 11,020.6 | +3.9% | 5,927.7 | — | — |
| 125 | 11,030.7 | +4.0% | 6,007.1 | 32,874.1 | +3.1% |

- **Merging is worth doing and worth little.** One mesh and one instance per cube instead
  of one per level costs +4.0% process CPU and +5.8% wall at 1,500 triangles (+3.1% /
  +4.2% at 6,144). That is one to two orders of magnitude below back-face culling, shading
  mode, texturing and render size, so it belongs in the "do it anyway" tier, not the
  "this will save my frame" tier.
- **The cost is per submission, not per triangle, and it is front-loaded.** At 1,500
  triangles the second submission alone adds 45.6 us of process CPU while the average across
  all 124 extra submissions is 3.4 us each. Budget by how many meshes and instances a scene
  has, not by how they are grouped.
- **Splitting is not pixel-neutral, and the reason matters more than the numbers.**
  `create_mesh` quantises vertex positions to int16 against the maximum absolute coordinate
  of that mesh alone (`libs/three_d/three_d.cpp:596-608`: extent is the max of `|x|`, `|y|`,
  `|z|` over the mesh, then position is scaled by `32767 / extent`), so the absolute step is
  about `extent / 32767` and each group snaps its own vertices differently. A 125-way split
  changed 169 of 76,800 pixels (0.22%) and an 8-way split 160 (0.21%), and the differences
  are hard edges — mean channel difference 141 of 255, maximum 205 — which is silhouette and
  face-boundary coverage flipping, not shading drift. A 64-way and a 125-way split come out
  byte-identical (`c94df2c1becd3680`), consistent with those groups sharing per-mesh extents.
- **This cuts against naive splitting.** Because the step is the mesh's own extent over
  32767, a single mesh spanning a large or far-from-origin level is coarse: a mesh reaching
  900 world units quantises at roughly 0.027 units. Re-centre a chunk's vertices about the
  origin and place it with the instance transform, which minimises that chunk's extent;
  splitting an already absolute mesh barely changes the extent, which is why the pixel
  differences above stay at 0.2%.

Samples, derived pairs and commands are in
`miyoo-mesh-submissions.json`.
Renderer-only cost at a pinned clock on Miyoo hardware; not displayed FPS, not a game
frame time, not T113-S3 evidence.

### What the renderer's own view culling already saves at one gigahertz

The guide's culling advice says "the renderer skips triangles outside the view, but every
visible mesh still costs scene work and setup each frame". The second half is what `--draw`
measures below. The first half had never been measured, and it decides how much of that
saving a scene gets for free. `--shift-z` translates instances along the view axis and
`--shift-from` picks the first one, so a chosen number of chunks sit beyond the far plane
while the rest stay in view — nothing is destroyed and nothing leaves the list
(`submitted_triangles` stays 6,144, `drawn` stays 512), so only the renderer's own
rejection can save anything. Device medians, Miyoo Mini Plus, observed 1 GHz, 320x240,
four bands, two lanes, single-sided and Flat, moving camera, 512-instance level, ten
passes of sixteen frames:

| Level state | Process CPU us | vs all on screen | Wall us | vs all on screen |
| --- | ---: | ---: | ---: | ---: |
| all 512 chunks in view | 33,427.3 | — | 17,845.7 | — |
| 32 chunks out, 480 in view | 32,252.1 | −3.5% | 17,466.6 | −2.1% |
| 128 chunks out, 384 in view | 28,866.6 | −13.6% | 15,482.7 | −13.2% |
| 256 chunks out, 256 in view | 23,504.8 | −29.7% | 12,621.6 | −29.3% |
| 512 chunks out, none in view | 816.7 | **−97.6%** | 609.8 | **−96.6%** |
| whole level 8 units closer (still partly on screen) | 21,344.8 | −36.1% | 11,934.7 | −33.1% |
| whole level 40 units out (past `far_plane` 40) | 691.4 | −97.9% | 676.6 | −96.2% |

- **The renderer reclaims almost all of an off-screen draw: a submitted-and-rejected chunk
  costs about 1.6 us** (512 live, listed, rejected instances cost 816.7 us total), against
  36.7 to 48.3 us for a chunk whose pixels are drawn ("What omitting a draw is worth"
  below).
- **So hand-written frustum culling of off-screen chunks is worth about 0.3%, not 30%.**
  With half the level off-screen the renderer already gets −29.7% CPU; an author removing
  those instances from the list as well gets −30.0%. The remaining margin is the
  bookkeeping.
- **Both mechanisms do the same work, and the pixels prove it.** Half off-screen renders
  `ea6efa208f51521c` — byte-identical to the `--draw 256` row of the culling record — and
  costs 23,504.8 us against 23,516.2 us, within 0.1%. 128 chunks out renders
  `e313953a236be780`, identical to `--draw 384`, at 28,866.6 us against 28,886.9 us.
- **Rejection is by the frustum, not by a tunable distance.** The level 8 units closer is
  still partly on screen and costs 21,344.8 us; 40 units out is past `far_plane = 40` and
  costs 691.4 us. Distance beyond that is free: 40 and 200 units out render the same
  background checksum `6659d29496566325`.
- **Read the culling ladder correctly: the 36 to 48 us per draw is for geometry the renderer
  is currently drawing.** It is real for hiding chunks that are on screen but not needed —
  behind a wall, in the next room, an interior courtyard — which the renderer cannot
  decline. It is not available for chunks already outside the frustum. What the renderer
  *cannot* decline — geometry inside the frustum hidden behind something nearer — is priced
  in the next section, at 46.0 us an instance.

Samples, derived pairs and commands are in
`miyoo-offscreen-culling.json`.
Renderer-only cost at a pinned clock on Miyoo hardware; not displayed FPS, not a game
frame time, not T113-S3 evidence.

### What rope segments cost at one gigahertz

`3d-scenes.md:86` says every rope segment counts in `max_draws`, and nothing had priced one.
`--ropes N` adds N instances of the shipped rope geometry - the hexagonal prism
`libs/game_scene/scene_3d.cpp:648-684` builds (12 side vertices, two 6-fan caps, 24 triangles) - on
the cube grid cells in cube order, at the shipped default rope's shape (0.125 long: `Rope3D` spans
2 units with `segments=16`; radius 0.04, the default `Rope3D::radius`). One GPU mesh serves every
segment, exactly as the runtime shares one mesh across a rope's segments. Device medians, Miyoo
Mini Plus, observed 1 GHz, 320x240, four bands, two lanes, single-sided and Flat, moving camera, the
1,500-triangle NDS-budget fixture, ten passes of sixteen frames. Base frame (no ropes): 11,135.5 us
process CPU, 6,069.6 us wall.

| Segments | Process CPU us | vs no ropes | Wall us | vs no ropes | us per segment |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 8 | 12,151.5 | **+9.1%** | 6,705.4 | +10.5% | 127.0 |
| 16 | 13,224.1 | **+18.8%** | 7,233.0 | +19.2% | 130.5 |
| 32 | 15,103.0 | **+35.6%** | 8,192.6 | +35.0% | 124.0 |
| 64 | 18,422.5 | **+65.4%** | 9,853.3 | +62.3% | 113.9 |
| 128 | 24,990.2 | **+124.4%** | 14,101.7 | +132.3% | 108.2 |
| 256 | 37,956.1 | **+240.9%** | 22,170.7 | +265.3% | 104.8 |

- **A segment costs 105-131 us, and the bill is per segment, not per rope.** At 4.4-5.4 us per
  triangle a segment is *cheaper* than the level's own geometry (7.4 us/triangle); the cost is that
  one `Rope3D` buys 16 to 63 submissions. One default rope adds 16 instances and **+18.8%** of a
  disciplined 11 ms frame; eight default ropes are **+124%**, and they also eat instance slots, so
  `Config3D::max_instances` default 64 cannot hold four of them. Fewer, longer segments: 4 segments
  is 0.5 ms where 63 is 7 ms.
- **Cost is setup, not coverage - the opposite of sprites.** Radius 0.01 (about one pixel across,
  effectively invisible) changes nothing measurable (**−1.0%**, inside the row's own spread); radius
  0.2, five times the default, adds only **+5.7%**. There is no coverage dial to turn.
- **Occlusion reclaims nothing.** Behind the occluder plate, byte-identically invisible
  (`af2a18c9f3a3fb25`, the plate-only checksum), 64 segments still cost **+91.6%** over the plate-only
  frame - **113.8 us a segment, the same 113.9 us they cost in full view**. Inside the ladder: the
  32, 64 and 128-segment rows render the **identical frame `d49be816ccb3a87d`** (the extra segments
  hide behind the cubes) and the 128 row still costs **+65.5%** more than the 32 row. 96 invisible
  segments at 103.0 us each bought no pixels.
- **A rope styles itself, and the measured lever finally reaches it.** The scene used to set only
  material and transform on each segment, so ropes kept the renderer defaults - Gouraud, perspective
  mapping, double-sided - whatever the project set for its meshes, and the biggest measured lever
  (back-face culling, −40% on meshes) silently missed them. `--rope-single` and `--rope-match` priced
  closing that gap before anything was changed: the level's single-sided option on 64 segments is
  **−16.2%** CPU (**−14.4%** wall), the whole option set (Flat as well) **−28.9%** (**−27.9%**). It is
  not free either: 3 of 76,800 pixels differ for the single-sided pair (a double-sided interior back
  face shows through the shipped cap fans' sub-pixel gaps) and 198 (0.26%) for the full match, where
  the prism stops being Gouraud-shaded against a Flat level. The shipped fix is *not* to borrow the
  level's `MeshRenderer3D`: a rope is now self-contained the way `Sprite3D` and `Ui3D` are, with
  `Rope3D` carrying `visible`, `cast_shadows`, `double_sided`, `lighting` and its own `r`/`g`/`b` tint.
  A `MeshRenderer3D` on the same entity now styles only that entity's meshes, so no field of either
  component is a silent no-op, and an author sets the rope's shading directly instead of inheriting a
  level's. Defaults keep the old picture (`Gouraud`, double-sided, the brown tint), so existing scenes
  render unchanged; an author who wants the cheaper look asks for it on the rope.

Samples, derived pairs and commands are in
`miyoo-rope-segments.json`. Rope physics - solver
steps, `rope_node` reads and the scene's per-frame transform work, which reads two node positions
per segment per frame (`scene_3d.cpp:1560-1562`) - is outside the fixture, so real rope cost is
above these figures. Renderer-only cost at a pinned clock on Miyoo hardware; not displayed FPS, not
a game frame time, not T113-S3 evidence.

### What re-applying a draw's render options each frame costs

The scene handed every draw its `MeshRenderOptions3D` and `cast_shadows` flag on *every* frame, in
both the mesh and rope loops, so an inspector edit showed up without a reload. Nothing had priced
that, and caching the applied options per instance inside `Renderer3D` looked like an obvious win.
`--sync 0|1|2` separates the two costs: `0` sets them once at placement and never again (a floor),
`1` re-applies the identical struct (what the scene did), `2` re-applies but toggles
`vertex_colors` and the shadow flag so any cache misses and the full Pip3D setter walk runs. All
three arms draw byte-identical frames by construction, and the record's `pixel_identity` block
lists the checksum that proves it for every rung. Device medians, Miyoo Mini Plus, observed 1 GHz,
320x240, four bands, two lanes, single-sided and Flat, moving camera, ten passes of sixteen frames.

| Submissions (1,500 triangles) | Re-apply vs never | Forced cache miss vs cached |
| ---: | ---: | ---: |
| 1 mesh, 1 instance | +0.1% | +0.1% |
| 8 | −0.1% | −0.1% |
| 32 | 0.0% | 0.0% |
| 64 | +0.4% | −0.3% |
| 125 (the disciplined fixture) | **+0.8%** | **0.0%** |
| 125 + 16 rope segments | +0.5% | - |
| 125 + 64 rope segments | +0.7% | - |
| 125 + 128 rope segments | +0.2% | - |

- **A renderer-side cache is not worth having: 0.0% at 125 submissions.** Forcing every instance's
  caches to miss costs nothing against a cache hit - the raw difference is 3 us on an 11.2 ms frame,
  and across meshes=1..125 the figure sits inside ±0.3%. The Pip3D setter walk behind the call is
  free here for a specific reason worth knowing: the overlay's `setDoubleSided` clears each
  instance's `chunkBandCache_.frameStamp`, and `Pipeline.cpp:1239-1244` rebuilds that cache whenever
  its stamp differs from the frame's, so it is already rebuilt once per render with or without the
  call. The proposal was implemented, measured at 0.0%, and reverted.
- **The calls themselves are the cost, and they scale with submissions, not triangles.** At the same
  1,500 triangles: +0.1% at one submission, +0.8% at 125. Ropes are the extreme because each
  segment is 24 triangles - +0.5% at 16 segments, +0.7% at 64 - then dilute as the frame grows
  (+0.2% at 128). A 24-pass alternating A/B run at 125 submissions puts the paired per-pass delta at
  +38.8 us (**+0.35%**), slower on 16 of 24 passes; that is the conservative number, and the +0.8%
  ladder figure is the single-configuration one.
- **The fix belongs in the scene, and is shipped.** `Scene3D` now compares the component and
  re-applies options and the shadow flag only when they changed (`options_version` on `Draw3D` and
  `RopeDraw3D`), which reaches the never-re-apply floor while keeping live editing. Transforms are
  *not* gated: the render-sample step can move any draw on any frame, and `set_transform` /
  `set_affine_transform` already short-circuit on an unchanged value.

Samples, derived pairs and commands are in
`miyoo-render-sync.json`. Renderer-only cost at a
pinned clock; the scene's own component polling is not in the fixture, so the shipped gate costs a
comparison this ladder does not pay. Not displayed FPS, not a game frame time, not T113-S3 evidence.

### What billboards cost at one gigahertz

These records predate [the eight-pixel spans](#billboard-spans-eight-pixels-at-a-time), which make visible `Nearest` billboards about 2.7 to 6.6 times cheaper to fill and hidden ones about 20 times. The comparisons between settings still show what the cost depends on; the absolute times are too high.

Three guide pages describe sprites and world UI and none of them had a number. `--billboards N`
adds N textured quads to the disciplined NDS-budget fixture (125 cubes split into 125 meshes,
1,500 triangles), one per cube cell in cube order, each 2x2 world units standing on its cell
floor, so the ladder changes only how many sprites are submitted. Device medians, Miyoo Mini
Plus, observed 1 GHz, 320x240, four bands, two lanes, single-sided and Flat, moving camera,
ten passes of sixteen frames, every row through `render_scene()`. Base frame (no sprites):
11,047.8 us process CPU, 5,991.3 us wall.

| Sprites | Process CPU us | vs no sprites | Wall us | vs no sprites | us per sprite |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 8 | 16,567.8 | **+50.0%** | 8,827.5 | +47.3% | 690 |
| 16 | 21,909.1 | **+98.3%** | 11,615.5 | +93.9% | 679 |
| 32 | 31,037.4 | **+180.9%** | 16,609.1 | +177.2% | 625 |
| 64 | 43,014.9 | **+289.4%** | 23,890.0 | +298.7% | 499 |
| 128 | 57,541.5 | **+420.8%** | 30,562.0 | +410.1% | 363 |

- **A sprite is the most expensive object the renderer draws, per object: 363 to 690 us.**
  That is 8 to 20 times the 21 to 48 us of an omitted mesh draw, because a mesh triangle at this
  budget covers a few dozen pixels while these quads cover far more. Cost is fill, not
  bookkeeping — and that is also what prices `max_billboards`, whose default of 64 already
  quadruples this frame, so raising it is a frame-time decision, not a free capacity one.
- **Facing mode and lighting are free.** Camera facing against the shipped `AxialY` is **+0.5%**
  CPU (+0.1% wall), `Fixed` is **−1.3%** (−1.5%), and `lit` is **+0.1%** (−0.8% wall) — all
  inside the row sigmas. Choose them for behaviour and look, never for speed.
- **Alpha over Cutout is about 6%** (**+6.1%** CPU, +5.5% wall) at 64 sprites. Prefer Cutout
  where edges can be hard, as the sprites page says; now it carries the size of the prize.
- **A hidden sprite is mostly free: `visible=false` on half of 64 is −45.5% CPU (−46.8% wall),
  and hiding all 64 is −74.2% (−74.9%).** Hidden billboards still sit in the list and their
  slots are still walked, which is why the all-hidden row does not return to the base.
- **A sprite hidden behind something pays for everything except the final pixels, so `visible`
  is the only off switch.** Sprites are depth-tested against meshes, so a wall does hide them -
  but nothing rejects a sprite as an object: its corner math, frustum clipping and span setup all
  run first. Behind the occluder plate - same checksum, nothing of them visible - 64 sprites still
  cost **+387.2%** CPU, and marking them invisible instead costs **−0.4%**.
- **Coverage is the dial.** The same 64 sprites at a quarter the area, fully behind the cubes and
  byte-identical to no sprites at all, still cost **+77.3%**; at 4x4 the frame is **+1088.6%**.
  A full-screen UI panel is that case.

Samples, derived pairs and commands are in
`miyoo-billboards.json`. The no-sprite base
reproduces `c94df2c1becd3680` from `miyoo-nds-budget.json`
and the plate rows reproduce `af2a18c9f3a3fb25` from the occlusion record below. Renderer-only
cost at a pinned clock on Miyoo hardware; not displayed FPS, not a game frame time, not
T113-S3 evidence.

### What hidden-but-submitted geometry costs at one gigahertz

The record above ends on a boundary: the renderer declines geometry outside the view, so
the 36 to 48 us per draw is available for geometry the renderer is *drawing*. The case that
was left unmeasured is the one portal culling exists for — a chunk fully inside the frustum,
fully submitted, invisible because something nearer covers it. The bench could not measure
it, because its fixture had no occluders. `--occluder` adds one opaque quad as the first
instance (two triangles, no texture), sized so that at distances 4..8 it covers the whole
frame for the whole moving-camera path, so the level behind it is inside the frustum and
fully hidden. Pairing it with `--draw` prices the hidden geometry, because the rows differ
only in how much invisible geometry is handed to the renderer. Device medians, Miyoo Mini
Plus, observed 1 GHz, 320x240, four bands, two lanes, single-sided and Flat, moving camera,
512-cube level plus the plate (513 instances, 6,146 triangles), every row through
`render_scene()` so the rungs differ by submitted geometry and nothing else, ten passes of
sixteen frames. Every row is the byte-identical picture `af2a18c9f3a3fb25`:

| Instances drawn (all others hidden by the plate) | Process CPU us | vs all drawn | Wall us | vs all drawn |
| ---: | ---: | ---: | ---: | ---: |
| 513 (plate plus whole level submitted) | 24,916.4 | — | 13,468.0 | — |
| 385 | 20,324.0 | −18.4% | 10,933.1 | −18.8% |
| 257 (half the level hidden and dropped) | 15,056.4 | −39.6% | 8,204.2 | −39.1% |
| 129 | 8,953.8 | −64.1% | 4,968.9 | −63.1% |
| 33 | 3,314.5 | −86.7% | 1,854.6 | −86.2% |
| 5 | 1,517.1 | −93.9% | 897.8 | −93.3% |
| 1 (plate alone) | 1,387.0 | −94.4% | 754.1 | −94.4% |

- **A hidden instance costs 46.0 us, 29 times what an off-screen one costs.** Plate up with
  everything submitted is 24,916.4 us; plate up with the hidden level left out of the list is
  1,387.0 us, and those two rows are the *same picture* — the 23,529.5 us between them is
  waste. Against the ~1.6 us the renderer charges an instance it rejects for being off screen
  (the section above), that is a factor of 29.
- **This is the number that separates the two culling ideas the guides used to lump
  together.** A frustum test on off-screen chunks earns ~1.6 us each. A portal or occlusion
  pass that hides half the chunks earns −39.6% CPU on this fixture, on a byte-identical
  frame. The renderer can do the first for free and cannot do the second at all.
- **Adding the plate itself is −25.6% CPU (−25.1% wall), not a cost.** Over a fully drawn
  level the plate wins the z-buffer, so hidden surfaces stop shading — early-z in one number —
  while their setup and rasterisation work is still paid for. That residual, not the pixels,
  is the 46 us. Where the plate stands is irrelevant once it covers the frame: z 6 is −0.1%
  and z 4 +0.4% against z 8, all rendering the same checksum.
- **Depth capture on an occluded frame is near free (+1.1% CPU, +2.1% wall).** The z-buffer
  already holds the hidden geometry, so a reprojection-ready scene adds only the copy. It
  costs +3.5% on a visible frame
  (`miyoo-depth-capture.json`), which confirms
  the capture charge scales with pixels actually shaded.
- **Read this as an upper bound.** One plate hiding everything, priced as two triangles, is
  the cheapest conceivably cheap occluder and the maximum payoff. A real level hides
  fractions of its chunks behind geometry that costs real triangles, so the collectable win is
  smaller — but 46 us per hidden instance is the price to size a portal system against.

Samples, derived pairs and commands are in
`miyoo-occlusion.json`. Renderer-only cost at
a pinned clock on Miyoo hardware; not displayed FPS, not a game frame time, not T113-S3
evidence.

### What a room/portal visibility pass costs at one gigahertz

The occlusion section above ended with "46 us per hidden instance is the price to size a portal
system against". `--rooms`, `--portals` and `--visibility` size the system itself. `--rooms 4..64`
re-lays the same 128 cubes as a chain of equal rooms along the view axis, split so each room is one
contiguous run of submissions; `--portals` decides how many boundaries are doors (no wall) and the
rest get a solid wall inside the room in front of them, which is what makes an unreached room
genuinely invisible rather than merely unreached. `--visibility` selects the arm: `0` no pass (what
the scene does today), `1` the pass runs every frame and the full list is still submitted, `2` the
pass runs and only reached zones are submitted. The pass is `sdk::Frustum3D` plus one box test per
zone plus a flood fill over boundaries that are open, in view and lead to a zone in view, and it
allocates nothing per frame. Device medians, observed 1 GHz, 320x240, four bands, two lanes,
single-sided and Flat, moving camera, five passes of sixteen frames, far plane widened to cover the
whole chain so the far rooms are inside the frustum.

| Zones, all boundaries sealed | Submitted | Renderer process CPU vs no pass | Same frame? |
| ---: | ---: | ---: | :--- |
| 4 rooms | 9 of 35 | **−41.5%** | byte-identical |
| 8 rooms | 5 of 39 | **−56.2%** | byte-identical |
| 16 rooms | 3 of 47 | **−69.3%** | byte-identical |
| 32 rooms | 2 of 63 | **−74.0%** | byte-identical |
| 64 rooms | 2 of 127 | **−81.5%** | byte-identical |

- **The pass is cheap and the skipping is the whole win.** The pass itself measures 14.9 us per
  frame at four zones and 29.7 us at sixty-four, roughly 0.25 us per extra zone, which is well under
  a per cent of these frames; its arm-to-arm delta brackets zero (−0.7% to +2.3% process CPU), so it
  is too small to price by A/B and the separate `zone_pass_wall` timing is the number to quote.
  Acting on the answer then removes 41.5% to 81.5% of renderer process CPU as the chain gets longer.
- **Skipping a sealed zone is exact, not approximate.** At every room count and portal count, all
  three arms draw the byte-identical frame (`23564f9f64608915` at four zones … `9e719d3f6fbe8cee` at
  sixty-four), so the saving is work the renderer was doing on invisible geometry rather than
  geometry deleted from the level.
- **Zones must be contiguous runs of submissions to be cheap.** With zones laid out as ranges,
  rebuilding the list costs nothing measurable: at every all-boundaries-open configuration,
  submitting the rebuilt list stayed within 3.4% of submitting the full list while the pass alone
  accounted for most of that. A zone scattered through the list would need a test per submission
  instead of a range copy. The shipped scene removes that design burden by sorting the submission
  vectors by zone once at prepare, so a room is one run whatever order its entities were authored in.
- **Zone count is a design budget with a small price.** 64 zones cost about 15 us a frame more than
  8 zones in the pass itself, which is nothing against the 41-82% the sealed rows recover. The 64
  rooms here are the shape of an indoor level; the ceiling on the saving is how much of the level
  sits behind an unreached boundary, so a corridor the player can see straight down recovers nothing.
- **The far plane is part of the comparison.** These rows widen `far_plane` to cover the chain,
  because otherwise the renderer's own frustum cull already declines the far rooms at about 1.6 us
  an instance (see the off-screen record) and the rows would measure the far plane instead of the
  pass. A real level whose far rooms are beyond the far plane needs no portal pass to hide them.

Samples, derived pairs and commands are in
`miyoo-portals.json`. The sweep was run twice: once with
a locally written frustum, then re-run on device after substituting the shipped `sdk::Frustum3D`,
with all 28 checksum sets identical between runs, so the recorded mechanism is the one
`libs/game_scene` would call. Renderer-only cost at a pinned clock on Miyoo hardware; not displayed
FPS, not a game frame time, not T113-S3 evidence.

`libs/game_scene` now ships this pass: `Zone3D`, `Portal3D` and `ZoneMember3D` carry the graph, the
scene sorts each zone's draws into one contiguous run at prepare, and the mask is the same flood over
`sdk::Frustum3D::intersects_box` measured here, in reserved storage, allocating nothing per frame.
Two differences from the fixture matter when reading these rows against a real game. First, the arm
that declines zones only applies when the camera is inside a zone; a camera inside none, or a level
with unzoned submissions, takes the frustum-only fallback, so these percentages are not available to
an outdoor camera that leaves geometry unzoned. Second, the fixture sealed boundaries with geometry
that stayed submitted, while the shipped pass also declines the wall itself when its zone is
unreached - that makes the saving at least as large, never smaller. The pass cost quoted above
(0.25 us per extra zone) is the shipped pass's cost too.

### What omitting a draw is worth at one gigahertz

The performance guide's seventh lever — set `visible` to false on meshes that are off
screen or too far away — has never been priced, while the cost of having a draw at all now
has been. `--draw` hands the renderer a prefix of the placed instances, which is exactly
what `GameScene3D` does for invisible objects: it leaves them out of the list passed to
`render_scene()` (`libs/game_scene/scene_3d.cpp:1593`, `:1704`). Nothing is destroyed, so
instance capacity, memory and handle lifetime are identical down a ladder. Cube and copy
indices rise with depth in the fixture, so a prefix means "stop drawing the far part of the
level". Device medians, Miyoo Mini Plus, observed 1 GHz, 320x240, four bands, two lanes,
single-sided and Flat, moving camera, ten passes of sixteen frames:

512-instance procedural level, 6,144 triangles drawn at full:

| Instances drawn | Triangles drawn | Process CPU us | vs all | Wall us |
| ---: | ---: | ---: | ---: | ---: |
| 512 | 6,144 | 33,581.7 | — | 18,080.9 |
| 384 | 4,608 | 28,886.9 | −14.0% | 15,493.0 |
| 256 | 3,072 | 23,516.2 | −30.0% | 12,621.2 |
| 128 | 1,536 | 16,917.0 | −49.6% | 9,071.2 |
| 64 | 768 | 11,931.4 | −64.5% | 6,506.7 |

The same lever on the imported model, where 185 instances are five primitives per copy and
a prefix can end part-way through a copy:

| Instances drawn | Triangles drawn | Process CPU us | vs all | Wall us |
| ---: | ---: | ---: | ---: | ---: |
| 185 | 1,480 | 6,635.7 | — | 3,541.5 |
| 148 | 1,192 | 5,840.3 | −12.0% | 3,144.9 |
| 111 | 896 | 4,965.5 | −25.2% | 2,614.0 |
| 74 | 594 | 3,898.3 | −41.3% | 2,158.6 |
| 37 | 300 | 2,373.0 | −64.2% | 1,502.5 |

- **Culling is close to linear in draws omitted, for geometry the renderer is drawing.** On
  the 512-instance level, halving the draws is −49.6% process CPU (−49.8% wall); on the
  imported model, drawing 37 of 185 instances is −64.2% (−57.6% wall). The section above
  bounds what that means: the renderer already declines geometry outside the view at about
  1.6 us a chunk, so this saving is available for on-screen-but-unneeded geometry, not for
  chunks the camera cannot see.
- **Price a saved draw at 21 to 48 microseconds.** The saving per omitted draw is 36.7 to
  48.3 us on the cube level and 21.5 to 28.8 us on the model, rising as more is culled
  because the first omissions are the deepest, largest-on-screen layers.
- **This is the other half of the mesh-count result, and the two are an order of magnitude
  apart.** Adding a submission that draws the same pixels costs about 3.4 us
  (`miyoo-mesh-submissions.json`);
  removing one that owned its own screen area saves 21 to 48 us. The per-draw cost is
  dominated by the pixels that draw owns, not the bookkeeping. Guides that put "set
  `visible` to false" and "merge small meshes" in one sentence rank them as comparable;
  they are not.
- **Not everything scales, so know the floor.** On the cube level, cost per drawn triangle
  climbs from 5.47 us to 15.54 us as coverage drops, so a level culled to one eighth of its
  draws still keeps roughly 39% of the frame in geometry setup, band preparation and
  clearing. That is the same non-scaling work the render-size axis measures.
- **Culling needs a splittable level.** With one mesh, the whole procedural level is one
  instance and cannot be partly culled at all — the bench rejects `--draw` above the placed
  instance count and says so. Aggressive merging for the +4% therefore removes the ability
  to take the −50%. Split by what can be culled, not only by material.

Samples, derived pairs and commands are in
`miyoo-omitted-draws.json`. Every ladder
row is byte-identical across the device, `qemu-arm -cpu cortex-a7` and x86-64 at matched
size, bands and lanes; each step changes pixels by construction, since geometry is removed.
Renderer-only cost at a pinned clock on Miyoo hardware; not displayed FPS, not a game
frame time, not T113-S3 evidence.

### Renderer capacity and the render entry point at one gigahertz

`Config3D` capacity is normally treated as a memory decision, and the scene guide tells
authors a device "that should use less" should pass its own renderer session. Meanwhile
`Renderer3D::render()` walks every configured instance slot, not just the live ones
(`libs/three_d/three_d.cpp:918-920` selects the all-slots path; the prepare loop at
`:975-977` tests every slot). So does unused capacity cost frame time? Device medians,
Miyoo Mini Plus, observed 1 GHz, 320x240, four bands, two lanes, 125 cubes single-sided
and Flat, moving camera, **one live instance**, ten passes of sixteen frames:

| `max_instances` | `render()` process CPU us | vs 125 | `render_scene()` process CPU us | vs its own 125 |
| ---: | ---: | ---: | ---: | ---: |
| 125 | 10,637.6 | — | 10,637.0 | — |
| 1,000 | 10,656.3 | +0.2% | 10,635.8 | −0.0% |
| 2,000 | 10,698.0 | +0.6% | 10,630.3 | −0.1% |
| 4,096 | 10,747.5 | +1.0% | 10,651.2 | +0.1% |

- **Unused instance slots are almost free.** 4,096 slots with one live instance costs
  +1.0% process CPU — 109.9 us spread over 3,971 unused slots, about **0.028 us per unused
  slot**, and that rate is flat from 500 to 4,096 slots. Wall time stays inside the
  run-to-run spread. Trim capacity for memory or to enforce a hard ceiling; do not trim it
  to buy frames, and do not fear raising it.
- **The entry point is not a lever either.** `render_scene()` takes an explicit list and
  skips the walk — which is the form `GameScene3D` already uses
  (`libs/game_scene/scene_3d.cpp:1593`, `:1704`). It beats `render()` by exactly the walk
  the all-slots path pays (96.3 us at 4,096 slots, nothing at 125) and both produce
  byte-identical frames. So there is no reason to restructure a scene around call style.
- **Keep the two numbers apart.** This is capacity, not draw count. Live draw count *is*
  expensive and is measured separately in
  `miyoo-mesh-submissions.json`;
  `max_instances` is not.

All ten configurations render the same checksum as the tight-capacity baseline
(`fe1af4bb65bfa755`), which is what makes these pure-overhead comparisons; that includes
the device, `qemu-arm -cpu cortex-a7` and x86-64. A harness bug surfaced while measuring
this and is worth recording: `renderer_bench`'s argument parser capped every numeric flag
at `max_cubes`, so `--capacity 1000` was rejected as a usage error instead of measured.
The parser now only guards against overflow and each flag keeps its own bound.

Samples, derived pairs and commands are in
`miyoo-instance-capacity.json`.
Renderer-only cost at a pinned clock on Miyoo hardware; not displayed FPS, not a game
frame time, not T113-S3 evidence.

### Texture size, texture presence and filtering at one gigahertz

The guides tell authors to keep textures no larger than they appear on screen and call
textured filling the largest cost in a frame. Both are true, and the sizes of the two
claims were never separated. Device medians, Miyoo Mini Plus, observed 1 GHz, 320x240,
four bands, two lanes, 125 cubes (1,500 triangles) single-sided and Flat, moving camera,
ten passes of sixteen frames, process CPU against the 32x32 checker every earlier record
uses (which reproduces its checksum `fe1af4bb65bfa755`):

| Configuration | Process CPU us | vs 32x32 | Wall us |
| --- | ---: | ---: | ---: |
| texture 8x8 | 10,625.0 | +0.1% | 5,713.0 |
| texture 16x16 | 10,612.8 | −0.0% | 5,651.0 |
| texture 32x32 | 10,616.9 | — | 5,689.6 |
| texture 64x64 | 10,681.3 | +0.6% | 5,730.9 |
| texture 128x128 | 10,835.0 | +2.1% | 5,812.3 |
| texture 256x256 | 11,385.9 | +7.2% | 6,121.9 |
| untextured | 4,424.0 | −58.3% | 2,276.2 |
| Pixel Art filter at 32x32 | 17,793.2 | +67.6% | 9,540.4 |

- **Oversizing costs little time.** 4x oversized is +0.6% process CPU, 16x is +2.1% and
  64x is +7.2% (+7.6% wall). The same 64x penalty repeats under affine mapping (+7.9%) and
  under the Pixel Art filter (+6.5%), so it is sampler cost, not one code path. Fix
  oversized art, but expect single-digit percent back at this budget.
- **Oversizing costs memory outright.** Textures are RGB565, 2 bytes per texel, charged
  against `Config3D::resource_budget_bytes` in `create_texture`: 2 KiB at 32x32, 32 KiB at
  128x128, 128 KiB at 256x256. A 4 MiB budget holds 2,048 textures at 32x32 and 32 at
  256x256. Capacity, not frame time, is where oversized art actually hurts.
- **Whether a surface is textured at all is the big dial**: −58.3% process CPU (−60.0%
  wall) by dropping the texture from this scene, −61.1% against the 256x256 texture. It is
  the largest single change measured on this fixture and it changes the look, so it is a
  trade, not a free win. The share is fixture-dependent: this cube fixture is fill-heavy,
  while the imported model at the same triangle budget texts only some primitives, which is
  why the imported-model records show smaller texturing shares. Price it on your own scene.
- **The Pixel Art filter is dearer than the earlier records suggested**: +67.6% here against
  the +26.8% (6,144 cubes, shipped shading) and +29.7% (imported model at the budget,
  single-sided + Flat) recorded previously. The filter multiplies the sampler's cost, so its
  share grows as the rest of the frame gets cheaper and as textured area grows. Treat the
  earlier figures as a floor.
- **Every texture size renders a different image** (8x8 through 256x256 all differ), so
  texture size is never a neutral sweep. Parity: 32x32 reproduces `fe1af4bb65bfa755` and
  64x64 `ea019ee0526f0cd2` byte-identically on the device, under `qemu-arm -cpu cortex-a7`
  and on x86-64; 256x256 gives `87fc03a33e5a9224` on device and x86-64.

Samples, derived pairs and commands are in
`miyoo-texture-size.json`. Renderer-only
cost at a pinned clock on Miyoo hardware; not displayed FPS, not a game frame time, not
T113-S3 evidence.

### Animating a texture's pixels at one gigahertz

The materials page tells authors that `update_texture` has "no file access and no
allocation, so it can run every frame for water, screens or scrolling signs", and the
roadmap's animated water plane depends on that. `--animate-texture` calls
`Renderer3D::update_texture` for every distinct texture the run created, inside the
measured interval, immediately before each frame — the same call `Scene3D::update_texture`
makes and the same one `GameScene3D` makes when a texture's pixels change
(`libs/game_scene/scene_3d.cpp:1587`, `:1653`). It is inside the interval on purpose: an
author's frame pays for it. The re-upload sends the same pixels, so each pair keeps its
checksum and the difference is pure cost. Device medians, Miyoo Mini Plus, observed 1 GHz,
320x240, four bands, two lanes, single-sided and Flat, moving camera, 1,500 triangles, ten
passes of sixteen frames:

| Texture re-uploaded per frame | Bytes per frame | Process CPU us | vs no upload | Wall us | vs no upload |
| ---: | ---: | ---: | ---: | ---: | ---: |
| none | 0 | 10,638.5 | — | 5,686.5 | — |
| 8x8 | 128 | 10,627.2 | −0.1% | 5,760.0 | +1.1% |
| 16x16 | 512 | 10,640.4 | +0.2% | 5,736.1 | +0.5% |
| 32x32 | 2,048 | 10,647.5 | +0.1% | 5,750.5 | +1.1% |
| 64x64 | 8,192 | 10,693.3 | −0.1% | 5,753.9 | −0.1% |
| 128x128 | 32,768 | 10,918.2 | +0.2% | 5,885.8 | −0.6% |
| 256x256 | 131,072 | 11,679.0 | **+2.4%** | 6,408.3 | **+4.9%** |

(The 32x32 row is the reference frame; the 8x8 through 256x256 rows are the same fixture at
`--texture-size`, matching `miyoo-texture-size.json` checksums exactly.)

- **The claim survives.** Re-uploading every frame costs nothing measurable up to 32 KiB a
  frame on a 10.6 ms frame: −0.1% to +0.2%.
- **The noise floor is measured, not assumed.** Ten independent passes of the *unchanged*
  32x32 configuration give per-pass medians of 10,592 to 10,767 us, standard deviation
  53 us — the harness reproduces this frame to about 0.5%. Every row at or below 32 KiB
  lands inside that band (deltas of −12 to +27 us), so they are reported as unmeasurable,
  not as savings or costs. The 128 KiB row at +269.5 us is five standard deviations out.
- **The dial is bytes per frame, not the call.** Only the 128 KiB row is resolvable:
  269.5 us per frame, i.e. **2.1 us per KiB** or **4.1 ns per texel** at 1 GHz. The
  in-cache rate is bounded above by about 1.7 us per KiB rather than measured, because the
  delta at 32 KiB sits under the floor. `update_texture` is not a memcpy: it byte-swaps
  every texel into the renderer's own buffer (`libs/three_d/three_d.cpp:662-671`), so cost
  is per texel with a source-plus-destination working set — 64 KiB combined at 128x128,
  twice the Cortex-A7 L1.
- **In practice: animate freely, but count the bytes.** The shipped pavilion asset uploads
  128 bytes a frame, the guide's water example is 512, and a 32x32 water plane is 2 KiB —
  all inside the floor. A full-motion 256x256 screen is the one to budget: 269.5 us a
  frame is 1.6% of a 16.7 ms 60 Hz interval on its own, and it is +2.4% here only because
  the frame is 11.4 ms; the same 270 us against the 6.6 ms model frame would be about +4%.
  Cost is per upload, so several animated textures add up — which is why the run reports
  `texture_uploads` and `texture_upload_bytes`.
- **Animating never changes the image.** Every pair keeps its fixture's checksum exactly
  (`727318518ff5d7ee`, `4b814dfc6c5db4c1`, `fe1af4bb65bfa755`, `ea019ee0526f0cd2`,
  `7bb0db4d8c1579bf`, `87fc03a33e5a9224`, `a81ecf3d323620aa`), and those six procedural
  ones are identical to the sizes recorded in `miyoo-texture-size.json`, so an animated
  texture perturbs nothing.

Samples, derived pairs and commands are in
`miyoo-texture-uploads.json`.
Renderer-only cost at a pinned clock on Miyoo hardware; not displayed FPS, not a game
frame time, not T113-S3 evidence. It also excludes generating the new pixels, pricing only
the hand-off to the renderer.

### What the reprojection prerequisite costs at one gigahertz

The reprojection page prices memory and the warp's 5 to 6 ms of main-thread time, and its
API doc says enabling depth capture means "each render then also copies every band's depth
(2 bytes per pixel)" — but the per-render charge was never in the Costs list, and it is a
cost every reprojection mode pays whether or not a warp ever happens. `--depth-capture`
calls `Renderer3D::set_depth_capture(true)` once, before the timed loop, exactly what a
scene does when it first leaves `Off`; the copy itself then falls inside the measured
interval. It is a masked pass over each band's z-buffer
(`libs/three_d/three_d.cpp:483-488`), so it scales with render area and not with scene
complexity. Device medians, Miyoo Mini Plus, observed 1 GHz, four bands, two lanes,
single-sided and Flat, moving camera, ten passes of sixteen frames:

| Fixture (capture off → on) | Process CPU us | vs capture off | Wall us | vs capture off | Bytes copied per render |
| --- | ---: | ---: | ---: | ---: | ---: |
| 320x240, no band, 1,500 triangles | 10,615.1 → 10,981.8 | **+3.5%** | 5,701.6 → 5,915.6 | **+3.8%** | 0 → 153,600 |
| 320x240, no band, model, 1,480 triangles | 6,614.8 → 6,966.0 | **+5.3%** | 3,473.6 → 3,658.0 | **+5.3%** | 0 → 153,600 |
| 352x264, guard band 16, 1,500 triangles | 12,044.9 → 12,442.9 | **+3.3%** | 6,425.0 → 6,732.2 | **+4.8%** | 0 → 185,856 |
| 384x288, guard band 32, 1,500 triangles | 13,611.4 → 14,031.2 | **+3.1%** | 7,269.4 → 7,537.7 | **+3.7%** | 0 → 221,184 |

- **The prerequisite is real: 350 to 420 microseconds a render at 1 GHz**, charged before
  the warp does anything. +3.5% CPU on a 10.6 ms frame, +5.3% on a cheap 6.6 ms frame.
- **It is per render pixel, not per scene:** 4.77 ns/pixel (320x240 cubes), 4.57 (320x240
  model), 4.28 (352x264), 3.80 (384x288). Same ~400 us, so the share shrinks as the frame
  gets expensive — +5.3% of a 6.6 ms frame, +3.1% of a 13.6 ms one.
- **The guard band and the capture compound, and reprojection needs both.** The band is
  already +13.2% CPU on cubes ("Guard band render cost" above); capture adds +3.3% on top,
  so a reprojection-ready 352x264 frame pays about **+17% before the warp's own 5 to 6 ms
  or any of its saving**. The disciplined "3.15 ms" frame is about 3.4 ms with capture on
  and about 3.8 ms with the recommended band and capture both on.
- **Mechanism:** ~4.3 ns per pixel is roughly four cycles per texel on a Cortex-A7, which
  reads as cache-bandwidth-bound — source plus destination are 300 KiB at 320x240 and
  432 KiB at 384x288, far beyond the 32 KiB L1 — and when this was measured
  the copy also stripped a shadow-receiver flag. Shadows no longer write depth, so it is now a plain memcpy.
- **It never changes the image.** All four fixtures keep their exact reference checksums
  with capture on (`fe1af4bb65bfa755`, `a81ecf3d323620aa`, `78cd61331c79ce31`,
  `fa89637517e48451`), because the copy reads the z-buffer after each band is drawn. So
  this is a pure cost to budget, never a visual trade.
- **Noise:** ten-pass sigma is recorded per row (`pass_sigma_us`, 30 to 158 us); the
  +350 to +420 us signal is 4 to 10 sigma. The model's base row is the loosest at 158 us
  (2.4%), which is why its CPU and wall agreeing at +5.3% is the meaningful check.

Samples, derived pairs and commands are in
`miyoo-depth-capture.json`. This prices
the renderer half only: warp, hole fill and overlays are separate main-thread time, and
the quality gate can still force a fresh render. Renderer-only cost at a pinned clock on
Miyoo hardware; not displayed FPS, not a game frame time, not T113-S3 evidence.

### Guard band render cost at one gigahertz

Reprojection needs a guard band, which had never been priced. `BLIT3D_GUARD_BAND=N`
renders a frame `N` columns wider on each side and `3N/4` rows taller than the screen, at
the same pixel scale, so a warp has real pixels at the leading edge: for a 320x240 screen,
16 columns renders 352x264 (+21.0% pixels) and 32 columns renders 384x288 (+44.0%).
`Scene3D::render` crops the centre back to the screen, so the visible view is unchanged.

Device medians, Miyoo Mini Plus, observed 1 GHz, 320x240 screen, four bands, two lanes,
moving camera, ten passes of sixteen frames, back-face culling and Flat already applied,
process CPU:

| Fixture | 320x240 (band 0) | 352x264 (band 16) | 384x288 (band 32) |
| --- | ---: | ---: | ---: |
| Imported model, 1,480 triangles | 6,630.0 | 7,377.5 (+11.3%) | 8,039.2 (+21.3%) |
| Procedural cubes, 1,500 triangles | 10,619.9 | 12,018.4 (+13.2%) | 13,575.8 (+27.8%) |

- The band is charged on every rendered frame whether or not a warp ever runs, so switching
  reprojection on for a project that was built without one pays +11.3% (16 columns) before
  the warp's own 5-6 ms of main-thread time. Reprojection still won its measurements -
  about 28-47 frames per second native against 60 presented - which is why it shipped, but
  it is not a free lever at this budget.
- Cost is sublinear in the extra pixels (+21.0% pixels for +11.3% CPU on the model) because
  the geometry work does not grow with the frame. The cube fixture is closer to linear
  (+13.2%), so a fill-heavy scene pays more for a band than a geometry-heavy one.
- Widening a band you already have costs less than adding one: 16 to 32 is a further
  +9.0% on the model (wall +12.0%). That makes the documented `edge_px` remedy - raise the
  band when the camera outruns it - a proportionate fix rather than a last resort.
- Parity: all four guard-banded configurations are byte-identical between the device,
  `qemu-arm -cpu cortex-a7` on the same binary, and an x86-64 build configured to the same
  size, bands and lanes: `78cd61331c79ce31` and `662fa3c896e5dfda` at 352x264,
  `fa89637517e48451` and `914c777d852e08e4` at 384x288. The 320x240 baselines reproduce the checksums already recorded in
  the NDS budget record (`a81ecf3d323620aa`, `fe1af4bb65bfa755`), so these deltas are
  same-session and cross-checked against an earlier run.

Samples, derived pairs, configure and run commands are in
`miyoo-guard-band.json`. Renderer-only
capacity at a pinned clock on Miyoo hardware; not displayed FPS, not a game frame time,
not T113-S3 evidence.

### What skinning a mesh costs at one gigahertz

`Renderer3D::create_dynamic_mesh`/`update_dynamic_mesh` let one mesh handle change shape in
place, which is the only way skeletal animation can be drawn on the pinned Pip3D revision, and
`Animator3D` is what calls it in a scene. The rows below price the vertex path on its own, with
nothing else in the frame: they are the per-skinned-vertex cost the scene pays, not a whole
character's cost, which also includes the bone palette and the usual instance draw.
`blit_skin_bench` (procedural quad strip, `--vertices 128..3072`, 8-bone palette, scalar
2-bone linear blend) takes three arms: `--blend 0` rewrite only, `--blend 2` blend only,
`--blend 1` both, which is the shape a skinned character frame pays for. Device medians,
Miyoo Mini Plus, observed 1 GHz, 320x240, four bands, five passes of eight frames, nothing
rendered (the CPU-only arms price the work; the drawn arms only prove the pixels):

| Skinned vertices | Blend only | Rewrite only | Blend + rewrite |
| ---: | ---: | ---: | ---: |
| 128 | 33.5 us | 55.8 us | 90.5 us |
| 512 | 131.0 | 217.7 | 359.3 |
| 1,024 | 263.2 | 435.6 | 720.3 |
| 2,048 | 533.0 | 882.0 | 1,481.3 |
| 3,072 | 829.2 | 1,335.9 | 2,334.2 |

Marginal cost between 512 and 3,072 vertices, which is the number to size a character
against: **273 ns per vertex to blend, 437 ns to requantise, 772 ns for both.** A 1 ms
skinning budget is therefore **about 1,300 skinned vertices per frame**, and a 16.7 ms frame
has room for more than one skinned actor only if the budget is deliberately spent.

- **The maths is not the expensive part.** The blend (two matrix-vector multiplies per
  position, two per normal, plus the weighted sum) is a third of the total. The rewrite, which
  quantises to int16, re-packs octahedral normals with a real `1.0f/l1` divide per chunk
  occurrence of a vertex, and rewrites the delta streams in place, is two thirds.
- **A lazy bounds recompute was 14.3% of the rewrite.** The rewrite calls
  `autoScale(extent*2)`, which clears Pip3D's `kFlagBoundsValid`; the next `getLocalExtents()`
  therefore re-decodes the *quantised* stream twice (`Mesh::calculateBoundingSphere`). The
  rewrite now finishes the bounds from the axis-aligned box its own vertex pass measured.
  That is the only difference between these rows and the ones recorded in the same file's
  history: the update-only arm fell 505.8 -> 435.6 us at 1,024 vertices and
  1,556.3 -> 1,335.9 us at 3,072, while the blend-only arm, which touches nothing the change
  affects, moved -0.5% to +0.5%.
- **The pixels do not move.** Two drawn-pixel arms (`--render`, 512 and 2,048 vertices) are
  byte-identical between the two builds: `ce37b6e10d9217a5` at 512, `f3decec9a8d350a1` at
  2,048. The bounds change is a timing change, nothing else.
- **Chunk culling survives, cone culling does not.** The rewrite refreshes each chunk's
  min/max box every frame, so a deformed mesh is still frustum-culled per chunk. Its
  `coneSin` stays 0, so the vendor's back-facing cone cull never fires for a skinned mesh;
  it is derived from a fixed surface set and would be wrong for a deforming one.
- **Bone count barely shows.** All arms use eight bones and only two pull each vertex, which
  is the shipped format's limit. The blend cost is dominated by the two matrix multiplies,
  not by the palette, so a 32-bone character costs the same as an 8-bone one.

Samples, derived pairs and the exact device commands are in
`miyoo-skinning.json`. The CPU-only rows carry
checksum `not-drawn` on purpose: those arms never call `render()`, and a hash of a surface
nothing was drawn into is not a pixel identity proof. Renderer-only CPU work at a pinned
clock on Miyoo hardware; not displayed FPS, not a game frame time, not T113-S3 evidence.

### What the 3D gameplay layer costs at one gigahertz

`libs/world/` answers the questions a 3D character, trigger and camera ask - measure a collider,
sweep it, ask what is inside a volume, ask what is between two points. All of it is header-only maths
the scene calls through `Scene3D`, so the cost is the scene's per-step cost, and it is measured with
`blit_spatial_query_bench` (`libs/world/tests/`, `EXCLUDE_FROM_ALL`, no renderer, no display, no
asset): a procedural grid of colliders, one floor and wall-length boxes at 5 m spacing with a sphere
and a capsule every sixteenth collider, plus 2x2x2 trigger volumes spaced along the diagonal.

Per 10 ms fixed step, at 1 GHz, one character moved and one camera pulled in:

Per-step totals and each pass's own median, five passes per configuration, the middle pass reported:

| Colliders | Triggers | Moving | Bounds reject | Step total | Refresh | Trigger pass | Hitscan | Ground probe | Character move | Camera pull-in |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 0 | 1 | yes | 11.0 us | 3.2 | 0.3 | 0.8 | 1.3 | 1.8 | 0.8 |
| 64 | 8 | 4 | yes | 127.9 us | 20.3 | 54.7 | 29.7 | 2.7 | 13.7 | 2.2 |
| 64 | 8 | 4 | **no** | 307.9 us | 20.3 | 54.8 | 26.3 | 20.2 | **157.3** | 20.2 |
| 64 | 8 | **64** | yes | 292.5 us | **181.7** | 51.8 | 27.5 | 2.7 | 13.7 | 2.2 |
| 256 | 8 | 4 | yes | 350.0 us | 50.5 | 94.7 | 118.2 | 5.3 | 44.3 | 5.0 |
| 256 | 32 | 4 | yes | 634.5 us | 50.3 | **374.3** | 117.3 | 5.3 | 44.3 | 5.0 |
| 256 | 8 | 4 | **no** | 1068.3 us | 49.8 | 94.7 | 104.5 | 77.8 | **635.0** | 79.2 |

- **A played step is cheap.** 127.9 us is 1.3% of a 10 ms step; the same level at 256 colliders is
  350.0 us (3.5%). The pass that scales worst is the trigger sweep, at about 11.7 us per added volume
  per step at 256 colliders, so 8 -> 32 volumes costs +284.5 us. Trigger count, not collider count, is
  what a large level runs out of first.
- **The two guards hold that up, and both are priced rather than assumed.** The collider table stamps
  every volume with the world pose it was measured from, and a refresh only re-measures the slots whose
  pose actually changed: a 64-collider level with four things moving refreshes in 20.3 us, and measuring
  all 64 costs 181.7 us, so a level with one moving platform pays nine times less than one re-measured
  whole. Separately, every query and the overlap pass first reject against a plain six-float bounds
  array, without touching the measured volume (a hundred-odd bytes of axes, extents and shape identity -
  far more than a Cortex-A7's 32 KB L1 holds for a couple hundred colliders). Asking the same queries
  without that reject takes the step from 127.9 to 307.9 us at 64 colliders and from 350.0 to 1068.3 us
  at 256, because one `move_and_slide` asks a dozen swept-sphere questions and each would otherwise walk
  every collider: the move alone goes 13.7 -> 157.3 us and 44.3 -> 635.0 us (14.3x).
- **A long hitscan is the one query the reject cannot rescue.** 29.7 us at 64 colliders against 118.2 us
  at 256: a 200 m ray genuinely reaches most of the level either way, and turning the reject off does not
  make it worse (118.2 -> 104.5 us). A level that wants long shots keeps its collider count down, or
  splits rooms with `Zone3D`/`Portal3D` - the same advice the visibility records give for draws.
- **The refresh has a floor.** It walks every slot to compare a stamp, so it costs roughly a fifth to a
  third of a microsecond per collider per step even when nothing moves (3.2 us at 1 collider, 20.3 us at
  64, 50.5 us at 256). That is why the scene refreshes once per update rather than per query, and why
  `stats().colliders` is the number to watch.
- **Authoring still matters.** A swept sphere is a ray against the collider grown by the query radius:
  exact for spheres and capsules, and a box's grown boundary is a box. Cylinders and convex hulls are
  queried as their world-aligned bounds, the way the solver already treats a sheared box and a hull, so
  a wall authored from a hull gets the bounds answer rather than its own face. Levels should author
  walls as boxes.

Samples, derived pairs and the exact cross-compile, clock-pinning and run commands are in
`miyoo-spatial-query.json`. Every row carries
checksum `not-drawn`: nothing is rendered, so the identity claimed is numerical, not pixel. CPU work
only at a pinned clock on Miyoo hardware, from the same ARMv7/NEON code the scene compiles for T113;
not displayed FPS, not a full game frame time, not physical T113-S3 evidence.

### Refreshing a scene at one gigahertz

Every step and every draw first brings the scene up to date with its components. This used to rebuild the world pose of every object as soon as one of them moved. Now only what moved is rebuilt, with everything below it. About 200 objects, median of 400 refreshes, middle of three runs, both versions with the same poses:

| What moves | Every pose | Only what moved |
|---|---:|---:|
| Nothing | 0.28 ms | 0.12 ms |
| 1 object | 0.71 ms | 0.13 ms |
| 10 objects | 0.72 ms | 0.14 ms |
| A parent with 50 children | 0.72 ms | 0.22 ms |
| Every object | 0.78 ms | 0.55 ms |
| One step with 10 `Motion3D` | 1.01 ms | 0.15 ms |

Together with the other changes of that version, three private games became 3% to 9% faster in `Off` mode and 0% to 3% in `Overlap`, which the display's refresh rate limits in one of them.

### Draw order, coarse occlusion and screen passes at one gigahertz

Measured on a Miyoo Mini Plus (Cortex-A7, two render lanes, four bands, 320x240) with the CPU fixed at 1 GHz. Scene times are wall milliseconds per `render()` of the procedural bench scenes, before (`f02f4eb5`) and after all three renderer changes below. Repeated runs differ by about 3%.

| Scene | Before ms | After ms |
|---|---:|---:|
| 64 open cubes | 1.89 | 1.69 |
| 125 flat cubes | 3.23 | 3.13 |
| 512 dense cubes | 11.68 | 9.46 |
| 512 cubes, one mesh | 10.18 | 8.50 |
| 512 cubes behind a wall | 10.74 | 2.04 |
| 8 rooms, open | 7.88 | 6.74 |
| 8 rooms, sealed | 7.60 | 3.95 |
| 4 point lights | 5.94 | 5.20 |
| 64 affine cubes | 1.91 | 1.67 |
| 125 untextured cubes | 4.33 | 4.00 |
| 125 unlit cubes | 2.87 | 2.71 |

- **Order.** Opaque instances, and the chunks inside a mesh, draw nearest first. The depth test already makes the result independent of order except where two surfaces have equal depth.
- **Order around the camera.** A bounding sphere that reaches the camera has no useful distance: the room you stand in and a 200 m sky came before the door in front of you, and most of their pixels were painted over. Such instances now count as equally near, and the smaller one draws first. At 1 GHz with reprojection off, a private first-person level went from 51.3 to 53.5 frames per second on a full turn, and from 36.5 to 46.7 facing a door that fills the view. A private plaza went from 58.4 to 59.4. A private tile-map route did not change (50.0 and 49.9).
- **Coarse depth.** `detail/occlusion.hpp` keeps the farthest depth of each 16x8 cell of a band and rescans a cell only when a query needs it. `Occlusion498ceee4.cmake` rejects whole chunks by their exact box. It tests single triangles only in chunks that cover at least 64x48 pixels of the band, because testing every triangle cost 7-10% on small open objects. A brute-force test checks that nothing visible is rejected.
- **Compiler.** 32-bit ARM builds of the renderer use `-fno-tree-vectorize`. GCC's automatic vectorization moved values between the NEON and integer registers inside short pixel loops; the hand-written NEON paths are unaffected. This alone gave 4.5-20% in every scene, with the same images.

- **Float comparisons in NEON code.** GCC turns `vcltq_f32` and its relatives into four scalar comparisons each unless fast-math is on. The perspective kernel had five of them per four pixels. It now compares the float bits as integers, which orders magnitudes the same way. Images did not change. CPU time fell 2-3% in the cube scenes, and by 11% in a private level made of large walls (two lanes together, 22.7 to 20.2 ms). Do not add float comparison intrinsics to pixel loops.

- **Rows of constant depth.** Floors seen by a level camera and walls that face it squarely step their texture coordinates linearly. The four addresses are now computed in integer registers, because every texel load waited for them to come back from NEON, and repeated textures wrap without `fmodf`, `floorf` and `truncf`. Polling also compares components a word at a time instead of calling `memcmp`, which is bytewise in small C libraries. Images did not change. Together, over three runs each with reprojection off and no frame cap, presentations per second rose from 42.3 to 44.5 in a private plaza, 35.3 to 36.9 on a private tile-map route, and 45.8 to 46.4 in the private first-person level.

Of 39 fixed comparison frames, 33 were byte-identical. Six frames of closed, double-sided cubes differed by 4-27 pixels. Equal depths at shared edges are the likely cause; this was not proven.

Two full-screen passes outside the mesh renderer were also rewritten with identical output:

| 320x240 pass | Before ms | After ms |
|---|---:|---:|
| RGBA image onto the screen, 92% empty | 2.02 | 0.60 |
| RGBA image, opaque | 2.73 | 1.64 |
| RGBA image, blended | 5.01 | 1.67 |
| Bloom | 3.54 | 1.21 |
| Bloom and grading | 3.56 | 1.44 |
| Bloom and vignette | 5.09 | 1.74 |
| Grading | 1.51 | 0.65 |
| Vignette | 3.06 | 0.96 |

The image path covers unmasked RGBA rows drawn left to right at full surface alpha; other formats keep the general loop. Bloom keeps the scalar loop when exposure plus glow could exceed 255. The comparison covered every alpha value for images, and 4,320 combinations of size, exposure, tint, threshold, intensity and vignette for the effects.

**Rejected:**

- Sorting triangles into bands once per frame needed either a second copy of the face loop, up to 26% slower (probably instruction-cache misses), or one shared copy, within 2% of not having it.
- Masked NEON writes for partly visible groups of four pixels: from 1.4% faster to 7.3% slower, and slower in most scenes.
- A separate kernel for surfaces at exactly full light: 0.2% on a fully unlit scene. A single branch in the shared kernel also changed nothing in the private level (10.64 against 10.65 ms) and cost up to 2.5% CPU time elsewhere.
- Evaluating four texture addresses for span tails and partly hidden groups: no change in the private level, 1-4% slower in cube scenes.
- Eight pixels per step: 3% faster in the private level, 2-7% slower in several cube scenes.
- 8-bit textures with precomputed lit palettes: about 0.2 ms less per full screen of pixels in a separate loop, for a new asset format, one light colour and 16 KB of tables per texture.
- A precomputed visibility set: an object hidden behind a wall costs about 3.5 microseconds, so hiding 100 more saves about 0.35 ms.
- Prefetching the next object while polling components: within noise. Grouping each object's component flags together did make a poll 7-14% cheaper and was kept.

### Ground shadows: fewer faces, one mask

Profiles of three games showed many small shadow triangles whose setup cost more than their pixels. The shadow path was rebuilt around that.

**Half the faces.** When a mesh is created, `detail/shadow_geometry.hpp` welds its vertices by position and groups connected faces into parts. Seen along the light, each face winds one way or the other. The number of faces winding one way, minus the number winding the other way, is fixed at every ground point by the part's open edges alone:

- A closed part has no open edges, so the two counts are equal everywhere, and the faces of either winding cast the whole shadow.
- An open part gets a fan of triangles over each loop of open edges. If all of those triangles wind the same way on the screen, the faces of that winding cast the whole shadow. A box without a bottom passes.
- Otherwise every face is drawn. That covers loops that disagree, triangles too thin to have a certain winding, and parts that cross the ground, the near plane or the edge-coordinate range. Parts with as many open-edge triangles as faces skip the test.

Inconsistent winding, edges shared by three faces and mirrored transforms need no special case. Skinning can pull welded vertices apart. Each pose compares the vertices that were welded, and a pose that separates any of them draws the whole unwelded mesh.

The argument needs neighbouring triangles to meet exactly. An edge is therefore the same integer function of its two vertices in every triangle and band. Do not clip triangles to the band or the screen: a clipped edge is a different function, and gaps appear that the other half of the faces used to hide.

Share of shadow triangles removed on real assets, for triangles that cover at least one pixel, over 40 camera positions:

| Scene | Faces of all casters | Faces in parts that can be halved | Triangles removed |
|---|---:|---:|---:|
| Private tile-map route | 17,978 | 98.9% | 50.0% |
| Private tile-map town | 17,978 | 98.9% | 45.1% |
| Private plaza characters, bind pose | 382 | 79.1% | 18.0% |

Buildings split into one mesh per material are loose walls and keep every face. Exporting a model as one closed mesh makes its shadow cheaper.

**One mask.** Triangles only set bits. Each covered pixel is then depth-tested and blended once, however many triangles and casters overlap there.

**One depth plane.** All shadows lie in one plane, and its depth is linear on the screen. One plane per frame replaces a depth gradient per triangle.

**Less setup.** A caster whose shadow is outside the view is rejected by its bounds. Triangles that contain no pixel centre are dropped before the bands. Vertices are checked against the clip limits once, so triangles need no finiteness tests.

Images were compared with the previous path on ARM: 120 frames of the scenes above, 255,525 shadow pixels. Three pixels differ: two more are shaded and one fewer. The pixels differ for two reasons: a pixel centre within a few thousandths of a pixel of a shadow's edge, and a surface whose depth is right at the receiver tolerance. Frames without shadows were identical.

`Blit3D.GroundShadow` compares half the faces with all faces, requires identical coverage, and checks both against a double-precision reference.

### Round shadows

`detail/round_shadow.hpp` draws soft discs for `set_round_shadows()`. A position on the disc divided by view depth is linear on the screen, and so is stored depth, so the three planes come from one 3x3 inverse per shadow and frame. A row solves one quadratic for the columns inside the disc, and each pixel there needs one reciprocal, the receiver test of the mask above and one blend. NEON handles eight pixels at a time. Part of a disc behind the camera skips the quadratic and relies on the pixel test.

Cost of 16 shadows on a Miyoo Mini Plus at 1 GHz with two render lanes, as the difference between each pair of commands below:

| Scene | Wall time | CPU time |
| --- | ---: | ---: |
| Radius 1, `--cubes 64` | +0.40 ms | +0.68 ms |
| Radius 10 over a close wall, `--occluder 6` | +2.02 ms | +3.69 ms |

```sh
blit_renderer_bench --cubes 64 --frames 60
blit_renderer_bench --cubes 64 --frames 60 --round-shadows 16
# No pixel of these is rejected by depth. The plate alone is the base.
blit_renderer_bench --cubes 64 --frames 60 --occluder 6
blit_renderer_bench --cubes 64 --frames 60 --occluder 6 --round-shadows 16 --round-shadow-radius 10
```

These times are for drawing only. They do not include the scene's ground search: one ray per visible `RoundShadow3D` in each drawn frame.

### Fades and the upper-body layer

`SkeletonPlayer3D` blends bones, never vertices, so the cost per skinned vertex does not change. A fade samples two clips and blends each bone once more; the upper body does the same for its own bones. `blit_skin_bench --player 8 --player-mode plain|fade|upper|both` times only this work for eight characters of 24 bones. Medians on a Miyoo Mini Plus at 1 GHz:

| Mode | Eight characters |
| --- | ---: |
| `plain` | 0.60 ms |
| `fade` | 0.90 ms |
| `upper` | 0.72 ms |
| `both` | 1.06 ms |

So a fade adds about 0.04 ms per character, and an upper body about 0.015 ms.

### Small-triangle setup

Program-counter samples from two private games put about 10% and 25% of all samples in work done before a triangle's first pixel. `TriangleSetup498ceee4.cmake` removes the parts that were waste, with identical images:

- **Edges.** Both edges of a row go through one NEON register and one transfer (`raster_detail::RowEdges`). The scalar form needed seven VFP comparisons per row.
- **Corners in memory.** The rasterizer takes three corner structs and sorts pointers to them. Captured by reference, its 24 floats each cost a pointer load on every use.
- **Row constants.** The span body is expanded inside the row loop, so a row does not reload its constants or spill floats around a call. There is one call site per specialization; keep it that way, or the code doubles.
- **Repeated textures.** Coordinates of rows with constant depth convert to fixed point directly. Wrapping is left to the texel mask, which was already applied.
- **Rejection.** A chunk's screen box decides which tests its triangles need: nothing for a chunk inside one band and the screen, the near plane only for a chunk close to it. The remaining tests compare float bits as integers and run before the facing test. This differs from the rejected reorder above, which paid the full projected test on every triangle.
- **Rejected: a table of shared corners.** Keeping each chunk's prepared corners (light, texture coordinates, eye distance) cut mesh instructions by a third in one generated scene. On the device at 1 GHz it changed three private games by -1.4%, -0.6% and +0.3%, so it was removed.

A 384-frame procedural set (flat, smooth and unlit light, both mappings, both filters, cutouts, vertex colours, a point light, near clipping and triangles from subpixel to full screen) and the renderer benchmark scenes were byte-identical on ARM, with one and two lanes.

### Billboard spans: eight pixels at a time

A private first-person level whose scorch decals overlap and fill the screen dropped from 59.7 to about 30 frames per second at worst. Every pixel of every decal layer paid for a division, two `floor` calls, several range checks and its depth, even when it was hidden or its texel was clear, and a visible one for six more integer divisions. `detail/billboard_span.hpp` now draws these spans, with identical pixels and depth:

- **Early exits.** A group of eight is tested for depth first, then for alpha. Hidden and clear groups stop there. After a hidden group, the next ones are first compared with the span's nearest depth, which needs no arithmetic. Hidden groups also skip their perspective steps until a visible one needs them.
- **Checks at the ends.** A span adds its steps one pixel at a time, so its values move one way only, and the two ends bound everything between them. One test for the whole triangle usually covers all of its spans.
- **Exact running sums.** Those repeated additions round each time, and the texel depends on the result. While a sum keeps its sign and exponent, every addition rounds to the same multiple of the float spacing, so the bits of the sums are evenly spaced integers and eight come from one integer addition. Groups that cross an exponent add one pixel at a time.
- **Exact division.** Two fused multiply-add steps after the NEON estimate give the same 1/q as a division for every mantissa except one with all bits set, which takes the one-at-a-time path. The estimate the mesh spans use is not exact and would change texels. A span that sees one distance divides once.
- **Integer division.** Dividing by 31, 63 and 255 uses shifts that are exact over the whole range of products.

Microseconds per 320x240 frame on a Miyoo Mini Plus at 1 GHz, one core, medians of 60 frames from `blit_billboard_bench`, and instructions per frame counted in qemu. Checksums match in every pair:

| Case | Before | After | Instructions before | After |
|---|---:|---:|---:|---:|
| Six overlapping full-screen decals at an angle | 111,011 | 30,994 | 83.7 M | 16.8 M |
| One full-screen sprite facing the camera | 17,949 | 2,716 | 13.7 M | 1.83 M |
| 40 small cutout sprites | 6,844 | 2,567 | 5.03 M | 1.75 M |
| Six decals hidden behind a wall | 94,544 | 4,810 | 68.5 M | 3.25 M |
| Six angled decals, `PixelArt` | 165,231 | 146,719 | | |
| One facing sprite, `PixelArt` | 27,280 | 22,552 | | |
| 40 small cutouts, `PixelArt` | 14,332 | 13,405 | | |
| Six hidden decals, `PixelArt` | 149,656 | 5,316 | | |

`PixelArt` gains from the early exits, but visible pixels still go through the scalar sampler.

In the level itself, walking and shooting with a cap of 60, three runs each: 51.0 to 58.8 frames per second with reprojection off and 51.1 to 59.4 with `Overlap`. Billboard CPU time fell from 9.41 to 3.22 ms a frame, without audio underruns.

**Rejected:** four versions with cheaper divisions that fall back to exact ones near texel edges, one in the same loop and three as short loops over strips of 64 or 128 pixels. Angled decals took 31.0-31.4 ms before and 31.4-32.5 ms with them. Small cutouts became 5-13% slower. Hidden decals gained up to 14% in the strip versions, which did not justify the extra code.

`Blit3D.BillboardSpans` compares random spans and triangles with a plain loop. To repeat the table, configure `tools/three-d-checks` with `-DBLIT3D_WIDTH=320 -DBLIT3D_HEIGHT=240 -DBLIT3D_BANDS=4`, build `blit_billboard_bench` and run it on the device.

### Mipmaps

`TextureLevels498ceee4.cmake` and `BlitTextureLevels.hpp` let a mesh sample smaller copies of its texture. `Config3D::mipmaps` builds them and is off by default, because choosing a copy costs time for every textured triangle. Upstream's own `mipData` path is not used.

**Choosing a level.** A triangle under 64 pixels takes one level from its texture area over its screen area. On a larger one, texels per pixel equal a constant of the triangle divided by the cube of the depth value, so depth alone decides, without a divide or a UV derivative. Float bits serve as the logarithm. Affine triangles always have one level.

**Triangles that span levels** are drawn once per level by the same code, each row cut to that level's pixels. Neighbouring levels compute their shared limit alike, so parts neither overlap nor leave a gap. The limit moves by up to a quarter of a level between rows, which hides the change.

**Building levels.** Each level averages the one before it in squared values, because light adds up and pixel values do not. Opaque rows use NEON and equal the scalar form exactly: about 6 ARM instructions per texel, and 63 to 67 for cutouts. Cutouts keep the original's solid share. Levels end at a side of one texel, or eight for cutouts.

**Budget.** Levels only use spare budget and are dropped, largest first, when a new resource needs it. Content that fits without them still loads.

`Blit3D.Mipmaps` renders a gravel and brick corridor against a reference with 64 samples per pixel. *Error* is the distance from the reference, *crawl* how much it changes per frame at one point of the surface, both RMS of 255, on the walking path:

| Region | Error, off to on | Crawl, off to on |
|---|---:|---:|
| Ground nearer than 3 m | 13.5 to 13.4 | 16.1 to 17.1 |
| Ground from 3 to 10 m | 21.1 to 11.9 | 29.7 to 13.9 |
| Ground beyond 10 m | 28.3 to 7.0 | 34.5 to 6.4 |
| Walls | 18.7 to 12.3 | 18.9 to 11.2 |

Modelled cost in six generated scenes, which are mostly minified and so a harsh case. These are counts, not times:

- **Off:** the whole frame executes 0.2% to 0.7% more ARM instructions than before the overlay, and every pixel is the same.
- **On:** the textured rasterizer executes 5% to 15% more instructions. With twelve 256x256 textures in view, misses of a 128 KB second-level cache fall by about 70%; in the other scenes they change by 6% or less.

Known flaw: thin lines of strong contrast, such as mortar, fade where the level changes, and the place shows on a long wall.

Rejected:

- **A second expansion of every span for triangles that change level inside.** It executed about as many instructions as before mipmaps, but hot code grew from 41 to 55 KB and from 23 to 31 KB in two generated scenes. Three private games ran 2.4% slower, 0.8% faster and 1.0% slower with mipmaps off, where single runs vary by 1% to 2%. MSVC also compiled the second expansion wrongly.
- **Reading the scaled planes through a pointer.** More instructions than copying them to locals.
- **Averaging the original for every level.** At most one channel step better for opaque textures, and ten times the work.
- **Stronger row dithering.** It hides the change better, but near ground crawls more.

On the handheld at 1 GHz, reprojection off, six runs each in one session:

| Game | Before | Mipmaps off | Mipmaps on |
|---|---:|---:|---:|
| First-person level, turning | 47.8 | 48.0 | 47.2 |
| Plaza | 54.0 | 54.4 | 52.0 |
| Tile-map route | 48.9 | 48.9 | 47.4 |

Off is within run-to-run variation. On costs 1 to 4%, so a game should turn it on only for fine textures seen far away.

### Shiny metal: one picture, looked up at the corners

Each corner mirrors the view direction about its normal, finds that direction in a 128x64 picture of the surroundings, and the triangle is textured with the picture. The corner already has its world position, normal and light, so the extra work is one square root and one division per corner.

Four ways were considered. The first two were rejected on paper, the last two were compared with the calculation below:

| Way | Result |
|---|---|
| Along every row in a cube map, as later upstream versions do for large triangles | Nearly exact, but it needs a span loop of its own, which also splits where two faces of the cube meet |
| A picture fixed to the view ("matcap") | Simple, but the reflection turns with the camera, so looking around looks wrong |
| Two round pictures, seen from above and from below | Triangles at the horizon bend it and switch pictures there |
| One unrolled panorama (**kept**) | Level lines stay level between corners, and the two edges of the picture meet without a seam |

Average angle between the looked-up and the exact direction on a ball four radii away, with corners as the only exact points. "Horizon" is the height error within 20 degrees of the horizon, where the picture has its strongest edge, and "jump" the largest difference between two triangles at the middle of their shared edge:

| Ball | Panorama: average, horizon, jump | Two round pictures: average, horizon, jump |
|---|---:|---:|
| 8 x 6 | 11.8, 3.0, 100 | 13.9, 19.1, 75 |
| 12 x 8 | 7.4, 1.8, 0 | 6.7, 9.7, 38 |
| 16 x 12 | 4.0, 0.9, 0 | 3.8, 5.6, 22 |
| 24 x 16 | 2.1, 0.4, 0 | 1.8, 2.7, 10 |

The panorama's own weak places are straight up and down, where all its columns meet. The pictures fade to one colour there, which hides the jump of very coarse meshes.

- **Columns without an angle.** The column comes from `x / (|x| + |z|)` instead of an arctangent, and the picture is stored to match.
- **Mapping.** A triangle whose corners differ by less than 5% in eye distance uses affine spans. Others use exact perspective.
- **Large flat faces.** On a wall close to the camera the corners mirror directions far apart, and straight steps between their places leave the true path. Mirror directions on a flat face are linear in the surface point, so a triangle larger than 40 pixels and wider than about 25 degrees finds its place again every 16 pixels.
- **Own colour and texture.** At strength 1 an untextured surface is one ordinary textured triangle. Otherwise `LayerPass` keeps a copy of the depth under the triangle, the ordinary rasterizer draws the first part, and the pass adds the second part wherever the depth changed. That works the same for cutouts, `PixelArt`, mipmaps and both mappings. The copy has room for one band per lane and is allocated with the first picture.
- **The ordinary code does not know about reflections.** The first version made the second part a template argument of the textured triangle and asked for a reflection inside the loop over a mesh's chunks. That doubled every textured variant, added about 136 KB to the 32blit example, and GCC laid out the ordinary loops differently. Now the rasterizer and that loop are the ones without reflections, and compile to the same instructions as before. Mirroring meshes have a small copy of the loop, chosen once per instance in `drawBandInstances`. The drawing code for them lives in a section of its own, `.text_reflection`, behind the other code.
- **Skinned and scaled meshes** need nothing special: the normals of the pose are already there.

`Blit3D.Reflection` compares every pixel of a turning, unevenly scaled ball and of walls with the exact mirror direction. Ten scenes of `blit_renderer_bench` without reflections gave the checksums of the build before this change.

Measured on a Miyoo Mini Plus at 1 GHz with two lanes, `blit_reflection_bench 120 3`. Frame time in ms, median of three passes:

| Shape | Colour, smooth light | Texture, smooth light | Gold, full | Gold over colour, half | Gold over texture, half |
|---|---:|---:|---:|---:|---:|
| Smooth ball, small | 1.47 | 1.39 | 1.50 | 1.78 | 2.06 |
| Smooth ball, 45,000 pixels | 2.74 | 4.59 | 5.57 | 7.09 | 7.89 |
| Coarse ball, 41,000 pixels | 1.61 | 2.97 | 4.48 | 5.07 | 5.58 |
| Sword held close, 7,000 pixels | 1.21 | 1.34 | 1.61 | 1.85 | 2.10 |

With reflections unused, `blit_renderer_bench --cubes 64 --frames 120 --moving-camera` changed by this much against the build without them, over eight runs each, with the same pictures:

| Scene | Frame time | CPU time, both cores |
|---|---:|---:|
| Textured | -0.01 ms | -0.01 ms (-0.1%) |
| `--flat` | +0.07 ms, within noise | +0.11 ms (+1.4%) |
| `--untextured` | -0.18 ms | -0.32 ms (-3.4%) |

The mesh code has the same instructions in both builds, so the last two rows are most likely its new place in the program.

Two costs do not show in these times. The first picture also allocates working memory for the second part, outside the resource budget: about 76 KiB at 320x240 with four bands and two lanes, about 5 KiB at 160x120 with eight bands and one lane. The code adds about 28 KB to the 32blit example, whether or not a game uses reflections.

To measure it, configure with `-DBLIT3D_WIDTH=320 -DBLIT3D_HEIGHT=240 -DBLIT3D_BANDS=4`, build `blit_reflection_bench` and run it on the handheld. It draws the same meshes with their normal material and with reflections, small and large on the screen.

### Sharing bands between two cores

Both lanes claim bands from one counter. The order used to be fixed, so a long band could be claimed last while the other lane had nothing left: in the private plaza one lane drew three of four bands and the other waited 3.5 ms a frame. `BandWork` now keeps each band's time from the last frame and hands out the longest first. Which lane draws a band never changes the image.

### Measured on three private games

Presentations per second at 1 GHz, reprojection off, no frame cap, three runs each. Each row is measured against the version before it:

| Change | First-person level, turning | Plaza | Tile-map route |
|---|---:|---:|---:|
| Small-triangle setup | 46.3 to 47.7 | 44.5 to 46.7 | 36.8 to 38.9 |
| Ground shadows | 47.5 to 47.3 | 46.9 to 47.7 | 39.0 to 48.8 |
| Longest band first | 47.6 to 47.8 | 47.8 to 52.1 | 49.0 to 49.5 |
| Characters skinned once per drawn frame | 47.2 to 47.7 | 52.0 to 55.5 | no characters skinned |

The route measured 1.7% slower in the last build of this table than in the one before it, over seven runs, although nothing it draws had changed.

`ReprojectionMode3D::Overlap` renders one frame while the game updates, draws its HUD and presents. Against the same build without it, in one session:

| Mode | First-person level, turning | Plaza |
|---|---:|---:|
| Off | 48.5 | 54.6 |
| Overlap | 52.3 | 59.7, the panel's limit |

In a later session, four runs each, the tile-map route went from 48.7 to 57.1.

Each image is shown one frame later, so it stays off unless a game selects it.

Rejected: other thread settings for Overlap. On the route, one or two runs each, none beat the default (58.2): a lower priority for the render thread gave 54.9 and 57.5, a real-time main thread 57.2, and keeping the main thread on one core 56.8 and 56.6. Keeping each thread on its own core was far worse, at 39.1 and 39.2.

### The two public first-person and third-person examples

Neither example was used to tune the renderer. Presentations per second at 1 GHz with a 60 FPS cap and scripted input, three runs each:

| Scene | Off | Overlap | Always |
|---|---:|---:|---:|
| `amberwell-courtyard`, camera turning | 59.5 | 59.7 | not measured |
| `amberwell-courtyard`, walking and striking | 59.6 | 59.7 | not measured |
| `cold-circuit`, turning | 59.7 | 59.7 | 59.6 |
| `cold-circuit`, walking and shooting | 50.9 | 51.1 | 44.1 |

Resident memory was 8.4 MB and 8.1 MB, plus 2.3 MB for the display helper.

The drop in `cold-circuit` comes from scorch decals that overlap on a wall close to the camera: billboard work took most of the frame. Overlap does not help, because that work is drawing and both cores already share it.

### Drawing at 640x480

The plaza at 1 GHz, two runs each, in the same session. At 640x480 audio underran in every run.

| Size | Off | Overlap |
|---|---:|---:|
| 320x240 | 53.7 | 59.9 |
| 640x480 | 18.6 | 21.9 |

### Turning with reprojection at one gigahertz

A camera that turns outruns the guard band sooner than one that walks. Three changes reduce that cost without changing the quality limits:

- `predict_turns` aims background renders ahead by the current turn rate times the usual age of a warped render. The lead never exceeds half of the field of view the guard band adds, so stopping or reversing opens no gap.
- A camera that only turned is warped by looking up each screen pixel in the source (`rotate_view`). This leaves no cracks, and depth is read only when overlays need it.
- For such a turn, which pixels are missing is known before any pixel moves. The quality check runs on that coverage first, so a rejected frame skips the warp. The decision is the same as after a full warp.

In a private first-person level turning at 145 degrees per second, prediction and the lookup took quality refreshes from 123 to 62 of 128 frames, and presentations from 24.6 to 30.0 per second. These are single short runs of one level. Walking while turning still moves the eye, so it uses the ordinary warp and gained little from these three changes.

### Enlarging the picture with an output scale

With `render3d.output_scale` 2 the 3D picture is rendered, warped and graded at its own size and enlarged into the screen once (`upscale3d()` in `libs/three_d/upscale_3d.hpp`). Where the copies are, per presented frame:

| Path | Scale 1 | Scale 2 |
| --- | --- | --- |
| `Scene3D::render`, `Off` | none, or one crop with a guard band | one enlargement |
| `Always`, `Adaptive` while warping | the warp writes the screen | the warp writes a buffer, one enlargement |
| `Adaptive` while native | one kept copy, plus a crop with a guard band | one kept copy, one enlargement |
| `Overlap` | one copy | one enlargement, straight from the finished frame |

One 320x240 to 640x480 enlargement on one core of the Miyoo Mini Plus at 1 GHz, median of 300 frames from `blit_upscale_3d_bench`, in microseconds:

| Picture | `Nearest` | `Edges` |
| --- | ---: | ---: |
| The benchmark's generated picture | 1,155 | 2,297 |
| Textured courtyard (`examples/amberwell-courtyard`) | 1,186 | 2,492 |
| Flat-shaded interior (`examples/cold-circuit`) | 1,146 | 1,909 |

`Nearest` is limited by writing 600 KiB. A NEON version took 1,208, 1,224 and 1,200, no faster than the plain loop, so it was removed. `Edges` adds 0.8 to 1.3 ms, more where a picture has more edges, and uses NEON. Both run on the drawing thread only. Time them with:

```sh
cmake --build build/three-d-release --target blit_upscale_3d_bench
blit_upscale_3d_bench [320x240 picture.ppm]
```

It prints the median and 95th percentile in microseconds and a checksum. The checksums of the scalar and NEON `Edges` rows must match.

In a whole game, `examples/cold-circuit` on the same device at 1 GHz with a 60 FPS cap and scripted input, presentations per second over three runs each. Scale 2 includes its larger HUD and font. These runs include the faster billboards, so do not compare them with the older `cold-circuit` rows above:

| Scene | Off, scale 1 | Off, scale 2 | Overlap, scale 1 | Overlap, scale 2 |
| --- | ---: | ---: | ---: | ---: |
| Walking and shooting | 59.1 | 56.1 | 59.3 | 57.7 |
| Turning | 59.7 | 58.8 | 59.7 | 59.4 |

Audio did not underrun in any run. Resident memory at scale 2 was 8.9 MB.

The port pays too: `32blit-linux` converts each screen pixel to the panel's format, which takes 8.0 million instructions for a 640x480 screen against 4.1 million for a 320x240 screen shown at 2x, counted under qemu-arm. That is not a time.

### Reusing unchanged bands

`Renderer3D::set_band_reuse(true, error)` copies a horizontal band from the previous frame when nothing that affects it has changed. It suits fixed cameras, menus over 3D, dialogue and paused scenes. It is off by default because it keeps one more frame of RGB565 pixels: 150 KB at 320x240 and 600 KB at 640x480, more with a guard band. Call it while preparing a scene; `render()` does not allocate. In a scene, set `Scene3DConfig::reuse_unchanged_bands`.

- **When it helps.** After an object changes, its bands are drawn, kept on the second identical frame and copied from the third. Other bands keep being copied. A change to the camera, a light, the ambient level or the shadow settings redraws every band and needs one more frame.
- **When it does not.** While the view changes every frame, no band is signed, so the added work is a comparison per frame and one pointer per visible instance. An object that changes on every second render makes its bands pay for a copy that is never used.
- **What counts as a change.** Setters that repeat the current value do not. `update_texture()` and `update_dynamic_mesh()` always do, because comparing their data would cost every caller; skip them when the content is the same.
- **What still runs.** Culling, sorting, shadow projection and billboard preparation run every frame, because they decide which bands an object touches.
- **Depth capture.** Captured depth stays correct: a copied band's depth is already in the capture buffer.
- **Adding a renderer input.** Give any new setter that can change a pixel a new revision: `view_revision` if it reaches every band, otherwise the resource's own `revision`. Then add a step to `band_reuse_test.cpp`. A missed input shows a stale image.

`Stats3D::reused_bands` reports how many bands the last render copied. To price it, run each pair with and without `--band-reuse`; the checksums of a pair must match:

```sh
# Still scene
blit_renderer_bench --cubes 64 --frames 60 [--band-reuse]
# One moving object under a fixed camera
blit_renderer_bench --cubes 64 --meshes 64 --moving-object --frames 60 [--band-reuse]
# Moving camera: what the feature costs when it cannot help
blit_renderer_bench --cubes 64 --meshes 64 --moving-camera --frames 60 [--band-reuse]
```

The `reused_bands` field is the total over the timed frames.

Medians of four alternating runs on a Miyoo Mini Plus at 1 GHz, 160x120, two lanes, with identical checksums in every pair:

| Case | Render time | Process CPU |
|---|---:|---:|
| Still scene | 2,398 to 34 us | 4,740 to 60 us |
| One moving object, fixed camera | 2,864 to 2,491 us | 5,380 to 2,817 us |
| Moving camera | 2,889 to 2,761 us (within noise) | 5,386 to 5,328 us |

### Skipping the empty part of a HUD image

Drawing an RGBA image on an RGB565 screen now skips transparent pixels 16 at a time and fetches ahead. Three full-screen
overlays that are over 90% empty went from 1,580 to 1,030 us a frame at 1 GHz, with identical pixels. The first-person
level, which draws three, turns at 49.5 instead of 48.2 frames a second with reprojection off, and at 53.1 instead of 52.8
with Overlap. The plaza (54.0 to 54.2) and the tile-map route (49.6 to 49.1) draw no such overlays and stayed within
run-to-run variation. Scalar builds keep the previous loop.

### Spot lights

`Renderer3D::set_spot_light` lights finished pixels from their depth (`detail/spot_light.hpp`). Three ways were compared before it was written:

| Where the light is added | Two-triangle wall | Cost when used | Cost when not used | Verdict |
|---|---|---|---|---|
| At the vertices, like point lights | Wrong: a pool between the corners is missing, and one on a corner stretches over the face | Cheapest | None | Cannot meet the goal |
| In the mesh spans | Correct, and with the true surface colour | The cone for every drawn pixel, plus a second set of perspective, affine, flat, smooth and pixel-art kernels without the present shortcuts for even light | Larger hot loops; earlier extra variants slowed most scenes | Too much code for the gain |
| A pass over each band after its opaque geometry | Correct | Only the pixels in the cone's outline | One test per band | Chosen |

Recovering the exact surface colour by drawing the lit meshes a second time was also considered. It would roughly double their cost, so the pass scales the pixel it finds instead.

- **Order.** The pass runs in the band, after meshes, ground shadows and cutout billboards and before alpha billboards. It reads the lane's depth and writes the lane's pixels, so lanes and bands need no meeting point. In warping modes it is part of the warped picture.
- **Work.** The cone's volume is enclosed by 17 points. Their outline on the screen gives the pixels of each row, in cells of eight.
- **Cells.** A cell whose stored depths lie on a straight line shows one flat surface. For such a cell the pass measures the light at its first pixel and at the next cell's, four cells at a time in floating point. It bends the line between them by the cells next to it and works out the eight pixels in 16-bit integers. What is interpolated is the place in the cone, not the brightness, so the soft edge keeps its shape. Two lights share the depth check and the final colour step.
- **Uneven cells.** Where the depth is not a line, or the light turns too quickly between two cells, every pixel is measured, so no light leaks past an outline. Such a cell costs more than twice as much as an even one, and about a third more than in the first version, because its depth is checked first.
- **Brightness.** A pixel holds surface colour times scene light. The pass divides by an estimate of that light from the ambient level and the sun, so an intensity of 1 looks alike by day and by night. Dark pixels have few shades left. Each channel may have been rounded down from any value in its shade. The pass scales the one closest to grey, because rounding errors would otherwise light up as colours.
- **Several lights.** Their light is summed per pixel and added once.
- **Reuse.** With `set_band_reuse`, a light that changes redraws only the bands it reaches.
- **Identical results.** The pass is written once over the small set of operations in `detail/spot_lanes.hpp`, which has a NEON and a plain version, including the reciprocal estimate. Both give the same picture. Every row is computed from the screen's centre, so neither bands nor a guard band move the light or its rounding pattern.

The first version measured every pixel in floating point; the present one works in cells. Added time on a Miyoo Mini Plus at 1 GHz, 320x240, two lanes, four bands, over the same frame without lights:

| Scene and lights | Wall ms, first version | Wall ms, cells | CPU ms, first version | CPU ms, cells |
|---|---:|---:|---:|---:|
| Flat wall, 1 small | 0.43 | 0.46 | 0.54 | 0.48 |
| Flat wall, 4 small | 1.20 | 0.87 | 2.12 | 1.57 |
| Flat wall, 1 large | 2.39 | 1.39 | 3.99 | 2.51 |
| 125 cubes, 1 small | not timed | 0.41 | not timed | 0.67 |
| 125 cubes, 4 small | not timed | 1.36 | not timed | 2.61 |
| 125 cubes, 1 large | not timed | 1.61 | not timed | 3.20 |

The two versions were timed in separate sessions. Wall time of a small pool varies by a few tenths of a millisecond between builds, so compare CPU time there.

One large light visits 49,384 pixels and changes 84% of them, so skipping pixels could not help much and the work per pixel had to go down: from 81 to 51 cycles of CPU time per visited pixel. Alone, with a warm cache, the pass takes this long per visited pixel:

| Step, one large light | ns |
|---|---:|
| First version, whole pass | 77.8 |
| Cells, whole pass | 46.7 |
| of which the depth check | 8.4 |
| of which measuring the light at the cells' ends | 11.0 |
| of which interpolation and colour | 27.3 |
| Cells, every cell uneven | 105.3 |
| Only reading depth and rewriting colour (11.0 with a cold cache) | 2.3 |

One light over more than half of the screen still misses the goal of 1 ms. Between the small and the large pool, 1 ms is reached at about 31,000 visited pixels on the flat wall, or 40% of a 320x240 screen, and at about 27,000 among the cubes. Both are interpolations.

Rejected: prefetching depth and colour, and skipping the edge work inside the inner cone. Alone or together they changed CPU time by no more than the noise, with the same pictures.

To price it, use a flat wall that fills the screen, and the same frame without the lights:

```sh
blit_renderer_bench --cubes 64 --occluder 6 --frames 60
blit_renderer_bench --cubes 64 --occluder 6 --frames 60 --spot-lights 1|2|4 --spot-size small
blit_renderer_bench --cubes 64 --occluder 6 --frames 60 --spot-lights 1|2|4 --spot-size large
```

`spot_pixels` reports how many pixels the lights changed. At 320x240 one small pool changes about 4,600 and one large pool about 42,000, more than half of the screen. Large pools overlap, so 2 and 4 of them show the cost per light at the same place.

### A vignette without rings

The vignette used to round every pixel alike, so on a plain surface each RGB565 step showed as a ring. It now rounds with
an 8x8 ordered pattern. At 1 GHz, 320x240, one core, two sessions: vignette alone 962-974 to 1,038-1,059 us, with bloom
1,750-1,780 to 1,831-1,862 us. Pixels the vignette does not darken keep their colour, and NEON and scalar give the same
picture.

### Screen effects on both cores

In frame mode `Off`, a build with two render threads draws `PostFx3D` and the lens flare with both. The second core has
nothing else to do once the frame is drawn. `Overlap`, `Always` and `Adaptive` keep them on one thread, because the second
core may already be drawing the next frame. One-thread builds draw them as before. The pixels are the same in every case.

- **`PostFx3D`** is cut in half. The blur reads one row of glow across the middle, so those two rows are made first. After
  that, neither half waits for the other.
- **The lens flare** is cut into strips of eight rows, and the threads take every other one. Most of its light is in the
  halo around the sun, so two halves would not be equal work.

`post_fx_3d_bench` on a Miyoo Mini Plus at 1 GHz, 320x240, medians in ms. "Both threads" is the mean of six runs, with the
fastest and slowest run:

| Effects | One thread | Both threads | CPU of both cores, one thread | CPU of both cores, both threads |
| --- | ---: | ---: | ---: | ---: |
| Bloom and vignette | 2.00 | 1.25 (1.22-1.37) | 1.98 | 2.06 |
| Bloom and grading | 1.67 | 1.11 (1.06-1.23) | 1.65 | 1.73 |
| Grading | 0.86 | 0.80 (0.59-0.92) | 0.85 | 0.90 |
| Lens flare | 0.65 | 0.55 (0.46-0.72) | 0.65 | 0.73 |

**The short passes have two speeds.** Grading took about 0.6 ms in two runs and 0.9 ms in four. The flare took about 0.47 ms
in four runs and 0.71 ms in two. In the slow runs the elapsed time equals the CPU time, so the two shares ran one after the
other. The code allows that: the worker sleeps between tasks, and nothing makes the first thread wait for it to wake, so a
short share can be finished before the worker starts. The likely reason, not proven, is that the worker woke on the same
core. A slow run costs at most about 0.07 ms more than one thread, and the mean is still better, so both stay shared.

Three remedies were considered and not tried. Keeping grading on one thread would give up its better mean. Letting the first
thread take over a share that has not started would not make a slow run faster than one thread. Drawing the flare in the same
task as the bloom would save one wake-up, but its strips cross the middle, so the threads would have to wait for each other.

Amberwell Courtyard, mode `Off`, page flips and frame caps off, eight
runs each:

| | One thread | Both threads |
| --- | ---: | ---: |
| Turning | 64.3 fps, 15.56 ms | 68.2 fps, 14.66 ms |
| Scripted fight | 61.0 fps, 16.40 ms | 64.1 fps, 15.59 ms |

The game runs are from before the lens flare was shared.

`Scene3D.PostFx` compares both threads with one.

### Rejected: affine texturing where nobody can see it

A triangle can be textured without perspective when that moves no texel by a quarter pixel. For a longest edge of `L` pixels
and corner distances from `near` to `far`, the shift is at most `L * (far - near) / (4 * near)`. The test was safe: 0.247
pixels at worst among 200,000 random triangles. But it paid nothing. In a private first-person level where 29% of the
perspective pixels qualified, the mesh code ran 2.9% fewer ARM instructions. At 1 GHz, eight runs each, `Off` went from 49.6
to 49.7 fps and `Overlap` from 52.9 to 53.4, within or close to run-to-run variation. In three other game scenes the mesh
code ran at most 0.2% fewer instructions, because large floors and walls at an angle need exact perspective.

### Rejected: skipping the light of empty triangles

A triangle whose box lies between two rows or two columns of pixel centres draws nothing, so its light need not be worked
out. In four game scenes only 2 to 11% of the lit triangles were like that, 5 to 40 a frame. Testing every triangle cost more
than it saved: the mesh code ran 0.1 to 0.4% more ARM instructions. Only a generated scene with many tiny, distant cubes
gained, 11% of the whole frame. These are instruction counts from qemu; it was not timed on the handheld.

### Rejected: flat spans where smooth light keeps one level

Smooth light is rounded down to RGB565 levels before it is multiplied in. Where all three channels keep one level from the
first to the last pixel of a run of up to 16, the flat span gives the same pixels. In a private first-person level 22 to 60%
of the painted pixels lay in such runs. Taking the flat span for runs of 8 or more changed no pixel in eight benchmark
scenes, but it paid nothing: at 1 GHz, four runs each, three rooms went from 23.15 to 23.24, 26.00 to 26.32 and 25.08 to
25.30 ms. Counted in qemu with a simulated 32 KB instruction cache, the mesh code ran 1 to 4% fewer instructions, but the
second copy of the span loop inside the first raised its instruction cache misses by 64 to 97%. Shorter NEON arithmetic for
the light weights, tried on its own, changed the same rooms by -0.04, +0.11 and -0.10 ms.

Treating corners as equal when their light differs by at most 4 of 255 was not built: it covered 15 to 18% more
pixels in one room, but only 4 to 7% in the other two.

One shared function for the light of a triangle's three corners, instead of three inlined copies, made the mesh function a
fifth smaller (115 to 92 KB) with the same pictures in 11 benchmark scenes. At 1 GHz, six runs each, the same rooms went from
23.21 to 23.01, 26.00 to 25.97 and 25.12 to 24.96 ms: too little for a change in code that every mesh runs through.

### Sky, fog, weather, water and lens flare: one pass at a time

`effects_bench` from commit `ce0e0ef0` on the handheld at 1 GHz: 320x240, NEON, one thread, 300 repeats, median us. "Band"
draws into a small cached buffer, as the renderer does; "frame" writes a whole picture, as a pass after the renderer does.
These are kernels alone, not game frames.

| Pass | Band | Frame |
| --- | ---: | ---: |
| Sky gradient | 132 | 99 |
| Clouds above a courtyard | 571 | 617 |
| Clouds, screen full of sky | 1,513 | 1,778 |
| Sun and halo | 423 | 498 |
| Fog | 771 | 934 |
| Rain, full amount | 456 | 769 |
| Snow, full amount | 108 | 131 |
| Water, far away | 86 | 81 |
| Water, 3 m away | 862 | 908 |
| Lens flare | 525 | 547 |

Setup once per view: sky 67, rain 188, snow 211, water 74 us. A light beam's image takes 144 us once, at load. Band passes
are shared between two render lanes, and so is the lens flare in mode `Off`. Sky, clouds, sun, flare and setup together take about 1.74 ms of
CPU time, above the 1.2 ms aimed for, and rain with its setup 0.64 ms against 0.5 ms. Whole frames decided that both stay.

Whole frames on the same device at 1 GHz, 320x240, two lanes, four bands. `blit_renderer_bench --cubes 64 --frames 120`, mean
of five medians, added to 5.19 ms without effects:

| Option | Wall, ms | CPU of both cores, ms |
| --- | ---: | ---: |
| `--weather rain` | +0.62 | +0.84 |
| `--weather snow` | +0.39 | +0.43 |
| `--sky 1`, no clouds | +0.16 | +0.24 |
| `--sky 2`, clouds | +0.63 | +1.18 |
| `--fog 5,30` | +0.54 | +0.95 |

`post_fx_3d_bench` puts the lens flare at 0.57 ms over an untouched picture, on one thread.

Amberwell Courtyard, scripted fight, mode Off, 60 Hz cap, three runs each: 58.6 fps and 9.52 ms of drawing with its old painted
sky; 59.6 to 59.8 fps and 7.52 to 7.83 ms at sunset, at night, in snow and in rain. The new sky is cheaper than the painted one.
Cold Circuit, mode Overlap, output scale 2, four runs each: 59.5 fps with and without fog and beam while walking, and 59.8
against 59.5 fps (5.27 against 6.46 ms of drawing) facing the beam up close.

Three private games that use none of these effects ran at the same speed before and after they were added, in Off and in Overlap,
within about 1 fps.

### Painted sky

`blit_sky_bench` (built by `tools/three-d-checks`, not a test) draws a screen full of each kind of
sky through the whole renderer, with the lanes of its build, and prints a checksum that must not depend on them:

```sh
blit_sky_bench 300                                    # every sky, looking slightly up and almost straight up
```

A picture (`detail/sky_picture.hpp`) is drawn after the meshes, where depth is still 0, so a pixel costs nothing when something
covers it. The direction is exact at the corners of tiles of 16 by 8 pixels and steps evenly between them. Within 64 pixels of
the zenith and the nadir, where the picture bends, tiles are 8 by 8, within 20 pixels 4 by 4, and around the pole itself every
pixel is exact. The bands of both lanes start from the same tile corners, so they need no shared preparation. `picture_smooth`
blends four texels for each pixel.

Miyoo at 1 GHz, 320x240, whole frames in us with the first version, before the kernel below:

| Sky | 1 lane, up 20 | 1 lane, up 80 | 2 lanes, up 20 | 2 lanes, up 80 |
| --- | ---: | ---: | ---: | ---: |
| None | 644 | 672 | 431 to 740 | 436 to 726 |
| Computed | 741 | 969 | 535 | 718 to 1,101 |
| Computed, clouds | 2,243 | 1,979 | 1,455 | 1,263 |
| Cartoon clouds | 2,937 | 2,535 | 1,899 | 1,533 |
| Picture | 3,762 | 5,573 | 2,058 | 3,225 |
| Picture, smooth | 5,594 | 8,077 | 3,071 | 4,670 |
| Picture, clouds | 5,234 | 6,502 | 2,990 | 3,783 |

Looking up cost more for two reasons: small tiles around the pole took a third more instructions, and the whole turn of the
upper rows is on the screen, which is 4,300 more cache lines from memory in a frame. Storing the picture in blocks would not
change that number, because as many texels are on the screen. Over the clear colour, the first version took 2.15 and 2.88 million
instructions a frame looking ahead and up, and the current one takes 0.93 and 1.15 million. It turns a place into a byte offset with one
shift and one mask for the column and the row each, steps from row to row with additions, checks the depth of a whole tile at
once and keeps the corners for the tiles below.

The same device and sizes, in ms above a frame of the clear colour, first version to current kernel. Two lanes are the median of
300 frames in two runs. The clear colour itself moves between 0.43 and 0.73 ms from run to run with two lanes; 0.43 is subtracted.

| Sky | Up 20 | Up 80 |
| --- | ---: | ---: |
| Picture, 2 lanes | 1.63 to 0.79 | 2.66 to 1.35 |
| Picture, smooth, 2 lanes | 2.63 to 2.33 | 4.27 to 3.23 |
| Picture, clouds, 2 lanes | 2.56 to 1.72 | 3.32 to 1.92 |
| Picture, 1 lane | 3.21 to 1.43 | 4.92 to 2.27 |

Metal with the look `Sky` shows a small copy of the picture. While the picture turns, each frame repaints 8 of its 64 rows,
so no single frame pays for all of it: about 0.5 ms a frame instead of 2.8 ms in one. A sudden turn of 3 degrees or more repaints
everything at once and still takes 2.8 ms.

Cloud size, detail, shape and tints only change what the cloud pass reads, not how much. Softness below 1 adds a few
instructions per group of eight pixels. Below 0.5 every row also gets a place of its own instead of sharing it with the
next one, because pairs of rows show as steps in a hard edge, so that part of the work doubles.

### Rejected: skipping warps that will be refused

While walking with reprojection, a warp is often drawn and then replaced, because it misses too much of the picture. A cheap test of the best possible coverage found some of those beforehand. In a private first-person level it cut warp and fill time from 8.55 to 8.11 ms a frame while walking and from 4.42 to 4.31 ms while turning, but presentations did not rise (38.9 to 38.6 and 48.4 to 48.0 per second, three runs each), so it was not kept.

### 3D particles

`blit_particles_bench` (built by `tools/three-d-checks`, not a test) prices every preset, and every kind of see-through picture and mesh from the worst place to stand: inside a launch pad, under a passing shockwave, in the middle of a shield.

```sh
blit_particles_bench                                  # everything, at the worst place and from afar
blit_particles_bench --preset pictures                # only see-through pictures and meshes
blit_particles_bench --preset smoke --distance near   # one row
blit_particles_bench --distance near --limit 38400    # half the pixel limit
blit_particles_bench --sheet sheet.ppm                # the picture of every preset, near and far
```

Each frame is drawn without and with the particles in turns, so `added` and `cpu` are what the effect costs. The checksum covers every picture with particles. It does not depend on bands or lanes, so compare it only to prove that two builds of one compiler draw the same.

Miyoo Mini Plus at 1 GHz, 320x240, two lanes, 120 frames, mean of two runs. `added` is wall time, `CPU` the time of both cores. Pictures: near is the worst place to stand, 1.5 m or inside the effect, and far is 4 m. Presets: 1.5 m and 8 m.

| Case | Near: added (CPU), pixels | Far: added (CPU), pixels |
| --- | --- | --- |
| rings | 1.66 (3.84) ms, 74,254 | 0.41 (0.48) ms, 5,146 |
| bands | 2.07 (3.58) ms, 42,092 | 0.71 (1.84) ms, 17,339 |
| column | 3.44 (4.54) ms, 76,800 | 0.37 (0.58) ms, 7,114 |
| launch-pad | 4.70 (8.66) ms, 129,060 | 1.33 (2.67) ms, 27,800 |
| shockwave | 0.79 (2.01) ms, 50,755 | 0.92 (1.36) ms, 28,146 |
| circle | 2.83 (4.68) ms, 85,174 | 0.44 (0.65) ms, 8,437 |
| flash | 2.94 (4.44) ms, 76,744 | 0.13 (0.41) ms, 3,201 |
| puffs | 3.49 (5.42) ms, 76,538 | 0.75 (1.52) ms, 14,738 |
| streaks | 1.62 (2.12) ms, about 21,600 | 0.37 (0.48) ms, about 660 |
| shield | 3.85 (7.16) ms, 76,800 | 2.43 (4.52) ms, 25,568 |
| fire | 0.88 (1.05) ms, 42,691 | 0.17 (0.19) ms, 1,707 |
| smoke | 0.88 (1.77) ms, 76,483 | 0.60 (0.60) ms, 23,464 |
| sparks | 0.41 (0.40) ms, 1,895 | 0.28 (0.13) ms, 244 |
| steam | 0.74 (1.71) ms, 76,730 | 0.20 (0.20) ms, 4,137 |
| explosion | 0.72 (0.90) ms, 46,769 | 0.14 (0.34) ms, 14,240 |

A pixel of a see-through picture takes 15 to 75 ns of wall time. A mesh adds about 5 us per triangle, because its rows are only a few pixels long: the far shield has 224 triangles in view and 3,760 rows of about 7 pixels. A pixel of a soft dot or puff takes about 12 ns. The editor's fill hint (`effect_cost_ms`) uses `dot pixels / 87,000 + picture pixels / 22,000 + triangles * 0.005` ms.

What the design rests on:

- A particle faces the camera exactly, so it is an upright square with one depth and one colour. `detail/particle_draw.hpp` therefore needs no triangle setup, perspective divide or texture colour: it stretches one row of a 64x64 coverage map, reuses it for every screen row that shows the same texels, and blends with the arithmetic of the alpha billboard loop. `Blit3D.ParticlePixels` compares the two.
- The owner thread places and sorts the particles once per frame. The bands then only read them, merged with the alpha billboards by distance. Nothing writes depth.
- One pixel limit for the whole frame bounds fill. When it is exceeded, one largest radius is searched for all particles, so small ones never change, none disappears, and the picture changes gradually while an effect comes closer. Dropping particles would make them flicker.
- A particle fades over one radius in front of a surface, by the difference of two stored depths. It makes hidden pixels keep their value without a compare, and removes the hard line where smoke meets the floor.
- Pictures and see-through meshes are the faces of `detail/effect_face.hpp`. One face is a whole quad, set up once per frame from its plane: depth and texture coordinates are linear over it, so it needs no second triangle and only its outline is cut at the near plane. Rows go through the alpha billboard loop, which an `Effect` version extends with glow, repeating pictures and warp depths. Faces that share an edge neither overlap nor leave a gap, so a see-through mesh has no seams.
- Flat pictures and meshes never shrink. They use the pixel limit first and leave at least a quarter of it to everything else, so they can exceed it.
- `Reprojection3D` leaves particles out of the picture it warps and draws them over the result on the presenting thread, like its overlays. They then cost one core, and `Alpha` billboards are always behind them.

## Reproducible before/after records

Keep machine-readable records alongside the experiment's public procedural source or in an approved results artifact, with this structure:

- **Identity:** record-format version, experiment ID, SDK commit, dirty-state description, Pip3D/PipCore revisions, overlay versions, public workload/source hash and exact reproducible configure/build/run commands.
- **Environment:** compiler/version/flags, build type, instrumentation build/runtime state, OS/kernel, clock-source/resolutions, requested/observed CPU clocks/governor, hardware and thermal conditions. Redact network addresses, credentials and user-machine paths before publication.
- **Effective contract:** render/panel dimensions, bands, lanes, affinity policy, lighting/mapping/filter/culling/shadows, interpolation, fixed step, requested cap, backend and completion boundary. For benchmarks retain emitted version and checksum.
- **Samples:** warmup rule, start/end definition, count, elapsed time, fixed steps, raw intervals or histogram definition, process/thread CPU scope and sample counts. Preserve totals so readers can recompute ratios rather than averaging rounded FPS.
- **Comparison:** paired before/after IDs, single intended change, other differences, repetitions, correctness evidence and whether the rate is renderer-only, completed-presentation or measured scanout. Mark unavailable metadata explicitly and do not claim a controlled comparison when it is missing.

A minimal **actual historical numeric extract**, usable as JSON without private artifacts, is:

```json
{
  "record_format": 1,
  "experiment": "miyoo-1ghz-final-normal-moving-short-sample",
  "source_record": "miyoo-cpu-study/results.json",
  "scope": "completed-presentation-throughput-not-unique-LCD-frames",
  "clock_khz": 1000000,
  "render_size": [320, 240],
  "panel_size": [640, 480],
  "requested_render_hz": 60,
  "fixed_step_ms": 10,
  "completed_intervals": 64,
  "elapsed_ns": 1256807333,
  "fixed_steps": 125,
  "reported_completed_presentations_per_second": 50.922682,
  "reported_fixed_steps_per_second": 99.458363,
  "cpu_profile_build": false,
  "baseline_record": null,
  "sdk_commit": null,
  "compiler_manifest": null,
  "raw_interval_distribution": null,
  "reproducibility": "historical-summary-only-not-a-public-workload-baseline"
}
```

The null values describe genuinely unavailable fields in that historical summary, not unimplemented measurement hooks. New controlled experiments should capture the identity/environment/sample fields above directly; append observed records only after the run. Do not publish raw local JSON wholesale: it can contain private workload paths, logs and image references even when its numerical summary is safe.

## Updating Pip3D/PipCore and private overlays

The current dependency contract is in `libs/three_d/Dependencies.cmake`: Pip3D `498ceee4b8a5f0384d6d6cf3e2508d288dc47393` and PipCore `9759d18f6f24c32711ca8d9f63d507a782a3ba09`, downloaded with archive SHA256 verification. Local FetchContent overrides must point to repository roots and remain subject to source checks. Ordinary 2D package consumers should not fetch either dependency.

1. Review the upstream source changes and the exact source list compiled by Blit3D; do not start using upstream ESP-IDF component registration, asset prebuilds or PipCore drivers. Only selected PipCore configuration/display/platform contracts are needed.
2. Inventory every composed adaptation: lighting shader in `Dependencies.cmake`; `ProjectionAspect`, `MeshProjection`, `AffineTransform`, `Physics`, `Billboard`, `TexturedSpan`, `RasterSafety`, `ThreadState`, `RenderModes`, `MeshFilter`, `VertexColor`, `RasterSpans`, `TexturePerspective`, `Occlusion`, `TriangleSetup`, `TextureLevels` and `MetalReflection`, currently suffixed `498ceee4`. Preserve their composition order and private staging/final include roots. Quoted includes can require copied adjacent `.cpp` files; include-path order alone does not override them. The perspective correction composes after the span integration and stages shared address/depth/light helpers; an upstream update must revalidate both ordinary and Lightmap sampling, not just one generated shader hash.
3. For each changed upstream input, review semantics and regenerate the intended private output. Source and output identities are normalized LF hashes; CRLF normalization is not permission to accept other content. An unexpected source must fail configure. Never delete a hash assertion, accept arbitrary hashes or update the expected hash merely to get a build through. Version/review genuinely new adaptations against the new vendor revision; vendor checkouts remain untouched.
4. Check private mutable render globals/caches and all per-instance scratch for lane isolation, and retain read-only sharing only where actually immutable. Recheck prepare-time memory bounds, stale handle/session ownership, multi-chunk meshes, moving camera invalidation, shared geometry, shallow raster edges, sprite alpha/depth/order, shadow receiver tests and all render options.
5. Run both focused headless configurations above. Preserve worker stop/restart/publication tests; physics queued-force timing, trigger/contact bounds, synchronous steps, zone replacement, timestep-correct buoyancy drag and quantitative restitution/bounce/rest coverage; scene mutation/validation and motion/interpolation timing. Exercise changed band/profile edge cases with a small targeted run, not timing thresholds.
6. Build the bare device example using the existing script below, then perform separate on-device correctness/presentation and performance checks. Recompare representative procedural output and bounded CPU/wall records with identical compiler/profile/clock/backend settings. Keep sanitizer and normal-capacity evidence separate.

## T113 and other device bring-up boundaries

The existing device compile check is:

```sh
bash tools/check-3d-devices.sh build/three-d-devices
```

Run on Linux/WSL with `arm-none-eabi-gcc` plus newlib/libstdc++, the T113 toolchain installed by `sh tools/get-t113-toolchain.sh`, and Python with the 32blit tools. `PYTHON`, `ARM_GCC_DIR` and `T113_TOOLCHAIN_DIR` select installed tools. It builds the bare example for STM32 at 160x120 and 320x240 and T113 at 320x240. It does not prove heap-allocated renderer buffers fit device RAM. The scene stack requires a filesystem and is not part of the STM32 bare example.

A compile/link pass is not T113 runtime validation. The measured Miyoo results are not transferable evidence of T113 FPS, CPU affinity, memory headroom, timer precision, NEON throughput or presenter correctness. Before making a T113 runtime claim, establish:

- ABI/toolchain and effective optimization settings, CPU clock/governor/thermal behaviour, online CPUs and worker affinity success;
- real memory consumption including extra lane scratch, not just geometry/texture payload budget;
- framebuffer channel layout, stride, dimensions, clipping/scaling/rotation, cache coherency and ownership; generated colour/checker tests before game assets;
- CPU-only versus full presentation completion boundaries, actual vblank/scanout observability, and timer resolution/short-sleep behaviour;
- fixed 10 ms update semantics, render cap/deadline behaviour, interpolation/reset/pause, one/two lane correctness, and reproducible moving/heavier procedural workloads.

MI-specific headers, shared libraries and helper executables are not public SDK prerequisites. Publish only owned SDK source, generated procedural fixtures and sanitized numerical evidence; keep ROM-derived assets/imagery/private game source, vendor binaries/proprietary headers, credentials, addresses and workstation paths out of source, captures and CI artifacts.
