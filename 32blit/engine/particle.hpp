#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include "../types/vec2.hpp"

namespace blit {
  /// @brief A value picked uniformly from [min, max] for each particle; equal ends give a constant.
  struct ParticleRange {
    /// @brief Lowest value.
    float min = 0;
    /// @brief Highest value; must not be below `min`.
    float max = 0;
  };
  /// @brief Straight (not premultiplied) 8-bit RGBA.
  struct ParticleColor {
    /// @brief Red, 0 to 255.
    uint8_t r = 255;
    /// @brief Green, 0 to 255.
    uint8_t g = 255;
    /// @brief Blue, 0 to 255.
    uint8_t b = 255;
    /// @brief Alpha, 0 (transparent) to 255 (opaque).
    uint8_t a = 255;
  };
  /// @brief Where particles spawn around the origin: the point itself, a disc of `radius`, or a box of `half_extents`.
  enum class ParticleShape { Point, Circle, Rectangle };

  /// @brief A colour reached at fraction `at` of each particle's life, between ParticleConfig::color (at 0)
  /// and ParticleConfig::end_color (at 1).
  struct ParticleColorStop {
    /// @brief Life fraction, strictly between 0 and 1 and greater than the previous stop's.
    float at = 0.5f;
    /// @brief Straight RGBA reached at `at`.
    ParticleColor color;
  };

  /// @brief Periodic force `amplitude * sin(2π (t + phase_ms) / period_ms)`, where t is emitter time since start().
  /// It is shared by every live particle (a gust), unlike gravity it changes over time. Off while period_ms is 0.
  struct ParticleWind {
    /// @brief Peak acceleration in pixels / second squared.
    Vec2 amplitude{};
    /// @brief Length of one cycle in milliseconds, 1 to 60000; 0 turns the wind off.
    uint32_t period_ms = 0;
    /// @brief Emitter time added before taking the sine, 0 to period_ms.
    uint32_t phase_ms = 0;
  };

  /// @brief A raised section of ParticleGround: x in [left, right) has its surface at `top`.
  /// Coordinates are relative to the origin each particle was born at. Its top is a floor; its sides
  /// are walls that stop a particle's horizontal speed, so particles never step up onto it from the side.
  struct ParticleGroundBlock {
    /// @brief Left edge in pixels, included.
    float left = 0;
    /// @brief Right edge in pixels, excluded.
    float right = 0;
    /// @brief Surface height of the block (y grows down, so smaller is higher).
    float top = 0;
  };

  /// @brief A floor particles bounce on, at `y` pixels below the origin each particle was born at (y grows down),
  /// optionally raised by up to four blocks. A contact reverses and scales vertical speed by `restitution`
  /// and sets horizontal speed to `slide * speed + splash`; both are sampled per contact.
  /// A rebound slower than 1 px/s under downward gravity rests on the surface: it keeps `slide` of its
  /// horizontal speed, slides with gravity, drag and wind along the surface, falls again off a block edge,
  /// and stops against the side of a higher block. A falling particle that reaches a block below its top
  /// hits the side: its horizontal speed stops and it keeps falling beside the block.
  struct ParticleGround {
    /// @brief Collide with the ground at all; off by default.
    bool enabled = false;
    /// @brief Surface height below the birth origin in pixels.
    float y = 0;
    /// @brief Fraction of downward speed returned upward at each contact, each 0 to 1.
    ParticleRange restitution{0, 0};
    /// @brief Fraction of horizontal speed kept at each contact, 0 to 1.
    float slide = 1;
    /// @brief Horizontal speed in px/s added at each bounce (not when coming to rest).
    ParticleRange splash{0, 0};
    /// @brief Number of entries of `blocks` in use, 0 to 4.
    uint32_t block_count = 0;
    /// @brief Raised sections; where several overlap the highest surface wins.
    ParticleGroundBlock blocks[4];
  };

