#pragma once

// What 2D and 3D particle emitters share: their value types, random numbers, birth times, drag and gravity,
// colour over life and removal. ParticleEmitter (particle.hpp) and sdk::ParticleEffect3D
// (libs/three_d/particles_3d.hpp) are the interfaces for games.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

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
  /// @brief A colour reached at fraction `at` of each particle's life, between its first colour (at 0) and its
  /// last (at 1).
  struct ParticleColorStop {
    /// @brief Life fraction, strictly between 0 and 1 and greater than the previous stop's.
    float at = 0.5f;
    /// @brief Straight RGBA reached at `at`.
    ParticleColor color;
  };
}

namespace blit::particle_core {
  /// @brief xorshift32 (Marsaglia's 13/17/5 triple): a full-period generator with no tables, so a seed
  /// replays exactly on every platform.
  class Random {
  public:
    /// @brief Start a sequence.
    /// @param value The seed; 0 picks a fixed nonzero one, because xorshift cannot leave 0.
    void seed(uint32_t value) { state_ = value ? value : 0x6d2b79f5u; }
    /// @brief The next number.
    /// @return A value in [0, 1). The top 24 bits fill a float mantissa.
    float next() {
      state_ ^= state_ << 13;
      state_ ^= state_ >> 17;
      state_ ^= state_ << 5;
      return float(state_ >> 8) * (1.0f / 16777216.0f);
    }
    /// @brief A value from a range. Equal ends use no random number.
    /// @param range The range.
    /// @return The sample.
    float sample(ParticleRange range) { return range.min == range.max ? range.min : range.min + (range.max - range.min) * next(); }
    /// @brief The generator's state after the last number.
    /// @return All 32 bits.
    uint32_t bits() const { return state_; }

  private:
    uint32_t state_ = 1;
  };

  /// @brief How far a moving particle gets in a while, under linear drag.
  struct Travel {
    /// @brief Seconds of its starting velocity it travels; also the velocity per unit of acceleration.
    float distance = 0;
    /// @brief Distance per unit of constant acceleration.
    float fall = 0;
    /// @brief Share of the starting velocity that is left.
    float decay = 1;
  };
  /// @brief Solve v' = -drag v + a exactly, so results do not depend on how time is split into updates.
  /// @param seconds Time since the start.
  /// @param drag Linear drag per second, 0 or more.
  /// @return The factors for position and velocity.
  inline Travel travel(float seconds, float drag) {
    if(drag == 0) return {seconds, 0.5f * seconds * seconds, 1};
    const float x = drag * seconds;
    // For small x the series replace expm1 and (seconds - distance), which lose precision to cancellation
    // in float; the dropped terms are below float precision there.
    if(x < 0.01f)
      return {seconds * (1 - x / 2 + x * x / 6 - x * x * x / 24), seconds * seconds * (0.5f - x / 6 + x * x / 24 - x * x * x / 120),
              std::exp(-x)};
    const float distance = -std::expm1(-x) / drag;
    return {distance, (seconds - distance) / drag, std::exp(-x)};
  }

  /// @brief Blend one colour channel at t in [0, 1], rounded to nearest.
  /// @param from Value at 0.
  /// @param to Value at 1.
  /// @param t Position between them.
  /// @return The blended channel.
  inline uint8_t blend_channel(uint8_t from, uint8_t to, float t) {
    const float value = std::clamp(from + (float(to) - from) * t, 0.0f, 255.0f);
    return uint8_t(value + 0.5f);
  }
  /// @brief A particle's colour at a fraction of its life, through each stop in turn.
  /// @param from Colour at birth.
  /// @param to Colour at the end.
  /// @param stops Colours in between, in increasing `at` order.
  /// @param count Entries of `stops` in use.
  /// @param t Life fraction from 0 to 1.
  /// @return The colour.
  inline ParticleColor color_at(ParticleColor from, ParticleColor to, const ParticleColorStop *stops, uint32_t count, float t) {
    float start = 0, end = 1;
    for(uint32_t i = 0; i < count; ++i) {
      if(t < stops[i].at) {
        to = stops[i].color;
        end = stops[i].at;
        break;
      }
      from = stops[i].color;
      start = stops[i].at;
    }
    const float u = count ? (t - start) / (end - start) : t;
    return {blend_channel(from.r, to.r, u), blend_channel(from.g, to.g, u), blend_channel(from.b, to.b, u), blend_channel(from.a, to.a, u)};
  }

