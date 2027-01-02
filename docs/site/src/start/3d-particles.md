---
title: 3D effects
nav_title: 3D effects
order: 125
group: 3D games
summary: Make fire, explosions, magic circles and launch pads from your own pictures and meshes in the editor, place them in a 3D scene, play them from code, and know what they cost.
---

An effect file (`.vfx3d.json`) holds a whole effect: particles, pictures and meshes that grow and move, light and sound. You make it in the editor's [VFX panel](../editor/vfx.md) without code, from your own images and meshes or from a ready-made start. A `Vfx3D` component plays it.

![Fourteen ready-made effects](../images/start/3d-effect-starts.png)

For effects in a 2D game, see [Effects and particles](../editor/vfx.md#place-an-effect-in-a-2d-scene).

## Make a launch pad

1. Open a 3D scene and choose **File > New > VFX / particles...**. **3D** is chosen already.
2. Choose **Launch Pad**, and **Create**. The effect opens in the VFX panel and plays.
3. Click **Rising rings** in the timeline. Under **Colour**, change the start and end colours to green. Do the same with the other layers.
4. Click **Sparks** and raise **Particles per second**. Watch the word after **fill** above the view: sparks hardly change it.
5. Choose **Add layer... > Image** under **One that grows, moves or turns** and pick `assets/vfx/ring.png`. Set **Faces** to **A direction**, **Radius (m)** to 0.5, **Size at the end** to 4 and the end colour's opacity to 0. Now a wave runs over the ground in each round.
6. Save with <kbd>Ctrl</kbd>+<kbd>S</kbd>.
7. In the 3D view, open **Scene tools...** and choose your effect under **Add effect...**. It stands on the ground in front of you.

## Place an effect

Add `Vfx3D` to an entity with a `Transform3D`, or use **Scene tools... > Add effect...**.

| Field | Default | What it does |
| --- | --- | --- |
| `asset` | none | The `.vfx3d.json` file. |
| `playing` | true | Play the effect. It starts again each time this is turned on. Turned off, flying particles finish. |
| `copies` | 1 | How many can play at the same time, from 1 to 8, when code starts it again and again. |
| `size` | 1 | Size of the whole effect. 2 is twice as large. |
| `amount` | 1 | How many particles, from 0 to 4. |
| `speed` | 1 | How fast it plays, from 0 to 10. |
| `opacity` | 1 | How solid it is, from 0 to 1. It dims its lights too. |
| `r`, `g`, `b` | 255 | A colour multiplied with the effect's own. |
| `seed` | 1 | Start of the random numbers. Give two equal fires different seeds, so they do not move alike. |

Turn the entity to aim the effect. Only `size` makes it larger: the scale of the entity and of its parents does not count. An effect on a child of a moving entity follows it.

To hold the effects in the view still, open **View options...** and turn off **Play particles (view only)**. An effect that plays once is repeated in the view after a short pause. In the game it plays once.

### Scenes with `ParticleEmitter3D`

`ParticleEmitter3D` is the older component with five presets. It keeps working. Its **Make an effect file** button in the inspector saves what it shows as an effect file and plays that instead, so that you can change everything about it.

## Play effects from code

Give an entity a `Vfx3D` with `playing` turned off. It waits for your code:

```cpp
#include "scene_3d_game.hpp"

// Sparks and dust where a shot hits a wall. `away` points out of the wall.
void show_hit(sdk::GameScene &game, sdk::GameScene3D &game3d, sdk::Vec3D point, sdk::Vec3D away) {
  const sdk::Entity hit = game.world.find("bullet_hit");
  game3d.scene().play_effect_at(hit, point, away);
}
```

| Function | Plays the effect |
| --- | --- |
| [[sdk::Scene3D::play_effect]] | at its own entity, and follows it. |
| [[sdk::Scene3D::play_effect_at]] | at a fixed place. The effect's Y axis points along `up`. |
| [[sdk::Scene3D::play_effect_on]] | on another entity, and follows that one. |

Each returns an [[sdk::EffectPlay3D]]. Keep it to end the play with [[sdk::Scene3D::stop_effect]] or to ask [[sdk::Scene3D::effect_playing]]. A looping effect plays until you stop it.

With `copies` at 1 a second call starts the effect again from the beginning. Set `copies` to the number that can be visible at once; when all of them play, the oldest makes room. Nothing is allocated while the game runs.

You can also write the fields while the game runs. Only `asset` and `copies` need the scene to be loaded again:

```cpp
// Let a fire burn down. 1 is a full fire and 0 is out.
void set_fire(sdk::GameScene &game, float strength) {
  sdk::Vfx3D *fire = game.world.get<sdk::Vfx3D>(game.world.find("fire"));
  if(fire != nullptr) {
    fire->amount = strength;
  }
}
```

## Limits

- **Particles in a scene.** All effects of a scene together can have 512 particles at once. Every copy counts. A scene that needs more does not load, and the message tells you how many it wants. Lower the amount, the lifetime or the copies, or raise `max_particles` in [[sdk::Scene3DConfig]].
- **See-through meshes.** Together they can have 4096 triangles at once. Solid ones count as ordinary meshes of the scene.
- **Pixels.** An effect close to the camera could cover the picture many times over. Once everything together covers as many pixels as the picture has, the largest particles and the pictures that face the camera are drawn smaller. Flat pictures and meshes keep their size.

## How they look in a scene

- Meshes and cutout sprites hide the effects behind them. Where a soft dot or a puff touches a wall or the floor, it fades out softly. Your own pictures end with a line there.
- See-through pictures, meshes, particles and sprites with `blend` set to **Alpha** are drawn from back to front.
- Scene lights change only solid meshes. For smoke at night, choose darker colours in the effect or a darker `r`, `g`, `b`.
- Effects fade into `Fog3D` like everything else. Rain and snow fall in front of them.
- In a room that is not drawn (see [`Zone3D`](3d-scenes.md#zone3d-portal3d-zonemember3d)), effects are not drawn either.

## What they cost

Measured on the Miyoo Mini Plus at 1 GHz in a 320x240 picture with two render threads. It is the time one effect adds to a frame.

| Effect | Worst place to stand | 4 m away |
| --- | --- | --- |
| Shield, a see-through ball around you | 3.9 ms | 2.4 ms |
| Launch pad, standing in it | 4.7 ms | 1.3 ms |
| 23 puffs from an image | 3.5 ms | 0.8 ms |
| Shaft of light | 3.4 ms | 0.4 ms |
| Magic circle on the ground | 2.8 ms | 0.5 ms |
| Flash in front of the camera | 2.9 ms | 0.2 ms |
| Fire, smoke, steam or an explosion | 0.7 to 0.9 ms | less than 0.6 ms |
| Sparks | 0.4 ms | 0.2 ms |
| A scene without effects | nothing | nothing |

Area counts, not the number of particles: a see-through picture that fills the screen costs about 3.5 ms, and a second one behind it costs the same again. Effects are cheapest when they are small, short or far away.

Moving effects also change the picture on every frame, so `reuse_unchanged_bands` saves less while they are visible. [Reprojection](3d-reprojection.md) needs no change to your game. While frames are warped, effects are drawn after the warp, so they move smoothly and keep their shape.

## Without a scene

A game that uses [[sdk::Renderer3D]] directly has no effect files. It can play five ready-made particle effects and your own recipes with [[sdk::ParticleEffect3D]] from `particles_3d.hpp`. Link `Blit3D`; see [3D renderer](../api/three_d.md).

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
#include "particle_list_3d.hpp"
#include <vector>

// A 128x128 picture of a ring that you load or draw yourself: RGB565 pixels and their coverage.
std::vector<uint16_t> ring_pixels(128 * 128);
std::vector<uint8_t> ring_alpha(128 * 128);

// Call once, after creating the renderer. Makes room for 8 pictures.
bool prepare_ring(sdk::Renderer3D &renderer) {
  sdk::ParticleLimits3D limits;
  limits.images = 8;
  sdk::Error3D error;
  return renderer.prepare_particles(limits, error);
}

// Call in render(), before renderer.render(). Draws the ring on the ground.
void show_ring(sdk::Renderer3D &renderer, float radius) {
  sdk::ParticleImage3DValue image;
  image.picture = {ring_pixels.data(), 128, 128, ring_alpha.data()};
  image.position = {0, .02f, 0};
  image.half_width = image.half_height = radius;
  image.facing = sdk::ParticleFacing3D::Flat;
  image.glow = 200;

  sdk::ParticleList3D list;
  list.images = &image;
  list.image_count = 1;
  sdk::Error3D error;
  renderer.set_particles(list, error);
}
```

Pictures that lie flat and meshes keep their size when the camera comes close, because they would look wrong if they shrank. One that fills the screen costs as much as a full-screen sprite, so avoid several of them on top of each other.
