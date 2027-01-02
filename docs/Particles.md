# 2D particles and VFX

`blit::ParticleEmitter` is the reusable bounded simulation in `engine/particle.hpp` (also included by `32blit.hpp`). `sdk::Vfx` composes its particles, ordinary sprite layers and timed audio in the same `.vfx.json` asset. A particle layer uses the same `.sprite.json` image, rectangular frame grid and named clips as an ordinary VFX layer, or no image at all as a disc layer (flat circles and pixels). There is no separate particle image loader or particle-only scene format.

## Native code

```cpp
blit::ParticleConfig recipe;
recipe.capacity = 96;
recipe.burst = 12;
// Particles per second.
recipe.rate = 20;
// 0 means emit until stopped.
recipe.duration_ms = 800;
recipe.shape = blit::ParticleShape::Circle;
recipe.radius = 3;
recipe.lifetime_ms = {300, 600};
recipe.speed = {15, 30};
// Pixels / second squared.
recipe.gravity = blit::Vec2(0, 40);
recipe.end_size = 0;
recipe.end_color = {255, 180, 80, 0};

blit::ParticleEmitter emitter;
// Allocate before gameplay.
if(emitter.prepare(recipe)) {
  emitter.start(now, blit::Vec2(80, 60), 42);
}
// Engine uint32 millisecond timestamp.
emitter.update(now);
for(size_t i = 0; i < emitter.active_count(); ++i) {
  const blit::Particle &particle = emitter.particles()[i];
  // Feed pos, size, rotation and straight RGBA color to a 2D renderer.
}
```

Each emitter owns its clock, random state and contiguous fixed-capacity pool. `prepare` validates native recipes and grows storage only when needed. `reserve(capacity)` preallocates an upper bound; rebinding a recipe within that bound does not allocate. Invalid preparation preserves the old recipe and playback. `start`, `update`, `set_origin`, `stop` and restart neither allocate nor call a particle factory. No particle inheritance or virtual update is required. The former heap-callback `ParticleGenerator` has been removed. The official external particle example is migrated by the shared preparation helper described below; other external callers must likewise use a recipe and consume contiguous output instead of allocating `Particle*` objects.

`start` clears the pool, resets the clock and PRNG, and emits the burst immediately. The same seed and update/origin sequence repeat the same effect, including seed 0 (a fixed nonzero PRNG initialization, not nondeterminism). Continuous births begin one rate interval after start. Emission duration is half-open: births at its exact end do not occur. Particle lifetime is also half-open; a particle disappears at `age_ms == lifetime_ms`, not one update later. Full pools drop births instead of replacing visible particles or accumulating deferred bursts. Dropped births do not consume random samples. `stop()` stops births and lets existing particles drain; `stop(true)` clears immediately. `start` always restarts, including after stopping or exhaustion. `playing()` remains true while emission or any live particle remains.

`set_origin` changes future births only; particles already alive remain in world space. This matters for moving scene entities. Samples are uniformly distributed over circle area or the rectangle interior. Gravity, linear drag and wind are integrated analytically from each particle's birth state (or its latest ground contact), avoiding frame-rate-dependent Euler motion. The PRNG uses fixed integer arithmetic; floating-point trigonometric results are repeatable on a given platform, not promised bit-identical across different math libraries.

Timestamps can wrap at `UINT32_MAX`; unsigned deltas preserve elapsed time. Out-of-order timestamps more than half the timestamp range behind the previous update are ignored. As with other engine clocks, call update at least once within half the timestamp range. Long pauses process intervening births and expirations accurately; skipped full-pool intervals are not simulated particle by particle. Update cost still depends on accepted births and live particles: keep authored rate/capacity appropriate for the device. Emitter time is kept in whole microseconds and the rate to the nearest 0.001 per second, so birth times are exact integers and per-particle maths is single-precision float (no double maths on devices without a double FPU).

## Migrating from ParticleGenerator

