#include "particles_3d.hpp"
#include "detail/particle_draw.hpp"

#include <algorithm>
#include <cmath>

namespace sdk {
BLIT3D_VARIANT_BEGIN
namespace {
  constexpr float pi = 3.14159265f;
  constexpr uint64_t us_per_ms = 1000;
  // An emitter that fell behind by more than this, half the range of a 32-bit clock, was rewound instead.
  constexpr uint32_t rewound = UINT32_MAX / 2;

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

  // Limits are sanity bounds that keep every position finite; they are far beyond any visible effect.
  bool within(float value, float low, float high) noexcept { return value >= low && value <= high; }
  bool within(blit::ParticleRange range, float low, float high) noexcept {
    return within(range.min, low, high) && within(range.max, range.min, high);
  }
  bool valid_layer(const ParticleLayer3D &layer) noexcept {
    if(layer.shape > ParticleShape3D::Spark || layer.burst > max_particles3d || layer.burst_every_ms > 3600000 || layer.stop_count > 3) return false;
    float at = 0;
    for(uint32_t i = 0; i < layer.stop_count; ++i) {
      if(!(layer.stops[i].at > at && layer.stops[i].at < 1)) return false;
      at = layer.stops[i].at;
    }
    return within(layer.rate, 0, 1000) && within(layer.radius, 0, 1000) && within(layer.spread, 0, 180) && within(layer.life_ms, 1, 60000) &&
           within(layer.speed, 0, 1000) && within(layer.size, 0, 1000) && within(layer.end_size, 0, 100) && within(layer.lift, -1000, 1000) &&
           within(layer.drag, 0, 100) && within(layer.streak_ms, 0, 1000) && within(layer.glow, 0, 1) && within(layer.end_glow, 0, 1);
  }
  Vec3D axis(const Affine3D &pose, int column, Vec3D fallback) noexcept {
    Vec3D result{pose.m[size_t(column)], pose.m[size_t(column + 4)], pose.m[size_t(column + 8)]};
    const float length = std::sqrt(result.x * result.x + result.y * result.y + result.z * result.z);
    if(!(length > 1e-6f)) return fallback;
    return {result.x / length, result.y / length, result.z / length};
  }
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

bool valid_particle_recipe3d(const ParticleRecipe3D &recipe) noexcept {
  if(!recipe.layer_count || recipe.layer_count > max_particle_layers3d || recipe.duration_ms > 3600000) return false;
  for(uint32_t i = 0; i < recipe.layer_count; ++i) if(!valid_layer(recipe.layers[i])) return false;
  return true;
}

uint32_t particle_capacity3d(const ParticleRecipe3D &recipe) noexcept {
  float total = 0;
  for(uint32_t i = 0; i < recipe.layer_count; ++i) {
    const auto &layer = recipe.layers[i];
    const float seconds = layer.life_ms.max * .001f;
    // Bursts that overlap each other in a loop, or two single plays.
    float bursts = 2;
    if(recipe.loop && layer.burst_every_ms) bursts = std::max(bursts, std::floor(layer.life_ms.max / float(layer.burst_every_ms)) + 1);
    total += std::ceil(layer.rate * seconds) + float(layer.burst) * bursts;
  }
  return uint32_t(std::clamp(total, 1.0f, float(max_particles3d)));
}

bool ParticleEffect3D::prepare(const ParticleRecipe3D &recipe, uint32_t capacity) {
  if(!valid_particle_recipe3d(recipe) || capacity > max_particles3d) return false;
  pool_.resize(capacity ? capacity : particle_capacity3d(recipe));
  recipe_ = recipe;
  started_ = false;
  stop(true);
  return true;
}

bool ParticleEffect3D::set_recipe(const ParticleRecipe3D &recipe) noexcept {
  if(pool_.empty() || !valid_particle_recipe3d(recipe)) return false;
  const ParticleRecipe3D before = recipe_;
  recipe_ = recipe;
  // Particles of a layer that is gone have no look any more.
  const auto gone = [&](const State &state) { return state.layer >= recipe.layer_count; };
  if(recipe.layer_count < before.layer_count) count_ = size_t(std::remove_if(pool_.begin(), pool_.begin() + ptrdiff_t(count_), gone) - pool_.begin());
  if(!started_) return true;
  if(!emitting_) {
    // A single play that already ended carries on when it may loop now.
    if(recipe.loop && !before.loop) begin(elapsed_us_);
    return true;
  }
  end_us_ = recipe.loop ? UINT64_MAX : elapsed_us_ + recipe.duration_ms * us_per_ms;
  for(uint32_t i = 0; i < recipe.layer_count; ++i) {
    auto &clock = clocks_[i];
    const auto &layer = recipe.layers[i];
    const bool same = i < before.layer_count && before.layers[i].rate == layer.rate && before.layers[i].burst_every_ms == layer.burst_every_ms;
    if(same && recipe.loop == before.loop) continue;
    clock.births.start(layer.rate);
    clock.start_us = elapsed_us_;
    clock.next_burst_us = recipe.loop && layer.burst_every_ms ? elapsed_us_ + layer.burst_every_ms * us_per_ms : UINT64_MAX;
  }
  return true;
}

void ParticleEffect3D::start(uint32_t now, const Affine3D &pose, uint32_t seed, uint32_t warm_ms) noexcept {
  if(pool_.empty()) return;
  pose_ = pose;
  count_ = 0;
  dropped_ = 0;
  previous_ = now;
  elapsed_us_ = 0;
  next_expiry_us_ = UINT64_MAX;
  // Each layer has its own numbers, so their births do not influence each other.
  for(uint32_t i = 0; i < max_particle_layers3d; ++i) clocks_[i].random.seed(seed + i * 0x9e3779b9u);
  started_ = true;
  emitting_ = false;
  begin(0);
  if(warm_ms) advance(warm_ms * us_per_ms);
}

void ParticleEffect3D::begin(uint64_t at_us) noexcept {
  const bool carry_on = emitting_;
  emitting_ = true;
  end_us_ = recipe_.loop ? UINT64_MAX : at_us + recipe_.duration_ms * us_per_ms;
  for(uint32_t i = 0; i < recipe_.layer_count; ++i) {
    const auto &layer = recipe_.layers[i];
    auto &clock = clocks_[i];
    spawn_burst(i, at_us);
    if(carry_on) continue;
    clock.births.start(layer.rate);
    clock.start_us = at_us;
    clock.next_burst_us = recipe_.loop && layer.burst_every_ms ? at_us + layer.burst_every_ms * us_per_ms : UINT64_MAX;
  }
}

void ParticleEffect3D::burst() noexcept {
  if(started_) begin(elapsed_us_);
}

void ParticleEffect3D::update(uint32_t now) noexcept {
  const uint32_t delta = now - previous_;
  if(!started_ || delta > rewound) return;
  previous_ = now;
  advance(delta * us_per_ms);
}

void ParticleEffect3D::advance(uint64_t delta_us) noexcept {
  elapsed_us_ += delta_us;
  if(!playing()) return;
  if(emitting_) {
    for(uint32_t i = 0; i < recipe_.layer_count; ++i) {
      auto &clock = clocks_[i];
      const uint64_t start = clock.start_us;
      dropped_ += uint32_t(clock.births.run(elapsed_us_ - start, end_us_ == UINT64_MAX ? UINT64_MAX : end_us_ - start,
        [&] { return count_ == pool_.size() && next_expiry_us_ > start ? next_expiry_us_ - start : 0; },
        [&](uint64_t born) { expire(start + born); spawn(i, start + born); }));
      for(; clock.next_burst_us <= elapsed_us_; clock.next_burst_us += recipe_.layers[i].burst_every_ms * us_per_ms)
        spawn_burst(i, clock.next_burst_us);
    }
    emitting_ = elapsed_us_ < end_us_;
  }
  expire(elapsed_us_);
}

void ParticleEffect3D::stop(bool clear) noexcept {
  emitting_ = false;
  if(clear) count_ = 0;
}

void ParticleEffect3D::expire(uint64_t at_us) noexcept {
  if(at_us >= next_expiry_us_) next_expiry_us_ = blit::particle_core::expire(pool_.data(), count_, at_us, &State::life);
}

void ParticleEffect3D::spawn_burst(uint32_t layer, uint64_t born_us) noexcept {
  expire(born_us);
  for(uint32_t i = 0; i < recipe_.layers[layer].burst; ++i) spawn(layer, born_us);
}

void ParticleEffect3D::spawn(uint32_t index, uint64_t born_us) noexcept {
  if(count_ == pool_.size()) {
    ++dropped_;
    return;
  }
  const auto &layer = recipe_.layers[index];
  auto &random = clocks_[index].random;
  const Vec3D x = axis(pose_, 0, {1, 0, 0}), y = axis(pose_, 1, {0, 1, 0}), z = axis(pose_, 2, {0, 0, 1});
  const auto place = [&](float a, float b, float c) {
    return Vec3D{x.x * a + y.x * b + z.x * c, x.y * a + y.y * b + z.y * c, x.z * a + y.z * b + z.z * c};
  };
  auto &state = pool_[count_++];
  state.layer = uint8_t(index);
  // Evenly spread over the disc.
  const float turn = random.next() * (2 * pi), reach = std::sqrt(random.next()) * layer.radius;
  const Vec3D offset = place(std::cos(turn) * reach, 0, std::sin(turn) * reach);
  state.origin = {pose_.m[3] + offset.x, pose_.m[7] + offset.y, pose_.m[11] + offset.z};
  // Evenly spread over the cap of a sphere.
  const float around = random.next() * (2 * pi), along = 1 - random.next() * (1 - std::cos(layer.spread * (pi / 180)));
  const float speed = random.sample(layer.speed), across = std::sqrt(std::max(1 - along * along, 0.0f)) * speed;
  state.velocity = place(std::cos(around) * across, along * speed, std::sin(around) * across);
  state.size = random.sample(layer.size);
  state.life.lifetime_us = uint32_t(random.sample(layer.life_ms) * float(us_per_ms) + .5f);
  state.variant = uint8_t(random.next() * 8);
  state.life.born_us = born_us;
  next_expiry_us_ = std::min(next_expiry_us_, born_us + state.life.lifetime_us);
}

size_t ParticleEffect3D::write(Particle3DValue *output, size_t capacity) const noexcept {
  const size_t count = std::min(count_, capacity);
  for(size_t i = 0; i < count; ++i) {
    const auto &state = pool_[i];
    const auto &layer = recipe_.layers[state.layer];
    auto &particle = output[i];
    const float age_us = float(uint32_t(elapsed_us_ - state.life.born_us)), t = age_us / float(state.life.lifetime_us);
    const auto travel = blit::particle_core::travel(age_us * 1e-6f, layer.drag);
    particle.position = {state.origin.x + state.velocity.x * travel.distance,
                         state.origin.y + state.velocity.y * travel.distance + layer.lift * travel.fall,
                         state.origin.z + state.velocity.z * travel.distance};
    particle.radius = state.size * (1 + (layer.end_size - 1) * t);
    const float back = layer.streak_ms * -.001f;
    particle.streak = {state.velocity.x * travel.decay * back, (state.velocity.y * travel.decay + layer.lift * travel.distance) * back,
                       state.velocity.z * travel.decay * back};
    const auto color = blit::particle_core::color_at(layer.color, layer.end_color, layer.stops, layer.stop_count, t);
    particle.color = {color.r, color.g, color.b};
    particle.opacity = color.a;
    particle.glow = uint8_t((layer.glow + (layer.end_glow - layer.glow) * t) * 255 + .5f);
    particle.shape = layer.shape;
    particle.variant = state.variant;
  }
  return count;
}

struct ParticlePainter3D::Impl {
  particle_detail::Painter painter;
  uint32_t pixels = 0;
};
ParticlePainter3D::ParticlePainter3D() = default;
ParticlePainter3D::~ParticlePainter3D() = default;

bool ParticlePainter3D::prepare(const ParticleLimits3D &limits) {
  if(limits.particles > particle_detail::most_particles) return false;
  if(!impl_) impl_.reset(new(std::nothrow) Impl);
  if(!impl_ || !impl_->painter.reserve(limits.particles)) return false;
  impl_->pixels = limits.pixels;
  return true;
}

void ParticlePainter3D::draw(const ParticlePicture3D &picture, const Camera3DValue &camera, const Particle3DValue *particles,
                             size_t count) noexcept {
  using namespace particle_detail;
  if(!impl_ || !count || !picture.pixels || !picture.depth) return;
  const auto fog = picture.fog.enabled ? effects::make_fog(picture.fog, camera.near_plane, effects::RedBits::Low) : effects::Fog{};
  if(!impl_->painter.prepare(particles, count, camera, {picture.width, picture.height, picture.shown_width, picture.shown_height},
                             RedEnd::Low, impl_->pixels, picture.fog.enabled ? &fog : nullptr)) return;
  impl_->painter.draw_all({picture.pixels, picture.stride, picture.depth, picture.depth_stride, 0, picture.height, picture.depth_offset});
}
BLIT3D_VARIANT_END
}
