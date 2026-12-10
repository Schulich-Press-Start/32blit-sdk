#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include "../types/vec2.hpp"

namespace blit {
  struct ParticleRange { float min = 0, max = 0; };
  struct ParticleColor { uint8_t r = 255, g = 255, b = 255, a = 255; };
  enum class ParticleShape { Point, Circle, Rectangle };

  /// Pixel/second/radian units. The immutable recipe is copied at prepare time.
  /// The emission rate is kept to the nearest 0.001 per second.
  struct ParticleConfig {
    uint32_t capacity = 128, burst = 16, duration_ms = 0;
    ParticleShape shape = ParticleShape::Point;
    float radius = 0;
    Vec2 half_extents{};
    float rate = 0;
    ParticleRange lifetime_ms{500, 1000}, speed{0, 0}, direction{0, 6.28318530718f};
    Vec2 gravity{};
    float drag = 0;
    ParticleRange size{1, 1};
    float end_size = 1;
    ParticleRange rotation{0, 0}, angular_velocity{0, 0};
    ParticleColor color, end_color;
  };

  /// Validates native recipes too; descriptors do not bypass runtime validation.
  bool valid_particle_config(const ParticleConfig &config);

  struct Particle {
    Vec2 pos, vel;
    float age_ms = 0, lifetime_ms = 0, size = 1, rotation = 0;
    ParticleColor color;

  private:
    friend class ParticleEmitter;
    Vec2 initial_pos, initial_vel;
    float initial_size = 1, initial_rotation = 0, spin = 0;
    // Emitter time in microseconds: whole numbers keep birth and expiry exact without double maths.
    uint64_t born_us = 0;
    uint32_t lifetime_us = 0;
  };

  /// Bounded 2D simulation. No callbacks, virtual particles, or playback allocations.
  /// Reserve/prepare before play; recipes fitting reserved storage do not allocate.
  class ParticleEmitter {
  public:
    bool reserve(uint32_t capacity);
    size_t reserved_capacity() const { return pool_.capacity(); }
    bool prepare(const ParticleConfig &config);
    void start(uint32_t now, Vec2 origin = Vec2(), uint32_t seed = 1);
    void update(uint32_t now);
    /// Stop future births; existing particles drain unless clear is true.
    void stop(bool clear = false);
    /// Move the spawn point; already born particles stay in world space.
    void set_origin(Vec2 origin) { origin_ = origin; }
    bool playing() const { return emitting_ || count_ != 0; }
    bool emitting() const { return emitting_; }
    size_t active_count() const { return count_; }
    const Particle *particles() const { return pool_.data(); }
    const ParticleConfig &config() const { return config_; }
    /// @brief Time played since start().
    /// @return Milliseconds of emitter time.
    uint64_t elapsed_ms() const { return elapsed_us_ / 1000; }

  private:
    float random();
    float sample(ParticleRange range);
    uint64_t birth_us(uint64_t index) const;
    void spawn(uint64_t born_us);
    void expire(uint64_t now_us);
    void evaluate(Particle &particle, uint64_t now_us) const;
    ParticleConfig config_;
    std::vector<Particle> pool_;
    Vec2 origin_;
    size_t count_ = 0;
    uint32_t previous_ = 0, random_ = 1;
    // Birth k happens at exactly k * 10^9 / rate_mhz_ microseconds (rounded up), so the
    // schedule never drifts however updates are split.
    uint64_t rate_mhz_ = 0;
    uint64_t elapsed_us_ = 0, next_expiry_us_ = 0;
    uint64_t next_birth_index_ = 1;
    bool prepared_ = false, emitting_ = false;
  };
}