  /// @brief Pixel/second/radian units. The immutable recipe is copied at prepare time.
  /// The emission rate is kept to the nearest 0.001 per second.
  struct ParticleConfig {
    /// @brief Most particles alive at once, 1 to 65536. Births beyond it are dropped.
    uint32_t capacity = 128;
    /// @brief Particles born immediately by start(), 0 to 65536.
    uint32_t burst = 16;
    /// @brief How long continuous emission lasts in milliseconds, 0 to 3600000; 0 emits until stop().
    uint32_t duration_ms = 0;
    /// @brief Where particles spawn around the origin.
    ParticleShape shape = ParticleShape::Point;
    /// @brief Spawn disc radius in pixels for ParticleShape::Circle, 0 to 32768.
    float radius = 0;
    /// @brief Spawn box half width and half height in pixels for ParticleShape::Rectangle, each 0 to 32768.
    Vec2 half_extents{};
    /// @brief Continuous births per second after the burst, 0 to 10000.
    float rate = 0;
    /// @brief Each particle's lifetime in milliseconds, 1 to 3600000.
    ParticleRange lifetime_ms{500, 1000};
    /// @brief Initial speed in pixels per second, 0 to 100000.
    ParticleRange speed{0, 0};
    /// @brief Initial direction of travel in radians (0 points right, angles grow towards +y).
    ParticleRange direction{0, 6.28318530718f};
    /// @brief Extra initial velocity in px/s along x, sampled per particle and added to the speed/direction
    /// velocity. Defaults to [0, 0] (off).
    ParticleRange velocity_x{0, 0};
    /// @brief Extra initial velocity in px/s along y, as for velocity_x.
    ParticleRange velocity_y{0, 0};
    /// @brief Constant acceleration in pixels per second squared (y grows down).
    Vec2 gravity{};
    /// @brief Linear drag per second, 0 to 1000; 0 keeps velocity.
    float drag = 0;
    /// @brief Initial size, 0 to 1024: a scale for sprite particles, a radius in pixels for disc particles.
    ParticleRange size{1, 1};
    /// @brief Size at the end of life as a multiple of the initial size, 0 to 1024.
    float end_size = 1;
    /// @brief Initial rotation in radians.
    ParticleRange rotation{0, 0};
    /// @brief Spin in radians per second.
    ParticleRange angular_velocity{0, 0};
    /// @brief Colour at birth.
    ParticleColor color;
    /// @brief Colour at the end of life.
    ParticleColor end_color;
    /// @brief Number of entries of `color_stops` in use, 0 to 4. With none, colour blends straight from
    /// `color` to `end_color`; otherwise it blends linearly through each stop in turn.
    uint32_t color_stop_count = 0;
    /// @brief Intermediate colours over life, in increasing `at` order.
    ParticleColorStop color_stops[4];
    /// @brief Periodic wind force; off by default.
    ParticleWind wind;
    /// @brief Floor to bounce on; off by default.
    ParticleGround ground;
  };

  /// @brief Validates native recipes too; descriptors do not bypass runtime validation.
  /// @param config The recipe to check.
  /// @return true when every field is finite and within its limit.
  bool valid_particle_config(const ParticleConfig &config);

  /// @brief One live particle, recomputed from its birth state (or its latest ground contact) on every update.
  struct Particle {
    /// @brief Position in pixels.
    Vec2 pos;
    /// @brief Velocity in pixels per second.
    Vec2 vel;
    /// @brief Time since birth in milliseconds.
    float age_ms = 0;
    /// @brief Total lifetime in milliseconds; the particle disappears when `age_ms` reaches it.
    float lifetime_ms = 0;
    /// @brief Current size: a scale for sprite particles, a radius in pixels for disc particles.
    float size = 1;
    /// @brief Current rotation in radians.
    float rotation = 0;
    /// @brief Current straight RGBA colour.
    ParticleColor color;

  private:
    friend class ParticleEmitter;
    // Motion restarts analytically from these at each ground contact (segment_us after birth).
    Vec2 initial_pos, initial_vel;
    float initial_size = 1, initial_rotation = 0, spin = 0;
    // Emitter time in microseconds: whole numbers keep birth and expiry exact without double maths.
    uint64_t born_us = 0;
    uint32_t lifetime_us = 0, segment_us = 0;
    // Ground only: per-particle random stream for contacts, so outcomes do not depend on update order.
    uint32_t contact_random = 0;
    Vec2 ground_origin;
    bool resting = false;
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
    struct Motion { Vec2 pos, vel; };
    float random();
    float sample(ParticleRange range);
    uint64_t birth_us(uint64_t index) const;
    void spawn(uint64_t born_us);
    void expire(uint64_t now_us);
    void evaluate(Particle &particle, uint64_t now_us) const;
    Motion motion(Vec2 pos, Vec2 vel, uint64_t from_us, uint64_t to_us) const;
    float surface(const Particle &particle, float x) const;
    void move_on_ground(Particle &particle, uint64_t now_us) const;
    ParticleColor color_at(float t) const;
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