  /// @brief The birth times of a steady rate. Birth k happens at exactly k / rate (rounded up to a whole
  /// microsecond), so the schedule never drifts however updates are split.
  class Births {
  public:
    /// @brief Start the schedule at time 0; the first birth comes one interval later.
    /// @param per_second The rate, kept to the nearest 0.001.
    void start(float per_second) {
      rate_mhz_ = uint64_t(per_second * 1000.0f + 0.5f);
      next_ = 1;
    }
    /// @brief Test whether the rate is above zero.
    /// @return true when run() can spawn anything.
    bool active() const { return rate_mhz_ > 0; }
    /// @brief How far the schedule is on its way to the next birth, to carry on with another rate.
    /// @param now_us Time since start(), after run() for that time.
    /// @return From 0 to 1.
    float progress(uint64_t now_us) const {
      const uint64_t due = now_us * rate_mhz_ / 1000000u, done = (next_ - 1) * 1000u;
      return due > done ? std::min(float(due - done) * 0.001f, 1.0f) : 0.0f;
    }
    /// @brief Run every birth up to a time.
    /// @param now_us Time since start(), included.
    /// @param end_us Time emission ends, excluded.
    /// @param full_until Returns when a full pool gets its next free place, or 0 while it has room.
    /// @param spawn Called with the time of each birth.
    /// @return How many births found no room.
    template<class FullUntil, class Spawn> uint64_t run(uint64_t now_us, uint64_t end_us, FullUntil &&full_until, Spawn &&spawn) {
      uint64_t dropped = 0;
      while(active()) {
        const uint64_t born = (next_ * 1000000000u + rate_mhz_ - 1) / rate_mhz_;
        if(born > now_us || born >= end_us) break;
        const uint64_t blocked = full_until();
        if(born < blocked) {
          // Skip what cannot find room. Starting conservatively can cost one more turn; rounding up
          // could discard a birth that fits.
          const uint64_t after = std::max(next_ + 1, std::min(blocked, now_us) * rate_mhz_ / 1000000000u);
          dropped += after - next_;
          next_ = after;
          continue;
        }
        spawn(born);
        ++next_;
      }
      return dropped;
    }

  private:
    uint64_t rate_mhz_ = 0, next_ = 1;
  };

  /// @brief When a particle lives.
  struct Life {
    /// @brief Birth, in microseconds of emitter time. Whole numbers keep birth and expiry exact.
    uint64_t born_us = 0;
    /// @brief Length of its life in microseconds.
    uint32_t lifetime_us = 0;
  };
  /// @brief Remove the particles whose life is over, keeping birth order.
  /// @param particles The pool.
  /// @param count Live entries; updated.
  /// @param now_us Current time.
  /// @param life The Life member of an entry.
  /// @return When the next one dies; UINT64_MAX for an empty pool.
  template<class P> uint64_t expire(P *particles, size_t &count, uint64_t now_us, Life P::*life) {
    uint64_t next = UINT64_MAX;
    size_t live = 0;
    for(size_t i = 0; i < count; ++i) {
      const Life &time = particles[i].*life;
      if(now_us - time.born_us >= time.lifetime_us) continue;
      next = std::min(next, time.born_us + time.lifetime_us);
      if(live != i) particles[live] = particles[i];
      ++live;
    }
    count = live;
    return next;
  }
}
