---
title: Particles
order: 20
summary: ParticleEmitter and ParticleConfig for 2D particle effects.
---

[[ParticleEmitter]] runs a bounded 2D particle simulation from a recipe, [[ParticleConfig]]. The emitter only simulates: it gives you an array of [[Particle]] values (position, size, rotation, colour) and you draw them. Include `32blit.hpp`.

Editor projects usually do not use the emitter directly. A `.vfx.json` effect with a particle layer, placed with the `ParticleEmitter2D` scene component or played with [[sdk::Vfx]], uses the same simulation and draws it for you. See the [Game scene](game_scene.md) module.

## Using an emitter

1. Fill a [[ParticleConfig]]. Every field has a default; units are pixels, seconds for velocities and forces, milliseconds for times, and radians for angles.
2. Call [[ParticleEmitter::prepare]] once, outside the frame loop. It copies and checks the recipe and allocates the particle pool.
3. Call [[ParticleEmitter::start]] when the effect should begin, then [[ParticleEmitter::update]] every update with the current time.
4. Draw the first [[ParticleEmitter::active_count]] entries of [[ParticleEmitter::particles]].

```cpp
blit::ParticleEmitter sparks;

bool prepare_sparks() {
  blit::ParticleConfig recipe;
  recipe.capacity = 96;
  recipe.burst = 12;
  recipe.rate = 20;            // particles per second after the burst
  recipe.duration_ms = 800;    // 0 would emit until stop()
  recipe.shape = blit::ParticleShape::Circle;
  recipe.radius = 3;
  recipe.lifetime_ms = {300, 600};
  recipe.speed = {15, 30};
  recipe.gravity = blit::Vec2(0, 40);
  recipe.end_size = 0;
  recipe.end_color = {255, 180, 80, 0};
  return sparks.prepare(recipe);
}

void start_sparks(uint32_t time, blit::Vec2 position) {
  sparks.start(time, position, 42);
}

void update_sparks(uint32_t time) {
  sparks.update(time);
}

void draw_sparks() {
  for (size_t i = 0; i < sparks.active_count(); i++) {
    const blit::Particle &particle = sparks.particles()[i];
    blit::screen.pen = blit::Pen(particle.color.r, particle.color.g, particle.color.b, particle.color.a);
    blit::screen.circle(blit::Point(int(particle.pos.x), int(particle.pos.y)), int(particle.size));
  }
}
```

## Behaviour

- **Allocation.** [[ParticleEmitter::prepare]] and [[ParticleEmitter::reserve]] are the only calls that allocate. `start`, `update`, `set_origin` and `stop` never do. Call `reserve` with the largest capacity you will need, and later recipes that fit will not allocate either.
- **Invalid recipes.** `prepare` checks the recipe with [[valid_particle_config]]. An invalid recipe (a non-finite number, an inverted range or a value outside its limit) returns `false` and leaves the emitter unchanged.
- **Repeatable results.** The same seed, recipe and sequence of update times produce the same particles. Seed 0 is allowed and is also repeatable.
- **Timing.** `start` clears the pool and emits the burst. Continuous births begin one rate interval later and stop at `duration_ms`. A particle disappears when its age reaches its lifetime. Motion under gravity, drag and wind is computed exactly from each particle's birth, so the result does not depend on how often you call `update`.
- **Full pool.** When the pool is full, new births are dropped. Visible particles are never replaced.
- **Stopping.** [[ParticleEmitter::stop]] stops births and lets live particles finish; `stop(true)` removes them at once. [[ParticleEmitter::playing]] stays true until the last particle has gone.
- **Moving the source.** [[ParticleEmitter::set_origin]] moves where future particles are born. Particles already alive stay where they are.
- **Clock wrap.** Times may wrap at `UINT32_MAX`. An update time more than about 24 days behind the previous one is ignored.

## Recipe limits

| Field | Default | Limit |
| --- | --- | --- |
| `capacity` | 128 | 1 to 65536 live particles |
| `burst` | 16 | 0 to 65536 |
| `rate` | 0 | 0 to 10000 per second |
| `duration_ms` | 0 | 0 to 3600000; 0 emits until stopped |
| `lifetime_ms` | 500 to 1000 | 1 to 3600000 |
| `speed` | 0 | 0 to 100000 pixels per second |
| `drag` | 0 | 0 to 1000 |
| `size`, `end_size` | 1 | 0 to 1024 |
| `color_stops` | none | Up to 4, with `at` strictly increasing between 0 and 1 |
| `wind.period_ms` | 0 (off) | 1 to 60000 |
| `ground.blocks` | none | Up to 4 |

## Wind, ground and colour stops

These optional fields reproduce effects such as drifting smoke and bouncing rain:

- [[ParticleWind]] is a gust shared by every particle: an acceleration of `amplitude * sin(2 pi (t + phase_ms) / period_ms)` on the emitter's clock.
- [[ParticleGround]] is a floor `y` pixels below each particle's birth point, optionally raised by up to four [[ParticleGroundBlock]] sections. Particles bounce with a `restitution` fraction of their speed, and slow rebounds come to rest and slide. A block's top is a floor and its sides are walls: a particle that reaches a side stops moving sideways instead of stepping up onto the block.
- [[ParticleColorStop]] entries add up to four intermediate colours between `color` and `end_color`.

> Note: Ground contacts are tested only at update times. A particle that enters and leaves a block's side between two updates is not caught, so with ground blocks only the same update sequence replays exactly.