`blit::ParticleGenerator` and the `Particle(pos, vel)` constructor are gone, and `Particle::age_ms` is now a `float`. To port a game:

| Old | New |
| --- | --- |
| `ParticleGenerator gen(count, lifetime_ms, generate)` | Fill a `ParticleConfig` (`capacity = count`, `lifetime_ms = {lifetime, lifetime}`), then `emitter.prepare(config)` once, outside the frame loop. |
| The `generate` callback returning `new Particle(pos, vel)` | Describe spawning in the recipe instead: `shape`, `radius` or `half_extents` for position, `speed` and `direction` ranges for velocity, `rate` and `burst` for timing. |
| `gen.force` | `config.gravity` (pixels per second squared); add `config.drag` for damping. |
| `gen.update(time_ms)` | `emitter.start(now, origin, seed)` once, then `emitter.update(now)` every update. |
| Iterating `gen.particles` (a `std::deque<Particle *>`) | Loop `i < emitter.active_count()` over `emitter.particles()[i]`. |
| Subclassing `Particle` to carry extra state | Keep that state in a parallel array indexed like `particles()`, or use the colour, size and rotation the recipe animates. |

Code that stored `age_ms` in an integer should round it or switch to `float`. Particles are owned by the emitter: do not `delete` them or keep pointers past the next `update`, `prepare` or `reserve`.

## VFX asset

```json
{
  "name": "Embers",
  "duration_ms": 1200,
  "layers": [
    {
      "sprite": "assets/ember",
      "clip": "spark",
      "clip_offset_ms": 0,
      "start_ms": 100,
      "x": 0,
      "y": -4,
      "seed": 42,
      "particles": {
        "capacity": 96,
        "shape": "circle",
        "radius": 3,
        "burst": 12,
        "rate": 20,
        "duration_ms": 800,
        "lifetime_ms": [300, 600],
        "speed": [15, 30],
        "direction": [-2.4, -0.7],
        "gravity": [0, 40],
        "drag": 0.6,
        "size": [0.5, 1],
        "end_size": 0,
        "rotation": [0, 6.2831853],
        "angular_velocity": [-2, 2],
        "color": [255, 255, 255, 255],
        "end_color": [255, 180, 80, 0]
      }
    }
  ],
  "cues": []
}
```

Omit `particles` for an ordinary sprite layer. Choose either `cell` or `clip`, not both. Particle clip time is **each particle's age**, plus the optional clip offset; it is not the container clock. All layers draw in authored order, and particles within a layer draw in birth order. Ordinary sprites retain their existing top-left anchoring; particle sprites are centred on the sampled spawn position. Layer x/y offsets and start time apply to both. The VFX container's duration is authoritative: all drawing ends there, even if a particle's lifetime would extend beyond it. Add sufficient effect duration for the desired tail. Cues retain their existing timing and single shared cue-voice semantics on SDL and native output.

All particle configuration fields are optional and have the native defaults below. Unknown particle fields, nonfinite numbers, inverted ranges and out-of-range values are errors, never silently ignored. Ranges are inclusive sampling bounds. Units are pixels, seconds for velocity/forces, milliseconds for times, radians for angles.

