#include "particle.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace blit {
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
    rate_scale_ = config.rate > 0 ? double(config.rate) : 1.0;
    prepared_ = true;
    stop(true);
    return true;
  }

  float ParticleEmitter::random() {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return float(random_ >> 8) * (1.0f / 16777216.0f);
  }

  float ParticleEmitter::sample(ParticleRange r) { return r.min == r.max ? r.min : r.min + (r.max - r.min) * random(); }

  void ParticleEmitter::spawn(double born) {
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
    p.born_tick = born;
    next_expiry_ = std::min(next_expiry_, born + p.lifetime_ms * rate_scale_);
    p.pos = p.initial_pos;
    p.vel = p.initial_vel;
    p.size = p.initial_size;
    p.rotation = p.initial_rotation;
    p.color = config_.color;
  }

  void ParticleEmitter::evaluate(Particle &p, double now) const {
    p.age_ms = float((now - p.born_tick) / rate_scale_);
    const float seconds = p.age_ms * 0.001f, t = p.age_ms / p.lifetime_ms;
    if(config_.drag == 0) {
      p.vel = p.initial_vel + config_.gravity * seconds;
      p.pos = p.initial_pos + p.initial_vel * seconds + config_.gravity * (0.5f * seconds * seconds);
    } else {
      const double drag = config_.drag, time = seconds;
      const double x = drag * time, decay = std::exp(-x);
      const double travel = x < .001 ? time * (1 - x / 2 + x * x / 6 - x * x * x / 24) : -std::expm1(-x) / drag;
      const float gravity_travel = float(x < .001 ? time * time * (.5 - x / 6 + x * x / 24 - x * x * x / 120) : (time - travel) / drag);
      p.vel = p.initial_vel * float(decay) + config_.gravity * float(travel);
      p.pos = p.initial_pos + p.initial_vel * float(travel) + config_.gravity * gravity_travel;
    }
    p.size = p.initial_size * (1 + (config_.end_size - 1) * t);
    p.rotation = p.initial_rotation + p.spin * seconds;
    const auto channel = [t](uint8_t a, uint8_t b) { return uint8_t(std::clamp(std::lround(a + (float(b) - a) * t), 0l, 255l)); };
    p.color = {channel(config_.color.r, config_.end_color.r), channel(config_.color.g, config_.end_color.g),
               channel(config_.color.b, config_.end_color.b), channel(config_.color.a, config_.end_color.a)};
  }

  void ParticleEmitter::expire(double now) {
    if(now < next_expiry_) return;
    next_expiry_ = std::numeric_limits<double>::infinity();
    // Stable compaction preserves birth order for transparent sprite composition.
    size_t live = 0;
    for(size_t i = 0; i < count_; ++i)
      if(now - pool_[i].born_tick < pool_[i].lifetime_ms * rate_scale_) {
        next_expiry_ = std::min(next_expiry_, pool_[i].born_tick + pool_[i].lifetime_ms * rate_scale_);
        if(live != i) pool_[live] = pool_[i];
        ++live;
      }
    count_ = live;
  }

  void ParticleEmitter::start(uint32_t now, Vec2 origin, uint32_t seed) {
    if(!prepared_) return;
    count_ = 0;
    previous_ = now;
    elapsed_ = 0;
    next_expiry_ = std::numeric_limits<double>::infinity();
    origin_ = origin;
    random_ = seed ? seed : 0x6d2b79f5u;
    emitting_ = config_.rate > 0;
    next_birth_index_ = 1;
    for(uint32_t i = 0; i < std::min(config_.burst, config_.capacity); ++i) spawn(0);
  }

  void ParticleEmitter::update(uint32_t now) {
    if(!playing()) return;
    const uint32_t delta = now - previous_;
    if(delta > UINT32_MAX / 2) return;
    previous_ = now;
    elapsed_ += delta;
    const double now_tick = elapsed_ * rate_scale_;
    if(emitting_) {
      const double duration_tick = config_.duration_ms * rate_scale_;
      const double end = config_.duration_ms ? std::min(now_tick, duration_tick) : now_tick;
      for(;;) {
        const double born = double(next_birth_index_) * 1000.0;
        // Emission duration is half-open: a birth exactly at the end is excluded.
        if(born > end || (config_.duration_ms && born >= duration_tick)) break;
        if(count_ == config_.capacity && born < next_expiry_) {
          // Start conservatively at the expiry interval. A possible final skipped
          // birth is cheap; rounding up could otherwise discard an eligible birth.
          next_birth_index_ = std::max(next_birth_index_ + 1, uint64_t(std::floor(next_expiry_ / 1000.0)));
          continue;
        }
        expire(born);
        spawn(born);
        ++next_birth_index_;
      }
      if(config_.duration_ms && elapsed_ >= config_.duration_ms) emitting_ = false;
    }
    expire(now_tick);
    for(size_t i = 0; i < count_; ++i) evaluate(pool_[i], now_tick);
  }

  void ParticleEmitter::stop(bool clear) {
    emitting_ = false;
    if(clear) count_ = 0;
  }
}