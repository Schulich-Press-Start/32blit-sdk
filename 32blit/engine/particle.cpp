#include "particle.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace blit {
  namespace {
    // Linear blend of one colour channel at t in [0, 1], rounded to nearest.
    uint8_t blend_channel(uint8_t from, uint8_t to, float t) {
      const float value = std::clamp(from + (float(to) - from) * t, 0.0f, 255.0f);
      return uint8_t(value + 0.5f);
    }
  }

  // Limits are sanity bounds, not tuning: 65536 particles is about 4 MiB of pool, one hour (3,600,000 ms)
  // keeps lifetimes in 32-bit microseconds, 100,000 px/s or rad/s and 1024 px sizes are far beyond any
  // screen, and all of them keep the float maths in evaluate() finite.
  bool valid_particle_config(const ParticleConfig &c) {
    const auto finite = [](float v, float min, float max) { return std::isfinite(v) && v >= min && v <= max; };
    const auto range = [&](ParticleRange r, float min, float max) { return finite(r.min, min, max) && finite(r.max, r.min, max); };
    return c.capacity >= 1 && c.capacity <= 65536 && c.burst <= 65536 && c.duration_ms <= 3600000 &&
      (c.shape == ParticleShape::Point || c.shape == ParticleShape::Circle || c.shape == ParticleShape::Rectangle) &&
      finite(c.radius, 0, 32768) && finite(c.half_extents.x, 0, 32768) && finite(c.half_extents.y, 0, 32768) &&
      finite(c.rate, 0, 10000) && range(c.lifetime_ms, 1, 3600000) && range(c.speed, 0, 100000) &&
      range(c.direction, -100000, 100000) && finite(c.gravity.x, -100000, 100000) && finite(c.gravity.y, -100000, 100000) &&
      finite(c.drag, 0, 1000) && range(c.size, 0, 1024) && finite(c.end_size, 0, 1024) &&
      range(c.rotation, -100000, 100000) && range(c.angular_velocity, -100000, 100000);
  }

  bool ParticleEmitter::reserve(uint32_t capacity) {
    if(capacity < 1 || capacity > 65536) return false;
    if(capacity > pool_.size()) pool_.resize(capacity);
    return true;
  }

  bool ParticleEmitter::prepare(const ParticleConfig &config) {
    if(!valid_particle_config(config)) return false;
    // Growing is preparation-only; recipe rebinding within reserved storage does not allocate.
    reserve(config.capacity);
    config_ = config;
    rate_mhz_ = uint64_t(config.rate * 1000.0f + 0.5f);
    prepared_ = true;
    stop(true);
    return true;
  }

  // xorshift32 (Marsaglia's 13/17/5 triple): a full-period generator with no tables, so a seed replays
  // exactly on every platform. The top 24 bits fill a float mantissa, giving a value in [0, 1).
  float ParticleEmitter::random() {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return float(random_ >> 8) * (1.0f / 16777216.0f);
  }

  float ParticleEmitter::sample(ParticleRange r) { return r.min == r.max ? r.min : r.min + (r.max - r.min) * random(); }

  uint64_t ParticleEmitter::birth_us(uint64_t index) const {
    // Rounded up, so a birth never happens before its exact time.
    return (index * 1000000000u + rate_mhz_ - 1) / rate_mhz_;
  }

  void ParticleEmitter::spawn(uint64_t born_us) {
    // Full pools drop births, never replace live particles or queue a later catch-up burst.
    if(count_ == config_.capacity) return;
    auto &p = pool_[count_++];
    p = Particle{};
    p.initial_pos = origin_;
    if(config_.shape == ParticleShape::Circle) {
      const float angle = random() * 6.28318530718f;
      const float radius = std::sqrt(random()) * config_.radius;
      p.initial_pos += Vec2(std::cos(angle), std::sin(angle)) * radius;
    } else if(config_.shape == ParticleShape::Rectangle) {
      p.initial_pos += Vec2((random() * 2 - 1) * config_.half_extents.x, (random() * 2 - 1) * config_.half_extents.y);
    }
    const float speed = sample(config_.speed);
    if(speed > 0) {
      const float direction = sample(config_.direction);
      p.initial_vel = Vec2(std::cos(direction), std::sin(direction)) * speed;
    }
    p.lifetime_ms = sample(config_.lifetime_ms);
    p.initial_size = sample(config_.size);
    p.initial_rotation = sample(config_.rotation);
    p.spin = sample(config_.angular_velocity);
    p.born_us = born_us;
    // Lifetimes are at most 3,600,000 ms (valid_particle_config), which fits in 32-bit microseconds.
    p.lifetime_us = uint32_t(p.lifetime_ms * 1000.0f + 0.5f);
    next_expiry_us_ = std::min(next_expiry_us_, born_us + p.lifetime_us);
    p.pos = p.initial_pos;
    p.vel = p.initial_vel;
    p.size = p.initial_size;
    p.rotation = p.initial_rotation;
    p.color = config_.color;
  }

  void ParticleEmitter::evaluate(Particle &p, uint64_t now_us) const {
    // Divided, not multiplied by 0.001f, so whole milliseconds stay exact.
    const float age_us = float(uint32_t(now_us - p.born_us));
    p.age_ms = age_us / 1000.0f;
    const float seconds = age_us / 1000000.0f, t = p.age_ms / p.lifetime_ms;
    if(config_.drag == 0) {
      p.vel = p.initial_vel + config_.gravity * seconds;
      p.pos = p.initial_pos + p.initial_vel * seconds + config_.gravity * (0.5f * seconds * seconds);
    } else {
      const float drag = config_.drag, x = drag * seconds;
      // For small x the series replace expm1 and (seconds - travel), which lose precision to cancellation
      // in float; the dropped terms are below float precision there.
      float travel, gravity_travel;
      if(x < 0.01f) {
        travel = seconds * (1 - x / 2 + x * x / 6 - x * x * x / 24);
        gravity_travel = seconds * seconds * (0.5f - x / 6 + x * x / 24 - x * x * x / 120);
      } else {
        travel = -std::expm1(-x) / drag;
        gravity_travel = (seconds - travel) / drag;
      }
      p.vel = p.initial_vel * std::exp(-x) + config_.gravity * travel;
      p.pos = p.initial_pos + p.initial_vel * travel + config_.gravity * gravity_travel;
    }
    p.size = p.initial_size * (1 + (config_.end_size - 1) * t);
    p.rotation = p.initial_rotation + p.spin * seconds;
    p.color = {blend_channel(config_.color.r, config_.end_color.r, t), blend_channel(config_.color.g, config_.end_color.g, t),
               blend_channel(config_.color.b, config_.end_color.b, t), blend_channel(config_.color.a, config_.end_color.a, t)};
  }

  void ParticleEmitter::expire(uint64_t now_us) {
    if(now_us < next_expiry_us_) return;
    next_expiry_us_ = UINT64_MAX;
    // Stable compaction preserves birth order for transparent sprite composition.
    size_t live = 0;
    for(size_t i = 0; i < count_; ++i)
      if(now_us - pool_[i].born_us < pool_[i].lifetime_us) {
        next_expiry_us_ = std::min(next_expiry_us_, pool_[i].born_us + pool_[i].lifetime_us);
        if(live != i) pool_[live] = pool_[i];
        ++live;
      }
    count_ = live;
  }

  void ParticleEmitter::start(uint32_t now, Vec2 origin, uint32_t seed) {
    if(!prepared_) return;
    count_ = 0;
    previous_ = now;
    elapsed_us_ = 0;
    next_expiry_us_ = UINT64_MAX;
    origin_ = origin;
    random_ = seed ? seed : 0x6d2b79f5u;
    emitting_ = rate_mhz_ > 0;
    next_birth_index_ = 1;
    for(uint32_t i = 0; i < std::min(config_.burst, config_.capacity); ++i) spawn(0);
  }

  void ParticleEmitter::update(uint32_t now) {
    if(!playing()) return;
    const uint32_t delta = now - previous_;
    if(delta > UINT32_MAX / 2) return;
    previous_ = now;
    elapsed_us_ += uint64_t(delta) * 1000u;
    const uint64_t duration_us = uint64_t(config_.duration_ms) * 1000u;
    if(emitting_) {
      for(;;) {
        const uint64_t born = birth_us(next_birth_index_);
        // Emission duration is half-open: a birth exactly at the end is excluded.
        if(born > elapsed_us_ || (config_.duration_ms && born >= duration_us)) break;
        if(count_ == config_.capacity && born < next_expiry_us_) {
          // Start conservatively at the expiry interval. A possible final skipped
          // birth is cheap; rounding up could otherwise discard an eligible birth.
          next_birth_index_ = std::max(next_birth_index_ + 1, next_expiry_us_ * rate_mhz_ / 1000000000u);
          continue;
        }
        expire(born);
        spawn(born);
        ++next_birth_index_;
      }
      if(config_.duration_ms && elapsed_us_ >= duration_us) emitting_ = false;
    }
    expire(elapsed_us_);
    for(size_t i = 0; i < count_; ++i) evaluate(pool_[i], elapsed_us_);
  }

  void ParticleEmitter::stop(bool clear) {
    emitting_ = false;
    if(clear) count_ = 0;
  }
}