| Field | Default | Meaning / limit |
| --- | --- | --- |
| capacity | 128 | 1–65536 live particles; combined VFX capacity ≤65536 |
| shape | point | `point`, `circle`, `rectangle` |
| radius | 0 | Circle radius, 0–32768 |
| half_extents | [0,0] | Rectangle half width/height, each 0–32768 |
| burst | 16 | Initial births, 0–65536; excess capacity is dropped |
| rate | 0 | Continuous births/sec, 0–10000 |
| duration_ms | 0 | Emission duration, 0–3600000; 0 means unbounded emission |
| lifetime_ms | [500,1000] | Initial lifetime range, 1–3600000 |
| speed | [0,0] | Initial speed range, 0–100000 |
| direction | [0,6.2831853] | Initial velocity angle range, each −100000–100000 |
| velocity_x / velocity_y | [0,0] | Extra initial velocity box in px/s, sampled per axis and added to the speed/direction velocity, each −100000–100000 |
| gravity | [0,0] | Constant acceleration, each −100000–100000 |
| drag | 0 | Nonnegative linear drag per second, ≤1000 |
| size | [1,1] | Initial sprite scale range, 0–1024 |
| end_size | 1 | Multiplier of initial size at end of life, 0–1024 |
| rotation | [0,0] | Initial rotation range, each −100000–100000 |
| angular_velocity | [0,0] | Spin range, each −100000–100000 |
| color / end_color | [255,255,255,255] | Straight RGBA bytes, linearly interpolated over lifetime |
| color_stops | none | Up to 4 `{"at": t, "color": [r,g,b,a]}` with `at` strictly increasing inside (0,1); colour blends through them between `color` and `end_color` |
| wind | off | `{"amplitude": [x,y], "period_ms": p, "phase_ms": q}`: acceleration `amplitude · sin(2π (t + q) / p)` on the emitter clock; `p` 1–60000 (0 = off), `q` 0–p |
| ground | off | `{"y", "restitution", "slide", "splash", "blocks"}`: a floor to bounce on, described below |

`seed` is a layer field (0–4294967295), default 1. `Vfx::start(now, position, seed)` deterministically mixes its seed with each layer's seed; the default start seed preserves authored seeds.

Unused optional operations (`velocity_x`/`velocity_y`, `color_stops`, `wind`, `ground`, `streak`) are not written by the editor, so existing assets keep their exact text and behaviour; constant velocity boxes draw no random samples.

### Disc layers

A particle layer may replace `sprite` and `cell`/`clip` with `"discs": [{"scale": s, "alpha": a}, …]` (one to four entries; `scale` 0–1024, default 1; `alpha` 0–255, default 255). Each particle then draws, in order, a filled circle of radius `int(size × scale)` pixels, or for radius 0 the single pixel containing the particle, in the particle's colour with its alpha multiplied by `alpha / 255`. Discs have the same pixels as `Surface::circle`/`Surface::pixel` (each pixel blended once, kept inside the target clip), so `size` is a radius in pixels here rather than a sprite scale, and rotation does not apply. A streak draws trailing copies of all discs. Disc layers need no image asset; they are the cheapest particle draw, about the cost of hand-written `screen.circle`/`screen.pixel` loops, whereas sprite particles sample every covered pixel. Prefer them on handhelds for dots, sparks, rain and soft round puffs.

### Wind, ground and streaks

These exist to reproduce the official example's smoke, sparks and bouncing rain (`examples/particle-gallery`) with authored assets; the velocity box reproduces its per-axis `rand()` velocities.

- **Wind** is a single gust shared by all particles at a given moment, unlike gravity. It is integrated in closed form (including drag) from each particle's birth, using whole-microsecond emitter time modulo the period, so it does not drift with frame rate or long play.
- **Ground** is `y` pixels below the origin each particle was born at (y grows downward), so `set_origin` carries it with later births. Up to four `blocks` (`{"x": [left, right], "top": y}`, both relative to the birth origin, x half-open) raise the surface; where blocks overlap the highest wins. At each contact vertical speed is reversed and scaled by `restitution` [min,max] (0–1, default [0,0]), and horizontal speed becomes `slide × speed + splash` (`slide` 0–1, default 1; `splash` [min,max] px/s, default [0,0]). A rebound slower than 1 px/s under downward gravity comes to rest on the surface without splash; it keeps sliding horizontally (gravity, drag, wind) and falls again off a block edge. A block's sides are walls: a resting particle stops against the side of a higher block, and a falling particle that reaches a block below its top loses its horizontal speed and keeps falling beside it. Neither climbs onto the block.
- Contacts restart the analytic motion from the contact state, at the first whole microsecond the particle is below the surface (bisection over the update interval), so a trajectory crossing the surface once between updates bounces identically however updates are split. Only update times are tested for a crossing: a particle that enters and leaves a block's side between two updates is missed, so with blocks only the same update sequence is promised to repeat exactly. Each particle draws its contact randomness from its own stream seeded at birth (one extra emitter sample per birth when ground is on). At most 16 contacts per particle are resolved per update; the rest continue on the next update.
- **Streak** is a particle layer field, `"streak": {"ms": 1–1000, "max_length": 1–64, "tail_alpha": 0–255}` (off when absent). Each particle also draws copies of its sprite one pixel apart back along its velocity, `floor(min(speed × ms / 1000, max_length))` of them, fading linearly towards `tail_alpha / 255` of the particle's alpha at the far end. Copies are drawn before the particle, farthest first.

