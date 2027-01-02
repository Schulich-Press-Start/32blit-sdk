// The numbers of the ready-made effects. They do not depend on the render size, so editor code can use them.
#include "particles_3d.hpp"

#include <algorithm>

namespace sdk {
namespace {
  ParticleLayer3D flames() noexcept {
    ParticleLayer3D layer;
    layer.shape = ParticleShape3D::Puff;
    layer.burst = 8;
    layer.rate = 32;
    layer.radius = .2f;
    layer.spread = 8;
    layer.life_ms = {450, 950};
    layer.speed = {.8f, 1.5f};
    layer.size = {.17f, .26f};
    layer.end_size = .3f;
    layer.lift = .9f;
    layer.drag = .6f;
    layer.glow = .8f;
    layer.end_glow = .5f;
    layer.color = {255, 226, 150, 0};
    layer.stops[0] = {.12f, {255, 190, 84, 215}};
    layer.stops[1] = {.5f, {255, 104, 24, 185}};
    layer.stop_count = 2;
    layer.end_color = {140, 24, 8, 0};
    return layer;
  }
  ParticleLayer3D embers() noexcept {
    ParticleLayer3D layer;
    layer.shape = ParticleShape3D::Spark;
    layer.rate = 6;
    layer.radius = .2f;
    layer.spread = 22;
    layer.life_ms = {700, 1400};
    layer.speed = {1, 2};
    layer.size = {.01f, .016f};
    layer.end_size = .6f;
    layer.lift = .3f;
    layer.drag = .8f;
    layer.streak_ms = 16;
    layer.glow = 1;
    layer.end_glow = 1;
    layer.color = {255, 210, 110, 255};
    layer.end_color = {255, 70, 16, 0};
    return layer;
  }
  ParticleLayer3D smoke() noexcept {
    ParticleLayer3D layer;
    layer.shape = ParticleShape3D::Puff;
    layer.burst = 5;
    layer.rate = 9;
    layer.radius = .12f;
    layer.spread = 13;
    layer.life_ms = {2200, 3600};
    layer.speed = {.5f, .95f};
    layer.size = {.17f, .28f};
    layer.end_size = 3.2f;
    layer.lift = .12f;
    layer.drag = .3f;
    layer.color = {70, 68, 68, 0};
    layer.stops[0] = {.1f, {84, 82, 82, 190}};
    layer.stops[1] = {.55f, {118, 116, 116, 120}};
    layer.stop_count = 2;
    layer.end_color = {150, 150, 152, 0};
    return layer;
  }
  ParticleLayer3D sparks() noexcept {
    ParticleLayer3D layer;
    layer.shape = ParticleShape3D::Spark;
    layer.burst = 16;
    layer.burst_every_ms = 700;
    layer.rate = 26;
    layer.radius = .03f;
    layer.spread = 48;
    layer.life_ms = {350, 850};
    layer.speed = {1.8f, 4.2f};
    layer.size = {.012f, .02f};
    layer.end_size = .5f;
    layer.lift = -8;
    layer.drag = .5f;
    layer.streak_ms = 34;
    layer.glow = 1;
    layer.end_glow = 1;
    layer.color = {255, 250, 224, 255};
    layer.stops[0] = {.35f, {255, 190, 80, 255}};
    layer.stop_count = 1;
    layer.end_color = {255, 70, 16, 0};
    return layer;
  }
  ParticleLayer3D steam() noexcept {
    ParticleLayer3D layer;
    layer.shape = ParticleShape3D::Puff;
    layer.burst = 6;
    layer.rate = 26;
    layer.radius = .03f;
    layer.spread = 8;
    layer.life_ms = {650, 1250};
    layer.speed = {1.7f, 2.5f};
    layer.size = {.05f, .085f};
    layer.end_size = 5;
    layer.lift = .25f;
    layer.drag = 1.3f;
    layer.glow = .2f;
    layer.color = {244, 248, 255, 0};
    layer.stops[0] = {.08f, {244, 248, 255, 170}};
    layer.stops[1] = {.5f, {232, 238, 246, 80}};
    layer.stop_count = 2;
    layer.end_color = {226, 232, 240, 0};
    return layer;
  }
  ParticleLayer3D fireball() noexcept {
    ParticleLayer3D layer;
    layer.shape = ParticleShape3D::Puff;
    layer.burst = 26;
    layer.burst_every_ms = 2600;
    layer.radius = .15f;
    layer.spread = 130;
    layer.life_ms = {700, 1700};
    layer.speed = {.8f, 4.2f};
    layer.size = {.26f, .5f};
    layer.end_size = 1.9f;
    layer.lift = .5f;
    layer.drag = 3.2f;
    layer.glow = .7f;
    layer.color = {255, 252, 224, 255};
    layer.stops[0] = {.1f, {255, 206, 92, 240}};
    layer.stops[1] = {.32f, {226, 92, 24, 205}};
    layer.stops[2] = {.55f, {66, 58, 56, 150}};
    layer.stop_count = 3;
    layer.end_color = {64, 62, 62, 0};
    return layer;
  }
  ParticleLayer3D debris() noexcept {
    ParticleLayer3D layer = sparks();
    layer.burst = 26;
    layer.burst_every_ms = 2600;
    layer.rate = 0;
    layer.radius = .1f;
    layer.spread = 100;
    layer.life_ms = {500, 1200};
    layer.speed = {4, 9};
    layer.size = {.016f, .03f};
    layer.drag = 1.2f;
    return layer;
  }

