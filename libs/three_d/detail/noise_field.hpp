#pragma once

#include "effect_view.hpp"

namespace sdk::effects {

// Clouds and ripples are the same thing: two layers of one small repeating noise picture, read every
// eighth pixel and blended between, then turned into 16 steps of colour and opacity.

struct NoiseTile {
  // The first column and row come again at the end, so a sample never has to wrap.
  static constexpr int size = 64, stride = size + 1;
  uint8_t value[stride * stride];
};

// Copies the first column and row to the end.
inline void close_tile(NoiseTile &tile) noexcept {
  for(int y = 0; y < NoiseTile::size; ++y) tile.value[y * NoiseTile::stride + NoiseTile::size] = tile.value[y * NoiseTile::stride];
  std::memcpy(tile.value + NoiseTile::size * NoiseTile::stride, tile.value, size_t(NoiseTile::stride));
}

// Smooth noise that repeats in both directions. Each octave, 1 to 4, adds detail of half the size: clouds
// want all of them, ripples only the smoothest two. Call once while loading.
inline void build_noise_tile(NoiseTile &tile, int octaves) noexcept {
  const auto hash = [](uint32_t x, uint32_t y, uint32_t octave) {
    uint32_t h = x * 0x8da6b343u ^ y * 0xd8163841u ^ octave * 0xcb1ab31fu;
    h = (h ^ h >> 13) * 0x5bd1e995u;
    return int32_t((h ^ h >> 15) & 1023u);
  };
  // Two passes, so the result uses the whole range from 0 to 255 without a second buffer.
  int32_t lowest = INT32_MAX, highest = 0;
  for(int pass = 0; pass < 2; ++pass)
    for(int y = 0; y < NoiseTile::size; ++y)
      for(int x = 0; x < NoiseTile::size; ++x) {
        int32_t sum = 0;
        for(int octave = 0; octave < octaves; ++octave) {
          const int cells = 4 << octave, span = NoiseTile::size / cells;
          const auto ease = [span](int part) { const int t = part * 64 / span; return (t * t * (192 - 2 * t)) >> 12; };
          const uint32_t cx = uint32_t(x / span), cy = uint32_t(y / span), mask = uint32_t(cells - 1);
          const int32_t a = ease(x % span), b = ease(y % span);
          const auto corner = [&](uint32_t i, uint32_t j) { return hash((cx + i) & mask, (cy + j) & mask, uint32_t(octave)); };
          const int32_t top = corner(0, 0) * (64 - a) + corner(1, 0) * a, bottom = corner(0, 1) * (64 - a) + corner(1, 1) * a;
          sum += (top * (64 - b) + bottom * b) >> (octave + 6);
        }
        if(!pass) {
          lowest = std::min(lowest, sum);
          highest = std::max(highest, sum);
        } else {
          tile.value[y * NoiseTile::stride + x] = uint8_t((sum - lowest) * 255 / (highest - lowest));
        }
      }
  close_tile(tile);
}

// Scales an SDK image to a tile by its brightness. It repeats, so its edges blend into each other.
inline void build_cloud_shape(NoiseTile &tile, const uint16_t *pixels, int width, int height) noexcept {
  const auto texel = [&](int x, int y) {
    const uint32_t pixel = pixels[size_t((y + height) % height) * size_t(width) + size_t((x + width) % width)];
    return float(pixel & 31) * (0.299f / 31.0f) + float(pixel >> 5 & 63) * (0.587f / 63.0f) + float(pixel >> 11) * (0.114f / 31.0f);
  };
  // Every source pixel counts when the image is larger, and smaller images are smoothed.
  const int across = std::max(width / NoiseTile::size, 1), down = std::max(height / NoiseTile::size, 1);
  const auto place = [](int cell, int part, int parts, int size) {
    return (float(cell) + (float(part) + 0.5f) / float(parts)) * float(size) / float(NoiseTile::size) - 0.5f;
  };
  for(int y = 0; y < NoiseTile::size; ++y)
    for(int x = 0; x < NoiseTile::size; ++x) {
      float sum = 0;
      for(int i = 0; i < across * down; ++i) {
        const float u = place(x, i % across, across, width), v = place(y, i / across, down, height);
        const int left = int(std::floor(u)), top = int(std::floor(v));
        const float right = u - float(left), below = v - float(top);
        sum += (texel(left, top) * (1 - right) + texel(left + 1, top) * right) * (1 - below) +
               (texel(left, top + 1) * (1 - right) + texel(left + 1, top + 1) * right) * below;
      }
      tile.value[y * NoiseTile::stride + x] = uint8_t(std::min(sum / float(across * down) * 255.0f + 0.5f, 255.0f));
    }
  close_tile(tile);
}

// Positions are turns of the tile as 32-bit fractions. Returns 0 to 65280.
inline uint32_t sample_noise(const NoiseTile &tile, uint32_t u, uint32_t v) noexcept {
  const int32_t right = int32_t(u >> 18 & 255), down = int32_t(v >> 18 & 255);
  const uint8_t *value = tile.value + (v >> 26) * NoiseTile::stride + (u >> 26);
  const int32_t top = value[0] * 256 + (value[1] - value[0]) * right;
  const int32_t bottom = value[NoiseTile::stride] * 256 + (value[NoiseTile::stride + 1] - value[NoiseTile::stride]) * right;
  return uint32_t(top * 256 + (bottom - top) * down) >> 8;
}

// One screen row through the field.
struct FieldRow {
  // Position of column 0 in turns, and the step per eight columns.
  uint32_t u = 0, v = 0, step_u = 0, step_v = 0;
  // The second layer repeats `fine` times per turn of the first and moves on its own.
  uint32_t fine = 3, fine_u = 0, fine_v = 0;
  // Share of the second layer, out of 256.
  uint32_t fine_weight = 64;

