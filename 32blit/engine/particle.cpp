#include "particle.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace blit {
  namespace {
    // A rebound slower than this (px/s) under downward gravity comes to rest, which ends the otherwise
    // endless series of ever shorter hops.
    constexpr float rest_speed = 1.0f;
    // Contacts handled per particle per update. Only a long pause over very many hops reaches it; the rest
    // are then handled on the next update.
    constexpr unsigned contact_limit = 16;

    // A per-particle stream (lowbias32 over a Weyl sequence): every contact draws from its own particle's
    // stream, so outcomes do not depend on how births and contacts interleave between updates.
    uint32_t next_contact_random(uint32_t x) {
      x += 0x9e3779b9u;
      x ^= x >> 16; x *= 0x7feb352du;
      x ^= x >> 15; x *= 0x846ca68bu;
      x ^= x >> 16;
      return x;
    }

    float pick(ParticleRange r, uint32_t bits) {
      return r.min == r.max ? r.min : r.min + (r.max - r.min) * (float(bits >> 8) * (1.0f / 16777216.0f));
    }
  }

  // Limits are sanity bounds, not tuning: 65536 particles is about 6 MiB of pool, one hour (3,600,000 ms)
  // keeps lifetimes in 32-bit microseconds, 100,000 px/s or rad/s and 1024 px sizes are far beyond any
  // screen, and all of them keep the float maths in evaluate() finite. A wind period of at most a minute
  // keeps its closed form free of float cancellation.
  bool valid_particle_config(const ParticleConfig &c) {
    const auto finite = [](float v, float min, float max) { return std::isfinite(v) && v >= min && v <= max; };
    const auto range = [&](ParticleRange r, float min, float max) { return finite(r.min, min, max) && finite(r.max, r.min, max); };
    if(c.color_stop_count > 4 || c.ground.block_count > 4) return false;
    float previous_stop = 0;
    for(uint32_t i = 0; i < c.color_stop_count; ++i) {
      const float at = c.color_stops[i].at;
      if(!std::isfinite(at) || at <= previous_stop || at >= 1) return false;
      previous_stop = at;
    }
    for(uint32_t i = 0; i < c.ground.block_count; ++i) {
      const auto &block = c.ground.blocks[i];
      if(!finite(block.left, -100000, 100000) || !finite(block.right, block.left, 100000) || !finite(block.top, -100000, 100000))
        return false;
    }
    return c.capacity >= 1 && c.capacity <= 65536 && c.burst <= 65536 && c.duration_ms <= 3600000 &&
      (c.shape == ParticleShape::Point || c.shape == ParticleShape::Circle || c.shape == ParticleShape::Rectangle) &&
      finite(c.radius, 0, 32768) && finite(c.half_extents.x, 0, 32768) && finite(c.half_extents.y, 0, 32768) &&
      finite(c.rate, 0, 10000) && range(c.lifetime_ms, 1, 3600000) && range(c.speed, 0, 100000) &&
      range(c.direction, -100000, 100000) && range(c.velocity_x, -100000, 100000) && range(c.velocity_y, -100000, 100000) &&
      finite(c.gravity.x, -100000, 100000) && finite(c.gravity.y, -100000, 100000) &&
      finite(c.drag, 0, 1000) && range(c.size, 0, 1024) && finite(c.end_size, 0, 1024) &&
      range(c.rotation, -100000, 100000) && range(c.angular_velocity, -100000, 100000) &&
      finite(c.wind.amplitude.x, -100000, 100000) && finite(c.wind.amplitude.y, -100000, 100000) &&
      c.wind.period_ms <= 60000 && c.wind.phase_ms <= c.wind.period_ms &&
      finite(c.ground.y, -100000, 100000) && range(c.ground.restitution, 0, 1) && finite(c.ground.slide, 0, 1) &&
      range(c.ground.splash, -100000, 100000);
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
    births_.start(config.rate);
    prepared_ = true;
    stop(true);
    return true;
  }

  void ParticleEmitter::spawn(uint64_t born_us) {
    // Full pools drop births, never replace live particles or queue a later catch-up burst.
    if(count_ == config_.capacity) return;
    auto &p = pool_[count_++];
    p = Particle{};
    p.initial_pos = origin_;
    if(config_.shape == ParticleShape::Circle) {
      const float angle = random_.next() * 6.28318530718f;
      const float radius = std::sqrt(random_.next()) * config_.radius;
      p.initial_pos += Vec2(std::cos(angle), std::sin(angle)) * radius;
    } else if(config_.shape == ParticleShape::Rectangle) {
      p.initial_pos += Vec2((random_.next() * 2 - 1) * config_.half_extents.x, (random_.next() * 2 - 1) * config_.half_extents.y);
    }
    const float speed = random_.sample(config_.speed);
    if(speed > 0) {
      const float direction = random_.sample(config_.direction);
      p.initial_vel = Vec2(std::cos(direction), std::sin(direction)) * speed;
    }
    // Constant (default) ranges draw no samples, so recipes without a velocity box keep their sequence.
    p.initial_vel += Vec2(random_.sample(config_.velocity_x), random_.sample(config_.velocity_y));
    p.lifetime_ms = random_.sample(config_.lifetime_ms);
    p.initial_size = random_.sample(config_.size);
    p.initial_rotation = random_.sample(config_.rotation);
    p.spin = random_.sample(config_.angular_velocity);
    if(config_.ground.enabled) {
      p.ground_origin = origin_;
      random_.next();
      p.contact_random = random_.bits();
    }
    p.life.born_us = born_us;
    // Lifetimes are at most 3,600,000 ms (valid_particle_config), which fits in 32-bit microseconds.
    p.life.lifetime_us = uint32_t(p.lifetime_ms * 1000.0f + 0.5f);
    next_expiry_us_ = std::min(next_expiry_us_, born_us + p.life.lifetime_us);
    p.pos = p.initial_pos;
    p.vel = p.initial_vel;
    p.size = p.initial_size;
    p.rotation = p.initial_rotation;
    p.color = config_.color;
  }

  ParticleEmitter::Motion ParticleEmitter::motion(Vec2 pos, Vec2 vel, uint64_t from_us, uint64_t to_us) const {
    // Divided, not multiplied by 0.000001f, so whole milliseconds stay exact.
    const float seconds = float(uint32_t(to_us - from_us)) / 1000000.0f;
    const auto [travel, fall, decay] = particle_core::travel(seconds, config_.drag);
    Motion m;
    m.vel = vel * decay + config_.gravity * travel;
    m.pos = pos + vel * travel + config_.gravity * fall;
    if(config_.wind.period_ms) {
      // v' = -drag v + A sin(w t + phase) has the periodic solution A V(t) with
      //   V = (drag sin - w cos) / (drag^2 + w^2),  and integral A P(t), P = (-drag cos / w - sin) / (drag^2 + w^2).
      // Starting from zero wind velocity adds A (V(t) - V(t0) decay) to velocity and A (P(t) - P(t0) - V(t0) travel)
      // to position. Angles come from whole microseconds modulo the period, so they never lose precision.
      const uint64_t period_us = uint64_t(config_.wind.period_ms) * 1000u, phase_us = uint64_t(config_.wind.phase_ms) * 1000u;
      const float drag = config_.drag, w = 6.28318530718f * 1000000.0f / float(period_us), denominator = drag * drag + w * w;
      const auto angle = [&](uint64_t us) { return 6.28318530718f * float((us + phase_us) % period_us) / float(period_us); };
      const float start = angle(from_us), end = angle(to_us);
      const float start_sin = std::sin(start), start_cos = std::cos(start), end_sin = std::sin(end), end_cos = std::cos(end);
      const float start_v = (drag * start_sin - w * start_cos) / denominator, end_v = (drag * end_sin - w * end_cos) / denominator;
      const float start_p = (-drag * start_cos / w - start_sin) / denominator, end_p = (-drag * end_cos / w - end_sin) / denominator;
      m.vel += config_.wind.amplitude * (end_v - start_v * decay);
      m.pos += config_.wind.amplitude * (end_p - start_p - start_v * travel);
    }
    return m;
  }

  float ParticleEmitter::surface(const Particle &p, float x) const {
    const auto &ground = config_.ground;
    const float local = x - p.ground_origin.x;
    float y = ground.y;
    for(uint32_t i = 0; i < ground.block_count; ++i)
      if(local >= ground.blocks[i].left && local < ground.blocks[i].right) y = std::min(y, ground.blocks[i].top);
    return p.ground_origin.y + y;
  }

  // Motion is analytic within a segment. Each contact starts a new segment at the first whole microsecond
  // at which the particle is below the surface, found by bisection over the update interval. That instant is
  // a property of the trajectory, not of the update times, so (for a trajectory crossing the surface once
  // per segment) any split of updates gives the same bounces. Only the update times are checked for a
  // crossing, so a particle that enters and leaves a raised block's side between two updates is missed.
  void ParticleEmitter::move_on_ground(Particle &p, uint64_t now_us) const {
    const auto &ground = config_.ground;
    for(unsigned contacts = 0;; ++contacts) {
      const uint64_t from = p.life.born_us + p.segment_us;
      auto m = motion(p.initial_pos, p.initial_vel, from, now_us);
      if(p.resting) {
        // Resting particles slide along the surface they landed on (initial_pos.y).
        const float rest = p.initial_pos.y;
        m.pos.y = rest;
        m.vel.y = 0;
        if(surface(p, m.pos.x) == rest || contacts == contact_limit) {
          p.pos = m.pos; p.vel = m.vel;
          return;
        }
        // Keep the last state still on this surface rather than recomputing it, so the stop below
        // cannot land past the wall through a differently rounded second evaluation.
        uint64_t clear = from, edge = now_us;
        Motion before{p.initial_pos, p.initial_vel};
        while(edge - clear > 1) {
          const uint64_t mid = clear + (edge - clear) / 2;
          const auto probe = motion(p.initial_pos, p.initial_vel, from, mid);
          if(surface(p, probe.pos.x) != rest) edge = mid;
          else { clear = mid; before = probe; }
        }
        const auto at = motion(p.initial_pos, p.initial_vel, from, edge);
        const float next = surface(p, at.pos.x);
        if(next < rest) {
          // A higher surface is a wall: stop against its side, still resting on the current surface.
          p.initial_pos = Vec2(before.pos.x, rest);
          p.initial_vel = Vec2(0, 0);
          p.segment_us = uint32_t(clear - p.life.born_us);
          continue;
        }
        // A lower surface lets it fall from its current height.
        p.resting = false;
        p.initial_pos = Vec2(at.pos.x, rest);
        p.initial_vel = Vec2(at.vel.x, 0);
        p.segment_us = uint32_t(edge - p.life.born_us);
        continue;
      }
      if(!(m.pos.y > surface(p, m.pos.x)) || contacts == contact_limit) {
        p.pos = m.pos; p.vel = m.vel;
        return;
      }
      uint64_t clear = from, hit = now_us;
      Motion before{p.initial_pos, p.initial_vel};
      while(hit - clear > 1) {
        const uint64_t mid = clear + (hit - clear) / 2;
        const auto probe = motion(p.initial_pos, p.initial_vel, from, mid);
        if(probe.pos.y > surface(p, probe.pos.x)) hit = mid;
        else { clear = mid; before = probe; }
      }
      const auto at = motion(p.initial_pos, p.initial_vel, from, hit);
      const float struck = surface(p, at.pos.x);
      if(surface(p, before.pos.x) != struck && before.pos.y > struck) {
        // It crossed into a raised block below the block's top, so it hit the side: a wall, not a floor.
        // Horizontal speed stops and it keeps falling beside the block.
        p.initial_pos = before.pos;
        p.initial_vel = Vec2(0, before.vel.y);
        p.segment_us = uint32_t(clear - p.life.born_us);
        continue;
      }
      p.contact_random = next_contact_random(p.contact_random);
      const float rebound = std::abs(at.vel.y) * pick(ground.restitution, p.contact_random);
      p.resting = config_.gravity.y > 0 && rebound < rest_speed;
      float vx = at.vel.x * ground.slide;
      if(!p.resting) {
        p.contact_random = next_contact_random(p.contact_random);
        vx += pick(ground.splash, p.contact_random);
      }
      p.initial_pos = Vec2(at.pos.x, surface(p, at.pos.x));
      p.initial_vel = Vec2(vx, p.resting ? 0.0f : -rebound);
      p.segment_us = uint32_t(hit - p.life.born_us);
    }
  }

  void ParticleEmitter::evaluate(Particle &p, uint64_t now_us) const {
    // Divided, not multiplied by 0.001f, so whole milliseconds stay exact.
    const float age_us = float(uint32_t(now_us - p.life.born_us));
    p.age_ms = age_us / 1000.0f;
    const float seconds = age_us / 1000000.0f, t = p.age_ms / p.lifetime_ms;
    if(config_.ground.enabled) move_on_ground(p, now_us);
    else {
      const auto m = motion(p.initial_pos, p.initial_vel, p.life.born_us, now_us);
      p.pos = m.pos;
      p.vel = m.vel;
    }
    p.size = p.initial_size * (1 + (config_.end_size - 1) * t);
    p.rotation = p.initial_rotation + p.spin * seconds;
    p.color = particle_core::color_at(config_.color, config_.end_color, config_.color_stops, config_.color_stop_count, t);
  }

  void ParticleEmitter::expire(uint64_t now_us) {
    // Birth order is kept for transparent sprite composition.
    if(now_us >= next_expiry_us_) next_expiry_us_ = particle_core::expire(pool_.data(), count_, now_us, &Particle::life);
  }

  void ParticleEmitter::start(uint32_t now, Vec2 origin, uint32_t seed) {
    if(!prepared_) return;
    count_ = 0;
    previous_ = now;
    elapsed_us_ = 0;
    next_expiry_us_ = UINT64_MAX;
    origin_ = origin;
    random_.seed(seed);
    births_.start(config_.rate);
    emitting_ = births_.active();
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
      births_.run(elapsed_us_, config_.duration_ms ? duration_us : UINT64_MAX,
        [&] { return count_ == config_.capacity ? next_expiry_us_ : 0; },
        [&](uint64_t born) { expire(born); spawn(born); });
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