  blit::ParticleColor recolored(blit::ParticleColor color, const ParticleSettings3D &settings, float at, float opacity) noexcept {
    if(settings.own_colors) {
      const auto channel = [at](uint8_t from, uint8_t to) { return blit::particle_core::blend_channel(from, to, at); };
      color.r = channel(settings.start_color.r, settings.end_color.r);
      color.g = channel(settings.start_color.g, settings.end_color.g);
      color.b = channel(settings.start_color.b, settings.end_color.b);
    }
    color.a = uint8_t(float(color.a) * opacity + .5f);
    return color;
  }
  blit::ParticleRange scaled(blit::ParticleRange range, float by) noexcept { return {range.min * by, range.max * by}; }
}

ParticleRecipe3D particle_recipe3d(const ParticleSettings3D &settings) noexcept {
  ParticleRecipe3D recipe;
  recipe.loop = settings.loop;
  switch(settings.preset) {
    case ParticlePreset3D::Smoke:
      recipe.layers[0] = smoke();
      recipe.duration_ms = 1500;
      break;
    case ParticlePreset3D::Sparks:
      recipe.layers[0] = sparks();
      recipe.duration_ms = 120;
      break;
    case ParticlePreset3D::Steam:
      recipe.layers[0] = steam();
      recipe.duration_ms = 900;
      break;
    case ParticlePreset3D::Explosion:
      recipe.layers[0] = fireball();
      recipe.layers[1] = debris();
      recipe.layer_count = 2;
      recipe.duration_ms = 1;
      break;
    default:
      recipe.layers[0] = flames();
      recipe.layers[1] = embers();
      recipe.layer_count = 2;
      recipe.duration_ms = 1200;
      break;
  }
  const auto clamped = [](float value, float low, float high) { return value >= low ? std::min(value, high) : low; };
  const float amount = clamped(settings.amount, 0, 4), size = clamped(settings.size, .01f, 100), life = clamped(settings.life, .1f, 10);
  // A larger effect also reaches further, so its shape stays the same.
  const float speed = clamped(settings.speed, 0, 10) * size, opacity = clamped(settings.opacity, 0, 1);
  for(uint32_t i = 0; i < recipe.layer_count; ++i) {
    auto &layer = recipe.layers[i];
    layer.burst = uint32_t(float(layer.burst) * amount + .5f);
    layer.rate *= amount;
    layer.radius *= size;
    layer.size = scaled(layer.size, size);
    layer.speed = scaled(layer.speed, speed);
    layer.lift *= size;
    layer.life_ms = scaled(layer.life_ms, life);
    layer.color = recolored(layer.color, settings, 0, opacity);
    layer.end_color = recolored(layer.end_color, settings, 1, opacity);
    for(uint32_t stop = 0; stop < layer.stop_count; ++stop)
      layer.stops[stop].color = recolored(layer.stops[stop].color, settings, layer.stops[stop].at, opacity);
  }
  return recipe;
}
}