## Shared preparation and scene lifetime

`Vfx::prepare(path, shared_ptr<ProjectAssets>, error)` loads and validates the descriptor, sprite images, clip boundaries and optional cue samples once, without starting playback. It returns `shared_ptr<const VfxAsset>`, suitable for a project's prepared catalogue. `Vfx::load(prepared)` creates an independent player and pools. It does not reparse or reload assets. For dynamic scene spawning and asset switches, call `Vfx::reserve(catalogue)` on each bounded playback slot during staging: it reserves maximum layer/cue counts and maximum particle capacity at each layer index across the known catalogue. Later `load(prepared)` reuses this storage without allocating when the asset fits. `reserve` stops playback; it is not an update operation. Both loading entry points are transactional: failures preserve the previous loaded player and playback. Prepared resources pin their project generation and survive scene reloads while any player retains them. `asset_byte_cost` estimates a prepared asset's owned descriptor/unique image/clip/audio storage (shared project-index and allocator overhead are not exact); `playback_byte_cost` reports each slot's reserved storage. Different assets with differently arranged particle layers can increase a slot's maximum: size the catalogue and capacity deliberately rather than reserving every effect for every world entity.

After explicit reservation, an out-of-bound asset fails to load instead of enlarging the slot during play. `can_load(prepared)` is an allocation-free preflight; failed loads preserve the current effect. Keep an explicit active-playback-slot and byte budget separate from the number of world entities. Exhausting it should report a failed spawn/rebind, not shrink an authored effect or allocate an unbounded fallback. Standalone players that do not call `reserve` may still grow their storage during explicit `load` preparation.

`Vfx::reserve_byte_cost(catalogue)` computes the requested retained particle/layer/cue payload plus player overhead without allocating. Check the entire bank's slot count × requested bytes (plus binding/slot metadata) before reserving even the first pool, then check actual retained `playback_byte_cost` against the same ceiling. This separates budget rejection from the allocations it is intended to prevent; neither estimate includes allocator-specific bookkeeping.

`Vfx::set_origin(Point)` moves normal sprite layers and future particle births. `Vfx::stop_emitting()` also suppresses not-yet-started particle layers, while allowing already-born particles and normal sprite/audio composition to finish. `Vfx::stop()` cancels the entire composition; already-fired audio may finish. Start resets stopped state without reallocating. For a scene particle component, use a particle-containing `.vfx.json`; no second serialization contract is needed.

`particle_descriptor.hpp` provides shared JSON read/write helpers. `particle_draw.hpp` provides `for_each_vfx_particle` for renderer-independent frame selection, `draw_particle_sprite` for SDK surfaces and `draw_particle_discs` for disc layers (with an editor-only zoom). SDL/browser previews can consume the same simulation output and frame stream without linking the SDK VFX runtime. The SDK sprite helper uses clipped nearest-neighbour sampling, straight-alpha RGBA tint, scale and arbitrary rotation; it restores the target pen and does not change clip/alpha/source state. It is a CPU 2D path: large scaled sprites are bounded by the visible target clip, but many large transparent particles still cost fill rate. Particles with no rotation, size 1 and a white opaque tint are drawn with `Surface::blit`, giving the same pixels at lower cost; tinted particles with no rotation and size 1 skip the per-pixel transform, also with the same pixels.

