#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include "../types/vec2.hpp"

namespace blit {
  /// @brief A value picked uniformly from [min, max] for each particle; equal ends give a constant.
  struct ParticleRange { float min = 0, max = 0; };
  /// @brief Straight (not premultiplied) 8-bit RGBA.
  struct ParticleColor { uint8_t r = 255, g = 255, b = 255, a = 255; };
  /// @brief Where particles spawn around the origin: the point itself, a disc of `radius`, or a box of `half_extents`.
  enum class ParticleShape { Point, Circle, Rectangle };

  /// @brief Pixel/second/radian units. The immutable recipe is copied at prepare time.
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

  /// @brief Validates native recipes too; descriptors do not bypass runtime validation.
  /// @param config The recipe to check.
  /// @return true when every field is finite and within its limit.
  bool valid_particle_config(const ParticleConfig &config);

  /// @brief One live particle, recomputed from its birth state on every update.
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

  /// @brief Bounded 2D simulation. No callbacks, virtual particles, or playback allocations.
  /// Reserve/prepare before play; recipes fitting reserved storage do not allocate.
  class ParticleEmitter {
  public:
    /// @brief Grow the pool ahead of play. Never shrinks.
    /// @param capacity Particles to make room for, 1 to 65536.
    /// @return false, leaving the pool unchanged, when capacity is out of range.
    bool reserve(uint32_t capacity);
    /// @brief Particles the pool holds without allocating.
    /// @return The pool's capacity.
    size_t reserved_capacity() const { return pool_.capacity(); }
    /// @brief Copy a recipe and clear any live particles. Allocates only when the recipe needs a larger pool.
    /// @param config The recipe; checked with valid_particle_config.
    /// @return false, leaving the emitter unchanged, when the recipe is invalid.
    bool prepare(const ParticleConfig &config);
    /// @brief Restart emission with the recipe's burst. Does nothing before a successful prepare().
    /// @param now Current time in milliseconds; later update() times are measured from it.
    /// @param origin Spawn point in world pixels.
    /// @param seed Random seed; the same seed and times replay the same particles. 0 picks a fixed nonzero seed.
    void start(uint32_t now, Vec2 origin = Vec2(), uint32_t seed = 1);
    /// @brief Advance to `now`: spawn due births, expire old particles and recompute the rest.
    /// A time more than about 24 days behind the last update is ignored.
    /// @param now Current time in milliseconds, on the clock passed to start().
    void update(uint32_t now);
    /// @brief Stop future births; existing particles drain unless clear is true.
    /// @param clear true to remove live particles now.
    void stop(bool clear = false);
    /// @brief Move the spawn point; already born particles stay in world space.
    /// @param origin New spawn point in world pixels.
    void set_origin(Vec2 origin) { origin_ = origin; }
    /// @brief Test whether anything is left to draw or spawn.
    /// @return true while emitting or while any particle is alive.
    bool playing() const { return emitting_ || count_ != 0; }
    /// @brief Test whether new particles are still being born.
    /// @return true until the duration ends or stop() is called.
    bool emitting() const { return emitting_; }
    /// @brief Count live particles.
    /// @return How many entries of particles() are alive.
    size_t active_count() const { return count_; }
    /// @brief The pool, oldest particle first.
    /// @return Pointer to the first particle; only the first active_count() entries are valid,
    /// and only until the next prepare() or reserve().
    const Particle *particles() const { return pool_.data(); }
    /// @brief The current recipe.
    /// @return The recipe from the last successful prepare().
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