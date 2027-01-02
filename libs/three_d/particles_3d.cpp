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

  // Limits are sanity bounds that keep every position finite; they are far beyond any visible effect.
  bool within(float value, float low, float high) noexcept { return value >= low && value <= high; }
  bool within(blit::ParticleRange range, float low, float high) noexcept {
    return within(range.min, low, high) && within(range.max, range.min, high);
  }
  float length(Vec3D v) noexcept { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
  bool valid_layer(const ParticleLayer3D &layer) noexcept {
    if(layer.shape > ParticleShape3D::Spark || layer.spawn > ParticleSpawn3D::Sphere || (layer.land && layer.follow) || layer.burst > max_particles3d || layer.burst_every_ms > 3600000 || layer.stop_count > 3) return false;
    float at = 0;
    for(uint32_t i = 0; i < layer.stop_count; ++i) {
      if(!(layer.stops[i].at > at && layer.stops[i].at < 1)) return false;
      at = layer.stops[i].at;
    }
    const auto &way = layer.direction;
    if(!within(way.x, -1000, 1000) || !within(way.y, -1000, 1000) || !within(way.z, -1000, 1000) || !(length(way) > 1e-3f)) return false;
    if(!within(layer.box.x, 0, 1000) || !within(layer.box.y, 0, 1000) || !within(layer.box.z, 0, 1000)) return false;
    if(!within(layer.push_x, -1000, 1000) || !within(layer.push_z, -1000, 1000) || !(layer.middle_size <= 100) ||
       !within(layer.rotation, -36000, 36000) || !within(layer.spin, -36000, 36000) || !within(layer.sway, 0, 100) ||
       !within(layer.sway_ms, 1, 60000)) return false;
    return within(layer.rate, 0, 1000) && within(layer.radius, 0, 1000) && within(layer.spread, 0, 180) && within(layer.life_ms, 1, 60000) &&
           within(layer.speed, 0, 1000) && within(layer.size, 0, 1000) && within(layer.end_size, 0, 100) && within(layer.lift, -1000, 1000) &&
           within(layer.drag, 0, 100) && within(layer.streak_ms, 0, 1000) && within(layer.glow, 0, 1) && within(layer.end_glow, 0, 1);
  }
  Vec3D axis(const Affine3D &pose, int column, Vec3D fallback) noexcept {
    Vec3D result{pose.m[size_t(column)], pose.m[size_t(column + 4)], pose.m[size_t(column + 8)]};
    const float size = length(result);
    if(!(size > 1e-6f)) return fallback;
    return {result.x / size, result.y / size, result.z / size};
  }
  // The emitter's axes without its scale.
  struct Axes {
    explicit Axes(const Affine3D &pose) noexcept : x(axis(pose, 0, {1, 0, 0})), y(axis(pose, 1, {0, 1, 0})), z(axis(pose, 2, {0, 0, 1})) {}
    Vec3D x, y, z;
    Vec3D place(Vec3D v) const noexcept {
      return {x.x * v.x + y.x * v.y + z.x * v.z, x.y * v.x + y.y * v.y + z.y * v.z, x.z * v.x + y.z * v.y + z.z * v.z};
    }
  };
  // Turns a direction around the y axis into one around `way`, which has length 1.
  Vec3D aim(Vec3D v, Vec3D way) noexcept {
    if(way.x == 0 && way.z == 0 && way.y > 0) return v;
    Vec3D right = std::fabs(way.y) < .9f ? Vec3D{-way.z, 0, way.x} : Vec3D{0, way.z, -way.y};
    const float size = length(right);
    right = {right.x / size, right.y / size, right.z / size};
    const Vec3D ahead{right.y * way.z - right.z * way.y, right.z * way.x - right.x * way.z, right.x * way.y - right.y * way.x};
    return {right.x * v.x + way.x * v.y + ahead.x * v.z, right.y * v.x + way.y * v.y + ahead.y * v.z, right.z * v.x + way.z * v.y + ahead.z * v.z};
  }
  // Age at which a particle `height` above the ground reaches it, or UINT32_MAX if it lives no longer than that.
  uint32_t landing_us(float height, float rise, float lift, float drag, uint32_t lifetime_us) noexcept {
    const auto above = [&](float seconds) {
      const auto travel = blit::particle_core::travel(seconds, drag);
      return height + rise * travel.distance + lift * travel.fall;
    };
    float low = 0, high = float(lifetime_us) * 1e-6f, over = above(high);
    if(over >= 0) return UINT32_MAX;
    // Newton's steps from the late side, kept inside the part that still holds the landing.
    float at = high;
    for(int i = 0; i < 12 && high - low > 1e-4f; ++i) {
      const auto travel = blit::particle_core::travel(at, drag);
      const float speed = rise * travel.decay + lift * travel.distance;
      const float next = speed < 0 ? at - over / speed : low;
      at = next > low && next < high ? next : (low + high) * .5f;
      over = above(at);
      if(std::fabs(over) < 5e-4f) break;
      (over >= 0 ? low : high) = at;
    }
    return uint32_t(at * 1e6f);
  }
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
    const bool known = i < before.layer_count && recipe.loop == before.loop;
    if(!known || before.layers[i].rate != layer.rate) {
      // The next particle is as near as it was, so a rate that changes all the time still gives births.
      const float progress = known ? clock.births.progress(elapsed_us_ - clock.start_us) : 0;
      clock.births.start(layer.rate);
      const uint64_t waited = layer.rate > 0 ? uint64_t(progress * 1e6f / layer.rate) : 0;
      clock.start_us = elapsed_us_ - std::min(waited, elapsed_us_);
    }
    if(known && before.layers[i].burst_every_ms == layer.burst_every_ms) continue;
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
  auto &state = pool_[count_++];
  state.layer = uint8_t(index);
  Vec3D offset;
  if(layer.spawn == ParticleSpawn3D::Box) {
    const auto side = [&random](float half) { return (random.next() * 2 - 1) * half; };
    offset.x = side(layer.box.x);
    offset.y = side(layer.box.y);
    offset.z = side(layer.box.z);
  } else {
    const float turn = random.next() * (2 * pi);
    if(layer.spawn == ParticleSpawn3D::Sphere) {
      const float height = random.next() * 2 - 1, reach = std::cbrt(random.next()) * layer.radius, across = std::sqrt(1 - height * height) * reach;
      offset = {std::cos(turn) * across, height * reach, std::sin(turn) * across};
    } else {
      // Evenly spread over the disc.
      const float reach = layer.spawn == ParticleSpawn3D::Ring ? layer.radius : std::sqrt(random.next()) * layer.radius;
      offset = {std::cos(turn) * reach, 0, std::sin(turn) * reach};
    }
  }
  Vec3D way = layer.direction;
  float size = length(way);
  if(layer.outward) {
    const float reach = length(offset);
    if(reach > 1e-6f) {
      way = offset;
      size = reach;
    }
  }
  way = {way.x / size, way.y / size, way.z / size};
  // Evenly spread over the cap of a sphere.
  const float around = random.next() * (2 * pi), along = 1 - random.next() * (1 - std::cos(layer.spread * (pi / 180)));
  const float speed = random.sample(layer.speed), across = std::sqrt(std::max(1 - along * along, 0.0f)) * speed;
  state.velocity = aim({std::cos(around) * across, along * speed, std::sin(around) * across}, way);
  state.origin = offset;
  if(!layer.follow) {
    const Axes axes(pose_);
    offset = axes.place(offset);
    state.origin = {pose_.m[3] + offset.x * scale_, pose_.m[7] + offset.y * scale_, pose_.m[11] + offset.z * scale_};
    state.velocity = axes.place(state.velocity);
  }
  state.size = random.sample(layer.size);
  state.scale = scale_;
  state.life.lifetime_us = uint32_t(random.sample(layer.life_ms) * float(us_per_ms) + .5f);
  state.variant = uint8_t(random.next() * 8);
  state.rotation = random.sample(layer.rotation);
  state.spin = random.sample(layer.spin);
  state.look = 0;
  if(state.spin != 0 || state.rotation != 0 || layer.sway > 0) {
    random.next();
    state.look = random.bits();
  }
  state.land_us = layer.land ? landing_us((state.origin.y - pose_.m[7]) / scale_, state.velocity.y, layer.lift, layer.drag, state.life.lifetime_us) : UINT32_MAX;
  state.life.born_us = born_us;
  next_expiry_us_ = std::min(next_expiry_us_, born_us + state.life.lifetime_us);
}

