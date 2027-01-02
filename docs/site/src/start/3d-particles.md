---
title: 3D particles
nav_title: 3D particles
order: 125
group: 3D games
summary: Add fire, smoke, sparks, steam and explosions to a 3D scene in the editor, play them from code, use them without a scene, and know what they cost.
---

`ParticleEmitter3D` gives an entity a particle effect: fire, smoke, sparks, steam or an explosion. It needs no image and no mesh.

![Fire, smoke, sparks, steam and an explosion, 1.5 metres away in the top row and 8 metres away in the bottom row](../images/start/3d-particles.png)

For particles in a 2D game, see [Particles and effects](../editor/vfx.md).

## Add an effect

1. Open **Scene tools...** above the 3D view and press **Add particle effect**. A fire starts on the ground in front of you.

   To give an effect to an entity you already have, select the entity, open **Add Component** and pick **ParticleEmitter3D**. The entity needs a `Transform3D`.
2. Choose the effect in `preset`.
3. Change the other fields. The view keeps playing, so you see each change at once.

| Field | Default | What it does |
| --- | --- | --- |
| `enabled` | true | Play the effect. With `loop` off, it plays once each time this is turned on. |
| `preset` | Fire | **Fire**, **Smoke**, **Sparks**, **Steam** or **Explosion**. |
| `loop` | true | Keep going. Turned off, the effect plays once. |
| `amount` | 1 | How many particles, from 0 to 4. |
| `size` | 1 | Size of the whole effect. 2 is twice as large. |
| `speed` | 1 | How fast particles fly, from 0 to 10. |
| `life` | 1 | How long each particle lives, from 0.1 to 10. |
| `opacity` | 1 | How solid the particles are, from 0 to 1. |
| `own_colors` | false | Use your own two colours instead of the effect's. |
| `r`, `g`, `b` | 255 | The colour of new particles. |
| `end_r`, `end_g`, `end_b` | 255 | The colour they turn to. |
| `seed` | 1 | Start of the random numbers. Give two equal fires different seeds, so they do not move alike. |

Particles fly along the entity's Y axis. Turn the entity to aim a jet of steam sideways. Its scale does not matter; use `size`.

Particles that are already flying stay where they are when the entity moves. A moving torch therefore leaves a trail.

To hold the effects in the view still, open **View options...** and turn off **Play particles (view only)**. An effect that plays once is repeated in the view after a short pause, so you can see it. In the game it plays once.

## Play an explosion from code

1. Add an entity named `boom` with a `ParticleEmitter3D`.
2. Set `preset` to **Explosion** and turn off both `loop` and `enabled`. Now it waits for your code.
3. Move the entity and call [[sdk::Scene3D::burst_particles]]:

```cpp
#include "scene_3d_game.hpp"

// Blow something up at a place in the world.
void explode(sdk::GameScene &game, sdk::GameScene3D &game3d, float x, float y, float z) {
  const sdk::Entity boom = game.world.find("boom");
  sdk::Transform3D *at = game.world.get<sdk::Transform3D>(boom);
  if(at == nullptr) {
    return;
  }
  at->x = x;
  at->y = y;
  at->z = z;
  game3d.scene().burst_particles(boom);
}
```

One entity can play a second explosion somewhere else while the first one still fades. For more at the same time, use more entities.

You can also write the fields of the component while the game runs. The next update uses them:

```cpp
// Let a fire burn down. 1 is a full fire and 0 is out.
void set_fire(sdk::GameScene &game, float strength) {
  sdk::ParticleEmitter3D *fire = game.world.get<sdk::ParticleEmitter3D>(game.world.find("fire"));
  if(fire != nullptr) {
    fire->amount = strength;
  }
}
```

## Limits

- **Particles in an effect.** Each effect gets room for the particles it needs when the scene loads. If code then asks for more, for example with a higher `amount` or many bursts at once, the extra particles are left out. `dropped_particles` in [[sdk::Scene3DStats]] counts them.
- **Particles in a scene.** All effects together may need 512. A scene that needs more does not load, and the message tells you how many it wants. Lower `amount` or `life`, or raise `max_particles` in [[sdk::Scene3DConfig]].
- **Pixels.** An effect close to the camera could cover the picture many times over. Once all particles together cover as many pixels as the picture has, the largest ones are drawn smaller. Small ones, such as sparks, do not change.

## How they look in a scene