  // 0 to 32640, at column group * 8. Both layers can have their own tile.
  int32_t at(const NoiseTile &tile, int group) const noexcept { return at(tile, tile, group); }
  int32_t at(const NoiseTile &tile, const NoiseTile &fine_tile, int group) const noexcept {
    const uint32_t a = u + step_u * uint32_t(group), b = v + step_v * uint32_t(group);
    const uint32_t coarse = sample_noise(tile, a, b), detail = sample_noise(fine_tile, a * fine + fine_u, b * fine + fine_v);
    return int32_t((coarse * (256 - fine_weight) + detail * fine_weight) >> 9);
  }
};
inline int32_t between(int32_t left, int32_t right, int lane) noexcept { return left + high_product(right - left, lane * 4096); }

// Maps a field value to 16 steps, dithered between them.
struct FieldSteps {
  int16_t offset = 0, range = 32640, scale = 241;

  // Values up to `first` are step 0 and values from `last` on are step 15.
  void set(int32_t first, int32_t last) noexcept {
    offset = int16_t(std::clamp<int32_t>(first, 0, 32000));
    range = int16_t(std::clamp<int32_t>(last - int32_t(offset), 256, 32640));
    scale = int16_t(240 * 32768 / range);
  }
  // 0 to 240.
  uint32_t level(int32_t value) const noexcept { return uint32_t(high_product(std::clamp<int32_t>(value - offset, 0, range), scale)); }
  static uint32_t step(uint32_t level, uint32_t dither) noexcept { return (level + (dither >> 2)) >> 4; }
};

// Colour and opacity of each step of water: the colour is already multiplied by the opacity, in quarter channel
// levels; `keep` is how much of the old pixel stays, out of 64.
struct BlendSteps {
  uint8_t high[16], middle[16], low[16], keep[16];

  void set(int step, const Channels &color, float opacity) noexcept {
    const uint32_t cover = uint32_t(unit(opacity) * 64.0f + 0.5f);
    // Rounding down keeps the sum of both parts inside the channel.
    const auto part = [cover](float value, float top) { return uint8_t(value * (top * 4.0f / 255.0f / 64.0f) * float(cover) + 0.001f); };
    high[step] = part(color.high, 31);
    middle[step] = part(color.middle, 63);
    low[step] = part(color.low, 31);
    keep[step] = uint8_t(64 - cover);
  }
};

#if BLIT3D_EFFECTS_NEON
struct FieldStepsNeon {
  int16x8_t offset, range;
  int16_t scale;
  explicit FieldStepsNeon(const FieldSteps &steps) noexcept
    : offset(vdupq_n_s16(steps.offset)), range(vdupq_n_s16(steps.range)), scale(steps.scale) {}
  uint8x8_t level(int16x8_t value) const noexcept {
    const int16x8_t inside = vminq_s16(vmaxq_s16(vsubq_s16(value, offset), vdupq_n_s16(0)), range);
    return vmovn_u16(vreinterpretq_u16_s16(vqdmulhq_n_s16(inside, scale)));
  }
  static uint8x8_t step(uint8x8_t level, uint8x8_t dither) noexcept { return vshr_n_u8(vadd_u8(level, dither), 4); }
};
inline uint8x8x2_t load_steps(const uint8_t *steps) noexcept { return {{vld1_u8(steps), vld1_u8(steps + 8)}}; }
inline int16x8_t field_lanes() noexcept {
  static constexpr int16_t values[lanes] = {0, 4096, 8192, 12288, 16384, 20480, 24576, 28672};
  return vld1q_s16(values);
}
inline int16x8_t between(int32_t left, int32_t right, int16x8_t ramp) noexcept {
  return vaddq_s16(vdupq_n_s16(int16_t(left)), vqdmulhq_n_s16(ramp, int16_t(right - left)));
}
#endif

}