ParticleState3D ParticleEffect3D::particle(size_t index, const Affine3D &pose) const noexcept {
  const auto &state = pool_[index];
  const auto &layer = recipe_.layers[state.layer];
  ParticleState3D result;
  auto &particle = result.value;
  const auto age = uint32_t(elapsed_us_ - state.life.born_us);
  const float t = float(age) / float(state.life.lifetime_us);
  // A particle that landed keeps the place and angle it had then.
  const bool landed = age >= state.land_us;
  const float seconds = float(landed ? state.land_us : age) * 1e-6f;
  const auto travel = blit::particle_core::travel(seconds, layer.drag);
  Vec3D origin = state.origin, velocity = state.velocity;
  const float size = layer.follow ? scale_ : state.scale;
  if(layer.follow) {
    const Axes axes(pose);
    origin = axes.place(origin);
    origin = {origin.x * size + pose.m[3], origin.y * size + pose.m[7], origin.z * size + pose.m[11]};
    velocity = axes.place(velocity);
  }
  velocity = {velocity.x * size, velocity.y * size, velocity.z * size};
  const float push_x = layer.push_x * size, lift = layer.lift * size, push_z = layer.push_z * size;
  particle.position = {origin.x + velocity.x * travel.distance + push_x * travel.fall,
                       origin.y + velocity.y * travel.distance + lift * travel.fall,
                       origin.z + velocity.z * travel.distance + push_z * travel.fall};
  if(layer.sway > 0) {
    // Starts at the place of birth, in its own direction and at its own point of the swing.
    const float way = float(state.look & 1023) * (2 * pi / 1024), from = float(state.look >> 10 & 1023) * (2 * pi / 1024);
    const float swing = (std::sin(from + seconds * (2000 * pi) / layer.sway_ms) - std::sin(from)) * layer.sway * size;
    particle.position.x += std::cos(way) * swing;
    particle.position.z += std::sin(way) * swing;
  }
  float scale = 1 + (layer.end_size - 1) * t;
  if(layer.middle_size >= 0) scale = t < .5f ? 1 + (layer.middle_size - 1) * (2 * t) : layer.middle_size + (layer.end_size - layer.middle_size) * (2 * t - 1);
  particle.radius = state.size * scale * size;
  if(!landed) result.velocity = {velocity.x * travel.decay + push_x * travel.distance, velocity.y * travel.decay + lift * travel.distance,
                                 velocity.z * travel.decay + push_z * travel.distance};
  const float back = layer.streak_ms * -.001f;
  particle.streak = {result.velocity.x * back, result.velocity.y * back, result.velocity.z * back};
  const auto color = blit::particle_core::color_at(layer.color, layer.end_color, layer.stops, layer.stop_count, t);
  particle.color = {color.r, color.g, color.b};
  particle.opacity = color.a;
  particle.glow = uint8_t((layer.glow + (layer.end_glow - layer.glow) * t) * 255 + .5f);
  particle.shape = layer.shape;
  particle.variant = state.variant;
  result.turn = state.rotation + state.spin * seconds;
  if(state.look) {
    const float height = float(state.look >> 20 & 1023) * (2.0f / 1023) - 1, around = float(state.look & 1023) * (2 * pi / 1024);
    const float across = std::sqrt(std::max(1 - height * height, 0.0f));
    result.tumble = {std::cos(around) * across, height, std::sin(around) * across};
  }
  result.age_ms = age / uint32_t(us_per_ms);
  result.layer = state.layer;
  return result;
}

