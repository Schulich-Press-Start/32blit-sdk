#pragma once

#include "effect_view.hpp"

namespace sdk::effects {

// Distance fog over finished pixels. The amount is linear in stored depth, then squared: nothing at
// `start`, full at `end`, and no division per pixel. A flat camera's stored depth is linear in distance, so
// its fog gathers later than that of a perspective one between the same two distances.
struct Fog {
  // Stored depth at the start, and how much smaller it is at the end.
  int16_t start = 0, range = 1;
  // Turns a difference in depth into 0 to 16384.
  int16_t shift = 0, scale = 0;
  // Channel levels as they are in a pixel.
  uint16_t high = 0, middle = 0, low = 0;
};

// From the stored depths where fog starts and where it is complete.
inline Fog make_fog_between(Color3D fog_color, int start, int end, RedBits red) noexcept {
  const int range = std::max(start - end, 1);
  Fog fog;
  fog.start = int16_t(start);
  // Fog that ends beyond what can be stored never gets complete.
  fog.range = int16_t(std::min(range, 32767));
  while((range << fog.shift) < 16384) ++fog.shift;
  constexpr int32_t full = 16384 << 15;
  fog.scale = int16_t(std::min<int32_t>((full + (range << fog.shift) - 1) / (range << fog.shift), 32767));
  const uint16_t color = plain_color(channels(fog_color, red));
  fog.high = color >> 11;
  fog.middle = color >> 5 & 63;
  fog.low = color & 31;
  return fog;
}

inline Fog make_fog(const Fog3DValue &value, float near_plane, RedBits red) noexcept {
  const float nearest = std::max(value.start, near_plane), farthest = std::max(value.end, nearest);
  return make_fog_between(value.color, int(std::min(depth_numerator * near_plane / nearest, depth_numerator)),
                          int(depth_numerator * near_plane / farthest), red);
}

// How much fog covers a stored depth, 0 to 256. Sprites drawn after the fog multiply their opacity
// by (256 - amount) / 256.
inline uint32_t fog_amount(const Fog &fog, uint16_t depth) noexcept {
  const int32_t behind = std::clamp<int32_t>(int32_t(fog.start) - int32_t(depth), 0, int32_t(fog.range));
  const int32_t t = high_product(behind << fog.shift, fog.scale);
  return uint32_t(high_product(t, t) + 16) >> 5;
}
inline uint32_t fog_amount_at(const Fog &fog, float near_plane, float view_depth) noexcept {
  return fog_amount(fog, uint16_t(std::min(depth_numerator * near_plane / std::max(view_depth, near_plane), depth_numerator)));
}

// One pixel under 1 to 256 of fog; `dither` is its entry in `bayer`.
inline uint16_t fogged(uint32_t pixel, uint32_t amount, uint32_t dither, const Fog &fog) noexcept {
  const uint32_t keep = 256 - amount, round = dither * 4u + 2u;
  const uint32_t high = (pixel >> 11) * keep + fog.high * amount + round;
  const uint32_t middle = (pixel >> 5 & 63) * keep + fog.middle * amount + round;
  const uint32_t low = (pixel & 31) * keep + fog.low * amount + round;
  return uint16_t((high >> 8) << 11 | (middle >> 8) << 5 | low >> 8);
}

inline void fog_pixels(uint16_t *pixels, const uint16_t *depth, int begin, int end, const uint16_t *dither, const Fog &fog) noexcept {
  for(int x = begin; x < end; ++x) {
    const uint32_t amount = depth[x] ? fog_amount(fog, depth[x]) : 0;
    if(amount) pixels[x] = fogged(pixels[x], amount, dither[x & 7], fog);
  }
}

// Background pixels (depth 0) keep their colour: they are the sky, or already the fog's colour.
inline void draw_fog(const Band &band, const Fog &fog) noexcept {
  uint16_t *pixels = band.pixels;
  const uint16_t *depth = band.depth;
#if BLIT3D_EFFECTS_NEON
  const int16x8_t start = vdupq_n_s16(fog.start), range = vdupq_n_s16(fog.range), zero = vdupq_n_s16(0);
  const int16x8_t shift = vdupq_n_s16(fog.shift);
  const uint16x8_t whole = vdupq_n_u16(256);
#endif
  for(int y = 0; y < band.rows; ++y, pixels += band.pixel_stride, depth += band.depth_stride) {
    const uint16_t *dither = bayer[(band.first_row + y) & 7];
    int x = 0;
#if BLIT3D_EFFECTS_NEON
    const uint16x8_t round = vaddq_u16(vshlq_n_u16(vld1q_u16(dither), 2), vdupq_n_u16(2));
    for(; x + lanes <= band.width; x += lanes) {
      const int16x8_t stored = vreinterpretq_s16_u16(vld1q_u16(depth + x));
      const int16x8_t behind = vminq_s16(vmaxq_s16(vsubq_s16(start, stored), zero), range);
      const int16x8_t t = vqdmulhq_n_s16(vshlq_s16(behind, shift), fog.scale);
      uint16x8_t amount = vreinterpretq_u16_s16(vrshrq_n_s16(vqdmulhq_s16(t, t), 5));
      amount = vandq_u16(amount, vcgtq_s16(stored, zero));
      if(none(vtstq_u16(amount, amount))) continue;
      const uint16x8_t keep = vsubq_u16(whole, amount), pixel = vld1q_u16(pixels + x);
      uint16x8_t high = vmlaq_u16(round, vshrq_n_u16(pixel, 11), keep);
      uint16x8_t middle = vmlaq_u16(round, vandq_u16(vshrq_n_u16(pixel, 5), vdupq_n_u16(63)), keep);
      uint16x8_t low = vmlaq_u16(round, vandq_u16(pixel, vdupq_n_u16(31)), keep);
      high = vmlaq_n_u16(high, amount, fog.high);
      middle = vmlaq_n_u16(middle, amount, fog.middle);
      low = vmlaq_n_u16(low, amount, fog.low);
      const uint16x8_t mixed = vsriq_n_u16(vsriq_n_u16(vshlq_n_u16(high, 3), vshlq_n_u16(middle, 2), 5), vshlq_n_u16(low, 3), 11);
      vst1q_u16(pixels + x, mixed);
    }
#endif
    fog_pixels(pixels, depth, x, band.width, dither, fog);
  }
}

}
