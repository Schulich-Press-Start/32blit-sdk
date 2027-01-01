#pragma once

#include "effect_view.hpp"

namespace sdk::effects {

// Light over the picture in an ellipse: the sun's disc and halo, the moon and lens-flare ghosts. Each
// channel moves toward the light's colour and never gets darker, so bright pixels keep their hue.
enum class GlowShape : uint8_t {
  // A filled circle with a one-pixel edge.
  Disc,
  // Brightest in the middle, with a long soft tail.
  Halo,
  // A faint filled circle that is brighter toward its edge.
  Ghost,
  // Only a ring.
  Ring,
};

struct RadialGlow {
  GlowShape shape = GlowShape::Disc;
  int16_t left = 0, right = 0, top = 0, bottom = 0;
  // Distance from the centre in radii, 16384 per radius, as 16.16 fixed point: at the left column
  // and top row, and per pixel. `edge` is how steep a disc's edge is.
  int32_t x = 0, y = 0, step_x = 0, step_y = 0;
  int16_t edge = 0;
  // Share of the light at its brightest, 1024 for all of it, and its colour in channel levels.
  int16_t strength = 0;
  uint16_t high = 0, middle = 0, low = 0;
};

// `x` and `y` are pixels from the frame's corner. The result is empty when nothing is on the frame.
inline RadialGlow make_glow(GlowShape shape, float x, float y, float radius_x, float radius_y, const Channels &color,
                            float strength, int width, int height) noexcept {
  RadialGlow glow;
  // Eight columns of a smaller glow would not fit the 16-bit distances.
  constexpr float smallest = 3.6f, one = 16384.0f * 65536.0f;
  radius_x = std::max(radius_x, smallest);
  radius_y = std::max(radius_y, smallest);
  if(!(strength > 0) || !(x + radius_x > 0) || !(y + radius_y > 0) || !(x - radius_x < float(width)) || !(y - radius_y < float(height)))
    return glow;
  const auto inside = [](float value, int limit) { return int16_t(std::clamp(value, 0.0f, float(limit))); };
  glow.shape = shape;
  glow.left = inside(std::floor(x - radius_x), width);
  glow.right = inside(std::ceil(x + radius_x), width);
  glow.top = inside(std::floor(y - radius_y), height);
  glow.bottom = inside(std::ceil(y + radius_y), height);
  glow.step_x = int32_t(one / radius_x);
  glow.step_y = int32_t(one / radius_y);
  glow.x = int32_t((float(glow.left) + 0.5f - x) / radius_x * 16384.0f) * 65536;
  glow.y = int32_t((float(glow.top) + 0.5f - y) / radius_y * 16384.0f) * 65536;
  glow.edge = int16_t(std::clamp(std::min(radius_x, radius_y) * 0.5f, 1.0f, 127.0f));
  glow.strength = int16_t(unit(strength) * 1024.0f);
  const uint16_t light = plain_color(color);
  glow.high = light >> 11;
  glow.middle = light >> 5 & 63;
  glow.low = light & 31;
  return glow;
}

// Light at a squared distance, both from 0 to 8192; 0 at the edge of the radius and beyond.
inline int32_t glow_level(const RadialGlow &glow, int32_t inside) noexcept {
  const auto square = [](int32_t v) { return high_product(v * 2, v * 2); };
  switch(glow.shape) {
  case GlowShape::Disc: return std::min(inside * glow.edge, 8192);
  case GlowShape::Halo: {
    const int32_t two = square(inside), four = square(two);
    return (two >> 2) + square(four) - (square(four) >> 2);
  }
  case GlowShape::Ghost: {
    const int32_t body = std::min(inside * 4, 8192);
    return body - (high_product(body * 2, inside * 2) >> 1) - (body >> 2);
  }
  default: {
    const int32_t ring = high_product(inside * 4, (8192 - inside) * 4);
    return square(square(ring));
  }
  }
}

inline void glow_pixels(uint16_t *pixels, const uint16_t *depth, int begin, int end, const uint16_t *dither, int32_t y_squared,
                        const RadialGlow &glow) noexcept {
  for(int x = begin; x < end; ++x) {
    if(depth && depth[x]) continue;
    const int lane = (x - glow.left) & 7;
    const int32_t base = int32_t((glow.x + int64_t(x - glow.left - lane) * glow.step_x) >> 16);
    const int32_t across = std::clamp(base + int32_t((int64_t(lane) * glow.step_x) >> 16), -32767, 32767);
    const int32_t inside = std::max(8192 - std::min(high_product(across, across) + y_squared, 32767), 0);
    const uint32_t share = uint32_t(high_product(glow_level(glow, inside), glow.strength)), round = dither[x & 7] * 4u;
    const uint32_t pixel = pixels[x];
    const auto lit = [&](uint32_t old, uint32_t light) { return light > old ? old + (((light - old) * share + round) >> 8) : old; };
    pixels[x] = uint16_t(lit(pixel >> 11, glow.high) << 11 | lit(pixel >> 5 & 63, glow.middle) << 5 | lit(pixel & 31, glow.low));
  }
}

#if BLIT3D_EFFECTS_NEON
template<GlowShape Shape>
inline int16x8_t glow_level(int16x8_t inside, int16_t edge) noexcept {
  const int16x8_t full = vdupq_n_s16(8192);
  const auto square = [](int16x8_t v) { const int16x8_t twice = vshlq_n_s16(v, 1); return vqdmulhq_s16(twice, twice); };
  if constexpr(Shape == GlowShape::Disc) {
    // Inside levels near the edge are small, and a saturated product is beyond 8192 anyway.
    return vminq_s16(vcombine_s16(vqmovn_s32(vmull_n_s16(vget_low_s16(inside), edge)), vqmovn_s32(vmull_n_s16(vget_high_s16(inside), edge))), full);
  } else if constexpr(Shape == GlowShape::Halo) {
    const int16x8_t two = square(inside), eight = square(square(two));
    return vsubq_s16(vaddq_s16(vshrq_n_s16(two, 2), eight), vshrq_n_s16(eight, 2));
  } else if constexpr(Shape == GlowShape::Ghost) {
    const int16x8_t body = vminq_s16(vqshlq_n_s16(inside, 2), full);
    const int16x8_t middle = vqdmulhq_s16(vshlq_n_s16(body, 1), vshlq_n_s16(inside, 1));
    return vsubq_s16(vsubq_s16(body, vshrq_n_s16(middle, 1)), vshrq_n_s16(body, 2));
  } else {
    const int16x8_t ring = vqdmulhq_s16(vshlq_n_s16(inside, 2), vshlq_n_s16(vsubq_s16(full, inside), 2));
    return square(square(ring));
  }
}

template<GlowShape Shape>
inline void glow_groups(uint16_t *pixels, const uint16_t *depth, int begin, int end, const uint16_t *dither, int32_t y_squared,
                        const RadialGlow &glow) noexcept {
  int16_t ramp[lanes];
  uint16_t rotated[lanes];
  for(int i = 0; i < lanes; ++i) {
    ramp[i] = int16_t((int64_t(i) * glow.step_x) >> 16);
    rotated[i] = uint16_t(dither[(begin + i) & 7] * 4);
  }
  const int16x8_t across_lanes = vld1q_s16(ramp), down = vdupq_n_s16(int16_t(y_squared)), full = vdupq_n_s16(8192), zero = vdupq_n_s16(0);
  const uint16x8_t round = vld1q_u16(rotated);
  const uint16x8_t red = vdupq_n_u16(glow.high), green = vdupq_n_u16(glow.middle), blue = vdupq_n_u16(glow.low);
  int64_t position = glow.x;
  const int64_t step = int64_t(glow.step_x) * lanes;
  for(int x = begin; x < end; x += lanes, position += step) {
    uint16x8_t open = vdupq_n_u16(0xffff);
    if(depth) {
      open = vceqq_u16(vld1q_u16(depth + x), vdupq_n_u16(0));
      if(none(open)) continue;
    }
    const int16x8_t across = vmaxq_s16(vqaddq_s16(vdupq_n_s16(int16_t(position >> 16)), across_lanes), vdupq_n_s16(-32767));
    const int16x8_t inside = vmaxq_s16(vsubq_s16(full, vqaddq_s16(vqdmulhq_s16(across, across), down)), zero);
    // Nothing is added where the share is 0, because the rounding alone stays below one level.
    const uint16x8_t share = vandq_u16(vreinterpretq_u16_s16(vqdmulhq_n_s16(glow_level<Shape>(inside, glow.edge), glow.strength)), open);
    const uint16x8_t pixel = vld1q_u16(pixels + x);
    const auto more = [&](uint16x8_t old, uint16x8_t light) { return vshrq_n_u16(vmlaq_u16(round, vqsubq_u16(light, old), share), 8); };
    const uint16x8_t high = more(vshrq_n_u16(pixel, 11), red);
    const uint16x8_t middle = more(vandq_u16(vshrq_n_u16(pixel, 5), vdupq_n_u16(63)), green);
    const uint16x8_t low = more(vandq_u16(pixel, vdupq_n_u16(31)), blue);
    // No channel can overflow into the next, so the three differences are added at once.
    vst1q_u16(pixels + x, vaddq_u16(pixel, vorrq_u16(vorrq_u16(vshlq_n_u16(high, 11), vshlq_n_u16(middle, 5)), low)));
  }
}
#endif

// With depth, only background pixels are lit.
inline void draw_glow(const Band &band, const RadialGlow &glow) noexcept {
  const int top = std::max(int(glow.top), band.first_row), bottom = std::min(int(glow.bottom), band.first_row + band.rows);
  const int right = std::min(int(glow.right), band.width), left = glow.left;
  if(left >= right) return;
  for(int y = top; y < bottom; ++y) {
    const size_t row = size_t(y - band.first_row);
    uint16_t *pixels = band.pixels + row * band.pixel_stride;
    const uint16_t *depth = band.depth ? band.depth + row * band.depth_stride : nullptr;
    const int32_t down = std::clamp(int32_t((int64_t(glow.y) + int64_t(y - glow.top) * glow.step_y) >> 16), -32767, 32767);
    const int32_t y_squared = high_product(down, down);
    if(y_squared >= 8192) continue;
    const uint16_t *dither = bayer[y & 7];
    int whole = left;
#if BLIT3D_EFFECTS_NEON
    // Groups may reach past the radius, where the light is zero, but not past the frame.
    whole = left + std::min((right - left + 7) & ~7, (band.width - left) & ~7);
    switch(glow.shape) {
    case GlowShape::Disc: glow_groups<GlowShape::Disc>(pixels, depth, left, whole, dither, y_squared, glow); break;
    case GlowShape::Halo: glow_groups<GlowShape::Halo>(pixels, depth, left, whole, dither, y_squared, glow); break;
    case GlowShape::Ghost: glow_groups<GlowShape::Ghost>(pixels, depth, left, whole, dither, y_squared, glow); break;
    default: glow_groups<GlowShape::Ring>(pixels, depth, left, whole, dither, y_squared, glow); break;
    }
#endif
    glow_pixels(pixels, depth, std::min(whole, right), right, dither, y_squared, glow);
  }
}

}