## Scope and source boundary

The design borrows principles—not code or assets—from [Deki Particles](https://github.com/dekiengine/deki-particles) and its [generated component reference](https://dekiengine.github.io/deki-particles/): reusable immutable authoring recipes, private bounded emitter state, point/circle/rectangle spawning, and gravity/drag/lifetime/size/color/rotation operations. The repository has no `/docs` directory; its README links the generated reference. No Deki graph implementation, renderer or artwork is included. This SDK deliberately uses a small named recipe instead of a node-graph framework.

This page is about 2D particles. 3D scenes use `Vfx3D` with `.vfx3d.json` files (`libs/game_scene/vfx3d_descriptor.hpp`), older ones `ParticleEmitter3D`, and games without a scene `sdk::ParticleEffect3D` (`libs/three_d/particles_3d.hpp`); see `docs/site/src/start/3d-particles.md`. Both share their random numbers, birth times, drag, colours and expiry with `blit::ParticleEmitter` through `engine/particle_core.hpp`, so a fix there reaches 2D and 3D. A `.vfx.json` recipe works in pixels and cannot be played in 3D. The editor can start a new 3D effect from it. At the end of an effect, 2D removes all particles and 3D lets them finish.

## Official examples and the API cutover

The SDK's CMake, Visual Studio and Emscripten CI workflows all check out the separate [official examples repository](https://github.com/32blit/32blit-examples). Its `particle/particle.cpp` used `ParticleGenerator` and subclassed heap particles. An audit of all 67 C/C++ source files at upstream revision `1428fdf78214bcfaeaccbc40eefce25d0d8c8a1d` found that as the only affected example. Merely changing SDK-internal callers would not preserve these promised example builds.

Use the same preparation helper locally, **before** following the normal platform-specific configure/build instructions:

```sh
# From the SDK root; use your existing official checkout path if already cloned.
git clone https://github.com/32blit/32blit-examples.git 32blit-examples
git -C 32blit-examples checkout 1428fdf78214bcfaeaccbc40eefce25d0d8c8a1d
python ci/prepare_examples.py 32blit-examples
cmake -S 32blit-examples -B build-official-examples -D32BLIT_DIR="$PWD"
cmake --build build-official-examples --target particle
```

Add the SDL/toolchain flags required by your platform's existing instructions. For the Visual Studio `.sln` workflow, which expects its official checkout at `examples`, pass `examples` to the helper instead. Do not overwrite an existing directory of SDK-authored sample projects to create this external checkout.

`ci/prepare_examples.py` accepts only the known upstream particle-source SHA-256 after UTF-8/BOM and newline normalization, or its already-prepared replacement. It atomically replaces just that identified caller with `ci/example-migrations/particle-1428fdf.cpp`; repeat runs are harmless. Unknown upstream edits, local changes, missing files and escaping symlinks fail with a refresh diagnostic instead of silently overwriting source. The migrated file retains upstream MIT provenance/license, keeps the independent custom smoke/spark/bouncing-rain demonstrations, replaces basic rain with a genuinely bounded native emitter, and removes the unused heap-only smoke variant. No example is skipped and no compatibility alias or allocator shim is introduced. Refreshing to a changed upstream particle source requires explicitly reviewing and updating this versioned migration.

`examples/particle-gallery` rebuilds all four of that example's effects (smoke, sparks, bouncing rain, basic rain) as `.vfx.json` assets placed with `ParticleEmitter2D` in one 320×240 scene, with the floors as `Sprite` entities and the labels as a `ScreenUi`, so they can be opened and tuned in the editor. Like the original's `screen.circle`/`screen.pixel` calls, all four are disc layers. The original advances its custom effects once per rendered frame (ages in frames, integer `rand()` velocities); the assets express the same rates, lifetimes, forces and colours per second at the desktop's 60 Hz render rate, grow smoke size multiplicatively rather than from a random starting age, and resolve sparks and drops on the floor instead of letting them sink below it.