- Meshes and cutout sprites hide the particles behind them. Where a particle touches a wall or the floor, it fades out softly.
- Particles and sprites with `blend` set to **Alpha** are drawn from back to front.
- Scene lights, spot lights too, do not change particles, and particles do not light the scene. Put a point `Light3D` next to a fire if it should glow on the walls. For smoke at night, turn on `own_colors` and choose darker colours.
- Particles fade into `Fog3D` like everything else. Rain and snow fall in front of them.
- Particles do not bounce. Sparks fall through the floor and vanish there.
- In a room that is not drawn (see [`Zone3D`](3d-scenes.md#zone3d-portal3d-zonemember3d)), effects are not drawn either.

## What they cost

These are estimates for a 320x240 picture on a handheld at 1 GHz, not measurements. Measured numbers are added to `docs/3DPerformance.md` in the SDK repository.

| | Estimated CPU time per frame |
| --- | --- |
| One effect a few metres away | 0.05 to 0.2 ms |
| Smoke, steam or an explosion right in front of the camera | 0.7 to 1.2 ms |
| Scenes without an effect | nothing |

With two render threads, two cores share the drawing. If a game is too slow, lower `amount` first, then `size`. Moving particles also change the picture on every frame, so `reuse_unchanged_bands` saves less while they are visible.

[Reprojection](3d-reprojection.md) needs no change to your game. While frames are warped, particles are drawn after the warp, so they move smoothly and keep their shape. They are then drawn by one core, and always in front of **Alpha** sprites.

## Without a scene

A game that uses [[sdk::Renderer3D]] directly can play the same effects with [[sdk::ParticleEffect3D]] from `particles_3d.hpp`. Link `Blit3D`; see [3D renderer](../api/three_d.md).

```cpp
#include "particles_3d.hpp"
#include <vector>

sdk::ParticleEffect3D fire;
std::vector<sdk::Particle3DValue> particles;

// Call once, after creating the renderer. Only this allocates.
bool start_fire(sdk::Renderer3D &renderer, uint32_t now) {
  sdk::ParticleSettings3D settings;
  settings.preset = sdk::ParticlePreset3D::Fire;
  settings.size = 1.5f;
  if(!fire.prepare(sdk::particle_recipe3d(settings))) {
    return false;
  }
  particles.resize(fire.capacity());

  sdk::ParticleLimits3D limits;
  limits.particles = uint16_t(particles.size());
  sdk::Error3D error;
  if(!renderer.prepare_particles(limits, error)) {
    return false;
  }

  sdk::Transform3DValue place;
  place.position = {0, 0, -3};
  fire.start(now, sdk::affine3d(place));
  return true;
}

// Call in update().
void update_fire(uint32_t now) {
  fire.update(now);
}

// Call in render(), before renderer.render().
void show_fire(sdk::Renderer3D &renderer) {
  const size_t count = fire.write(particles.data(), particles.size());
  sdk::Error3D error;
  renderer.set_particles(particles.data(), count, error);
}
```

`burst()` plays the effect once more, `stop()` lets it run out, and `set_pose()` moves it. For more than one effect, write them all into one list, one after the other, and give the whole list to `set_particles()`.

For an effect of your own, fill in an [[sdk::ParticleRecipe3D]], or change one that [[sdk::particle_recipe3d]] returns. It has up to two layers, such as flames and embers. Each layer has its own shape, number, speed, size, colours and weight. Particles can start in a disc, a ring, a box or a ball, fly in any direction or away from the middle, swing like leaves, come to rest on the ground and move along with the emitter.

### See-through pictures and meshes

`set_particles()` also takes an [[sdk::ParticleList3D]] from `particle_list_3d.hpp`. Next to particles it holds:

- **Pictures** ([[sdk::ParticleImage3DValue]]) that face the camera, stand upright, lie flat or stretch along a direction: a flash, a magic circle, a shockwave.
- **Meshes** ([[sdk::ParticleMesh3DValue]]) that you can see through: a shield, a band of light. They are not lit.

Both have a `glow` from 0 (covers what is behind it) to 255 (only adds light). Everything in the list is sorted by distance, hidden by scenery and faded by fog. Nothing is copied except the values, so keep the pixels and vertices as long as they are drawn.

```cpp
// While loading: room for 8 pictures.
sdk::ParticleLimits3D limits;
limits.images = 8;
renderer.prepare_particles(limits, error);

// In render(): a ring on the ground. `ring` holds 128x128 RGB565 pixels and their coverage.
sdk::ParticleImage3DValue image;
image.picture = {ring.pixels.data(), 128, 128, ring.alpha.data()};
image.position = {0, .02f, 0};
image.half_width = image.half_height = radius;
image.facing = sdk::ParticleFacing3D::Flat;
image.glow = 200;
sdk::ParticleList3D list;
list.images = &image;
list.image_count = 1;
renderer.set_particles(list, error);
```

Pictures that lie flat and meshes keep their size when the camera comes close, because they would look wrong if they shrank. One that fills the screen costs as much as a full-screen sprite, so avoid several of them on top of each other.