size_t ParticleEffect3D::write(Particle3DValue *output, size_t capacity) const noexcept {
  const size_t count = std::min(count_, capacity);
  for(size_t i = 0; i < count; ++i) output[i] = particle(i).value;
  return count;
}

struct ParticlePainter3D::Impl {
  particle_detail::Painter painter;
  uint32_t pixels = 0;
};
ParticlePainter3D::ParticlePainter3D() = default;
ParticlePainter3D::~ParticlePainter3D() = default;

bool ParticlePainter3D::prepare(const ParticleLimits3D &limits) {
  if(limits.particles > particle_detail::most_particles || limits.images > 1024 || limits.meshes > 1024 || limits.mesh_triangles > 4096) return false;
  if(!impl_) impl_.reset(new(std::nothrow) Impl);
  if(!impl_ || !impl_->painter.reserve(limits.particles, limits.images, limits.meshes, limits.mesh_triangles)) return false;
  impl_->pixels = limits.pixels;
  return true;
}

void ParticlePainter3D::draw(const ParticlePicture3D &picture, const Camera3DValue &camera, const Particle3DValue *particles,
                             size_t count) noexcept {
  ParticleList3D list;
  list.particles = particles;
  list.particle_count = count;
  draw(picture, camera, list);
}
void ParticlePainter3D::draw(const ParticlePicture3D &picture, const Camera3DValue &camera, const ParticleList3D &list) noexcept {
  using namespace particle_detail;
  if(!impl_ || !picture.pixels || !picture.depth) return;
  const auto fog = picture.fog.enabled ? effects::make_fog(picture.fog, camera.near_plane, effects::RedBits::Low) : effects::Fog{};
  if(!impl_->painter.prepare(list, camera, {picture.width, picture.height, picture.shown_width, picture.shown_height},
                             RedEnd::Low, impl_->pixels, picture.fog.enabled ? &fog : nullptr)) return;
  impl_->painter.draw_all({picture.pixels, picture.stride, picture.depth, picture.depth_stride, 0, picture.height, picture.depth_offset},
                          0, impl_->painter.first_held());
}
void ParticlePainter3D::draw_held(const ParticlePicture3D &picture) noexcept {
  if(!impl_ || !picture.pixels) return;
  // Without anything that could hide them, every row reads the same empty one.
  static constexpr uint16_t open[1024] = {};
  const auto *depth = picture.held_depth ? picture.held_depth : open;
  impl_->painter.draw_all({picture.pixels, picture.stride, depth, picture.held_depth ? picture.held_stride : 0, 0, picture.height, 0},
                          impl_->painter.first_held(), impl_->painter.size());
}
BLIT3D_VARIANT_END
}
