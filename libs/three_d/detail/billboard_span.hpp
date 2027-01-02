#pragma once

#include "BlitPixelArtSampling.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#include <arm_neon.h>
#define BLIT3D_BILLBOARD_NEON 1
#else
#define BLIT3D_BILLBOARD_NEON 0
#endif

namespace sdk::billboard_span_detail {

inline constexpr float depth_limit = 32766.0f;
inline constexpr uint16_t depth_mask = 0x7fff;

// One triangle. Texture coordinates are in texels and divided by eye depth, as q = 1 / w is.
struct Surface {
  float q_dx, u_dx, v_dx;
  float q_dy, u_dy, v_dy;
  float depth_dx, x_origin;
  const uint16_t *pixels;
  // Null when every texel is solid.
  const uint8_t *alpha;
  uint32_t shift;
  int min_u, min_v, max_u, max_v;
  // Out of 31, 63 and 31; the maximum leaves the texel unchanged.
  uint8_t red, green, blue;
  uint8_t opacity;
  // Cutouts draw where a texel's alpha times opacity reaches this.
  uint8_t cutoff;
  // prepare() fills in the rest.
  // The lowest texel alpha that draws; above 255 when none does.
  uint16_t lowest_alpha;
  bool tinted;
  // Every span of the triangle passes regular_span().
  bool regular;
  // Only the Effect loops read the rest.
  // Share of what is behind that a covered pixel hides; 255 is ordinary blending, 0 only adds light.
  uint8_t hide;
  // The picture has red and blue the other way round than the frame.
  bool swapped;
  // The picture repeats: min_u and min_v are 0, max_u and max_v one less than a power of two, and no
  // coordinate is negative.
  bool wrap;
  // How much larger the stored depths are than the surface's.
  uint16_t depth_offset;
};

// The pixels [x, x + count) of one row. q, u and v belong to the centre of the first pixel,
// depth_row to column x_origin.
struct Span {
  float q, u, v, depth_row;
  int x, count;
  uint16_t *depth, *frame;
  // Pixels from x to the end of the row's storage.
  int room;
};

// value / (2^Bits - 1) rounded to nearest, exact for products of two Bits-bit numbers.
template<int Bits>
constexpr uint32_t divide(uint32_t value) noexcept {
  value += 1u << (Bits - 1);
  return (value + (value >> Bits)) >> Bits;
}

// A span adds its steps one pixel at a time, so each value moves one way only and lies between the
// ends, within count rounding errors of the largest magnitude: under 2^-14 of it for 704 pixels.
// With these limits q therefore stays positive and every quotient below stays finite.
inline bool regular_values(float q_low, float q_high, float coordinate) noexcept {
  return q_low > q_high * 0.001f && q_low > 1e-9f && q_high < 1e9f && coordinate < 1e9f;
}
inline bool regular_span(const Surface &surface, const Span &span) noexcept {
  const float steps = static_cast<float>(span.count - 1);
  const float q_end = span.q + steps * surface.q_dx;
  const float u_end = span.u + steps * surface.u_dx, v_end = span.v + steps * surface.v_dx;
  return regular_values(std::min(span.q, q_end), std::max(span.q, q_end),
      std::max(std::max(std::fabs(span.u), std::fabs(u_end)), std::max(std::fabs(span.v), std::fabs(v_end))));
}

// Finishes `surface`. q, u and v are the values at the centre of the triangle's bounding box, which
// extends half_width and half_height from it. Returns false if only the general loop can draw it.
inline bool prepare(Surface &surface, bool blend, float q, float u, float v,
                    float half_width, float half_height) noexcept {
  const float largest = std::max(std::max(std::max(std::fabs(surface.q_dx), std::fabs(surface.q_dy)),
      std::max(std::fabs(surface.u_dx), std::fabs(surface.u_dy))),
      std::max(std::fabs(surface.v_dx), std::fabs(surface.v_dy)));
  if(!(largest < 1e9f)) return false;
  const float q_reach = std::fabs(surface.q_dx) * half_width + std::fabs(surface.q_dy) * half_height;
  const float u_reach = std::fabs(surface.u_dx) * half_width + std::fabs(surface.u_dy) * half_height;
  const float v_reach = std::fabs(surface.v_dx) * half_width + std::fabs(surface.v_dy) * half_height;
  surface.regular = regular_values(q - q_reach, q + q_reach,
      std::max(std::fabs(u) + u_reach, std::fabs(v) + v_reach));
  surface.tinted = surface.red != 31 || surface.green != 63 || surface.blue != 31;
  // round(alpha * opacity / 255) >= minimum, solved for alpha.
  const uint32_t minimum = blend ? 1u : std::max<uint32_t>(surface.cutoff, 1u);
  const uint32_t lowest = surface.opacity ? (minimum * 255u - 127u + surface.opacity - 1u) / surface.opacity : 256u;
  surface.lowest_alpha = static_cast<uint16_t>(std::min<uint32_t>(lowest, 256u));
  return true;
}

inline uint16_t depth_at(const Surface &surface, const Span &span, int x) noexcept {
  const float depth = span.depth_row + (static_cast<float>(x) + 0.5f - surface.x_origin) * surface.depth_dx;
  return static_cast<uint16_t>(std::clamp(depth, 0.0f, depth_limit));
}

inline pixel_art_detail::Sample sample_pixel_art(const Surface &surface, float inverse, float u, float v) noexcept {
  const float width = std::clamp(std::fabs((surface.u_dx - u * surface.q_dx) * inverse) +
      std::fabs((surface.u_dy - u * surface.q_dy) * inverse), 1e-6f, 1.0f);
  const float height = std::clamp(std::fabs((surface.v_dx - v * surface.q_dx) * inverse) +
      std::fabs((surface.v_dy - v * surface.q_dy) * inverse), 1e-6f, 1.0f);
  return pixel_art_detail::sample(surface.pixels, surface.alpha, static_cast<uint16_t>(1u << surface.shift),
      surface.min_u, surface.min_v, surface.max_u, surface.max_v, u, v, width, height);
}

template<bool Blend, bool PixelArt, bool Effect = false>
inline void draw_scalar(const Surface &surface, Span span) noexcept {
  const bool constant_q = span.q + surface.q_dx == span.q;
  float inverse = constant_q ? 1.0f / span.q : 0.0f;
  for(int i = 0; i < span.count; ++i, span.q += surface.q_dx, span.u += surface.u_dx, span.v += surface.v_dx) {
    uint16_t depth = depth_at(surface, span, span.x + i);
    if constexpr(Effect) depth = static_cast<uint16_t>(depth + surface.depth_offset);
    if(depth <= (span.depth[i] & depth_mask)) continue;
    if(!constant_q) inverse = 1.0f / span.q;
    const float u = span.u * inverse, v = span.v * inverse;
    uint32_t texel, alpha = 255;
    if constexpr(PixelArt) {
      const auto sample = sample_pixel_art(surface, inverse, u, v);
      texel = sample.color;
      alpha = sample.alpha;
    } else {
      // The clamped coordinate is not negative, so truncating it rounds down.
      int column, row;
      if(Effect && surface.wrap) {
        column = static_cast<int>(u) & surface.max_u;
        row = static_cast<int>(v) & surface.max_v;
      } else {
        column = static_cast<int>(std::clamp(u, float(surface.min_u), float(surface.max_u)));
        row = static_cast<int>(std::clamp(v, float(surface.min_v), float(surface.max_v)));
      }
      const size_t index = (static_cast<size_t>(row) << surface.shift) | static_cast<size_t>(column);
      if(surface.alpha) alpha = surface.alpha[index];
      if(alpha < surface.lowest_alpha) continue;
      texel = surface.pixels[index];
    }
    if(alpha < surface.lowest_alpha) continue;
    uint32_t red = texel >> 11, green = (texel >> 5) & 63u, blue = texel & 31u;
    if(Effect && surface.swapped) std::swap(red, blue);
    if(surface.tinted) {
      red = divide<5>(red * surface.red);
      green = divide<6>(green * surface.green);
      blue = divide<5>(blue * surface.blue);
    }
    if constexpr(Blend) {
      const uint32_t cover = divide<8>(alpha * surface.opacity), old = span.frame[i];
      const uint32_t keep = 255u - (Effect ? divide<8>(cover * surface.hide) : cover);
      red = divide<8>((old >> 11) * keep + red * cover);
      green = divide<8>(((old >> 5) & 63u) * keep + green * cover);
      blue = divide<8>((old & 31u) * keep + blue * cover);
      if constexpr(Effect) {
        red = std::min<uint32_t>(red, 31u);
        green = std::min<uint32_t>(green, 63u);
        blue = std::min<uint32_t>(blue, 31u);
      }
    } else {
      span.depth[i] = depth;
    }
    span.frame[i] = static_cast<uint16_t>((red << 11) | (green << 5) | blue);
  }
}

#if BLIT3D_BILLBOARD_NEON
struct Floats8 {
  float32x4_t low, high;
};

// The sums value, value + step, value + step + step..., with the rounding of each addition. While
// they keep one sign and exponent, the spacing of floats is fixed and every addition rounds to the
// same multiple of it (round-to-even ties settle after one addition). The bits of the sums are then
// evenly spaced integers, so eight of them cost no more than one.
class RunningSum {
public:
  RunningSum(float value, float step) noexcept : value_(value), step_(step) {}

  bool constant() const noexcept { return value_ + step_ == value_; }

  // Call before the first of several groups.
  void measure() noexcept {
    const float next = value_ + step_;
    bits_ = bits(value_);
    const int32_t first = bits(next), second = bits(next + step_);
    even_ = 0;
    if(((bits_ ^ first) | (first ^ second)) >> 23 || second - first != first - bits_) return;
    spacing_ = second - first;
    const int32_t mantissa = bits_ & 0x7fffff;
    // reciprocals() is not exact for this one.
    if(mantissa == 0x7fffff) return;
    if(spacing_ == 0) {
      even_ = 1 << 30;
    } else {
      // Stay off both ends of the exponent's range, where rounding may already differ.
      const int32_t space = spacing_ > 0 ? 0x7ffffe - mantissa : mantissa - 1;
      if(space <= 0) return;
      even_ = static_cast<int>(static_cast<uint32_t>(space) / static_cast<uint32_t>(std::abs(spacing_)));
    }
    static constexpr int32_t steps[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    low_ = vmulq_n_s32(vld1q_s32(steps), spacing_);
    high_ = vaddq_s32(low_, vdupq_n_s32(4 * spacing_));
  }

  // Whether the next group and the sum after it are evenly spaced.
  bool even() const noexcept { return even_ >= 8; }
  Floats8 take_even() noexcept {
    const int32x4_t start = vdupq_n_s32(bits_);
    bits_ += 8 * spacing_;
    even_ -= 8;
    return {vreinterpretq_f32_s32(vaddq_s32(start, low_)), vreinterpretq_f32_s32(vaddq_s32(start, high_))};
  }
  // `more`: another group follows.
  void take_each(float *values, bool more) noexcept {
    sync();
    float sum = value_;
    for(int i = 0; i < 8; ++i) {
      values[i] = sum;
      sum += step_;
    }
    value_ = sum;
    if(more) measure();
  }
  Floats8 take(bool more) noexcept {
    if(even()) return take_even();
    float values[8];
    take_each(values, more);
    return {vld1q_f32(values), vld1q_f32(values + 4)};
  }
  void skip(int count) noexcept {
    while(count > 0) {
      if(even_ > 0) {
        const int run = std::min(count, even_);
        bits_ += run * spacing_;
        even_ -= run;
        count -= run;
      } else {
        sync();
        value_ += step_;
        --count;
        measure();
      }
    }
  }

private:
  static int32_t bits(float value) noexcept {
    int32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
  }
  void sync() noexcept {
    if(measured()) std::memcpy(&value_, &bits_, sizeof(value_));
  }
  bool measured() const noexcept { return even_ >= 0; }

  float value_, step_;
  int32_t bits_ = 0, spacing_ = 0;
  // Sums after the current one that are evenly spaced; negative before measure().
  int even_ = -1;
  int32x4_t low_ = vdupq_n_s32(0), high_ = vdupq_n_s32(0);
};

// 1 / q as a division rounds it. Checked for every mantissa: only one with all bits set differs, and
// RunningSum never returns that one from an evenly spaced group.
inline float32x4_t reciprocals(float32x4_t q) noexcept {
#if defined(__aarch64__)
  return vdivq_f32(vdupq_n_f32(1.0f), q);
#elif defined(__ARM_FEATURE_FMA)
  const float32x4_t one = vdupq_n_f32(1.0f);
  float32x4_t inverse = vrecpeq_f32(q);
  float32x4_t error = vfmsq_f32(one, q, inverse);
  error = vfmaq_f32(error, error, error);
  inverse = vfmaq_f32(inverse, inverse, error);
  return vfmaq_f32(inverse, inverse, vfmsq_f32(one, q, inverse));
#else
  float values[4];
  vst1q_f32(values, q);
  for(float &value : values) value = 1.0f / value;
  return vld1q_f32(values);
#endif
}

inline Floats8 scale(const Floats8 &values, const Floats8 &factors) noexcept {
  return {vmulq_f32(values.low, factors.low), vmulq_f32(values.high, factors.high)};
}
// Whole texels clamped to [low, high]. Narrowing saturates, and low is not negative, so values
// outside the rectangle end at its edge and truncation rounds down inside it.
inline uint16x8_t texels(const Floats8 &values, int16x8_t low, int16x8_t high) noexcept {
  const int16x8_t whole = vcombine_s16(vqmovn_s32(vcvtq_s32_f32(values.low)), vqmovn_s32(vcvtq_s32_f32(values.high)));
  return vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(whole, low), high));
}
// Whole texels of a picture that repeats.
inline uint16x8_t wrapped_texels(const Floats8 &values, int32_t mask) noexcept {
  const int32x4_t bits = vdupq_n_s32(mask);
  return vreinterpretq_u16_s16(vcombine_s16(vmovn_s32(vandq_s32(vcvtq_s32_f32(values.low), bits)),
      vmovn_s32(vandq_s32(vcvtq_s32_f32(values.high), bits))));
}
inline uint16x8_t depths(float32x4_t centres, const Surface &surface, const Span &span) noexcept {
  const float32x4_t origin = vdupq_n_f32(surface.x_origin), row = vdupq_n_f32(span.depth_row);
  const auto four = [&](float32x4_t x) {
    return vmovn_u32(vminq_u32(vcvtq_u32_f32(vaddq_f32(row, vmulq_n_f32(vsubq_f32(x, origin), surface.depth_dx))),
        vdupq_n_u32(0x7ffe)));
  };
  return vcombine_u16(four(centres), four(vaddq_f32(centres, vdupq_n_f32(4.0f))));
}
// divide<Bits>() of eight values.
template<int Bits>
inline uint8x8_t divide8(uint16x8_t value) noexcept {
  value = vaddq_u16(value, vdupq_n_u16(1u << (Bits - 1)));
  return vshrn_n_u16(vsraq_n_u16(value, value, Bits), Bits);
}
template<>
inline uint8x8_t divide8<8>(uint16x8_t value) noexcept { return vraddhn_u16(value, vrshrq_n_u16(value, 8)); }

struct Channels {
  uint8x8_t red, green, blue;
};
inline Channels split(uint16x8_t color) noexcept {
  return {vshr_n_u8(vshrn_n_u16(color, 8), 3), vand_u8(vshrn_n_u16(color, 5), vdup_n_u8(63)),
      vand_u8(vmovn_u16(color), vdup_n_u8(31))};
}
inline uint16x8_t join(const Channels &color) noexcept {
  return vsliq_n_u16(vsliq_n_u16(vmovl_u8(color.blue), vmovl_u8(color.green), 5), vmovl_u8(color.red), 11);
}
inline Channels tint(const Channels &color, const Surface &surface) noexcept {
  return {divide8<5>(vmull_u8(color.red, vdup_n_u8(surface.red))),
      divide8<6>(vmull_u8(color.green, vdup_n_u8(surface.green))),
      divide8<5>(vmull_u8(color.blue, vdup_n_u8(surface.blue)))};
}
inline uint8x8_t mix(uint8x8_t old, uint8x8_t keep, uint8x8_t color, uint8x8_t cover) noexcept {
  return divide8<8>(vmlal_u8(vmull_u8(old, keep), color, cover));
}

struct Word2 {
  uint32_t low, high;
};
inline Word2 words(uint8x8_t value) noexcept {
  const uint64_t both = vget_lane_u64(vreinterpret_u64_u8(value), 0);
  return {static_cast<uint32_t>(both), static_cast<uint32_t>(both >> 32)};
}
inline uint8x8_t bytes(const Word2 &value) noexcept {
  return vreinterpret_u8_u64(vcreate_u64(value.low | static_cast<uint64_t>(value.high) << 32));
}

// Loads at four 16-bit addresses.
inline uint32_t gather(const uint8_t *from, const Word2 &at) noexcept {
  return from[at.low & 0xffffu] | static_cast<uint32_t>(from[at.low >> 16]) << 8 |
      static_cast<uint32_t>(from[at.high & 0xffffu]) << 16 | static_cast<uint32_t>(from[at.high >> 16]) << 24;
}
inline uint16x4_t gather(const uint16_t *from, const Word2 &at) noexcept {
  uint16x4_t result = vld1_dup_u16(from + (at.low & 0xffffu));
  result = vld1_lane_u16(from + (at.low >> 16), result, 1);
  result = vld1_lane_u16(from + (at.high & 0xffffu), result, 2);
  return vld1_lane_u16(from + (at.high >> 16), result, 3);
}

// Eight pixels at a time: depth first, then alpha, then colour, leaving as soon as none is left.
// Texel addresses pass through integer registers once, where each load can use them directly.
template<bool Blend, bool PixelArt, bool Effect = false>
inline void draw_neon(const Surface &surface, const Span &span) noexcept {
  static constexpr uint8_t lanes[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  static constexpr float centre[4] = {0.5f, 1.5f, 2.5f, 3.5f};
  uint16_t *depth = span.depth, *frame = span.frame;
  int count = span.count;

  // Depth rises or falls along the whole span, so equal ends mean one value.
  const uint16_t depth_offset = Effect ? surface.depth_offset : 0;
  const auto first_depth = static_cast<uint16_t>(depth_at(surface, span, span.x) + depth_offset);
  const auto last_depth = count > 1 ? static_cast<uint16_t>(depth_at(surface, span, span.x + count - 1) + depth_offset) : first_depth;
  const bool level = first_depth == last_depth;
  const uint16x8_t nearest = vdupq_n_u16(std::max(first_depth, last_depth));
  float32x4_t centres = vaddq_f32(vdupq_n_f32(static_cast<float>(span.x)), vld1q_f32(centre));

  RunningSum q(span.q, surface.q_dx), u(span.u, surface.u_dx), v(span.v, surface.v_dx);
  const bool constant_q = q.constant(), constant_row = constant_q && v.constant() && !PixelArt;
  const uint32_t stride = 1u << surface.shift;
  Floats8 inverse{vdupq_n_f32(0.0f), vdupq_n_f32(0.0f)};
  int first_row = surface.min_v;
  if(constant_q) {
    const float value = 1.0f / span.q;
    inverse.low = inverse.high = vdupq_n_f32(value);
    if(constant_row)
      first_row = Effect && surface.wrap ? static_cast<int>(span.v * value) & surface.max_v
          : static_cast<int>(std::clamp(span.v * value, float(surface.min_v), float(surface.max_v)));
  }
  const uint16_t *pixels = surface.pixels + static_cast<size_t>(first_row) * stride;
  const uint8_t *alpha = surface.alpha ? surface.alpha + static_cast<size_t>(first_row) * stride : nullptr;
  const int16x8_t low_u = vdupq_n_s16(static_cast<int16_t>(surface.min_u)), high_u = vdupq_n_s16(static_cast<int16_t>(surface.max_u));
  const int16x8_t low_v = vdupq_n_s16(static_cast<int16_t>(surface.min_v)), high_v = vdupq_n_s16(static_cast<int16_t>(surface.max_v));
  const uint8x8_t opacity = vdup_n_u8(surface.opacity);
  if(count > 8) {
    if(!constant_q) q.measure();
    u.measure();
    if(!constant_row) v.measure();
  }

  uint16_t depth_copy[8], frame_copy[8];
  int behind = 0;
  bool hidden = false;
  for(; count > 0; count -= 8, depth += 8, frame += 8, centres = vaddq_f32(centres, vdupq_n_f32(8.0f))) {
    uint16_t *depth_group = depth, *frame_group = frame;
    uint8x8_t inside = vdup_n_u8(255);
    const int size = std::min(count, 8);
    if(size < 8) {
      inside = vclt_u8(vld1_u8(lanes), vdup_n_u8(static_cast<uint8_t>(size)));
      if(span.room - (span.count - count) < 8) {
        std::memcpy(depth_copy, depth, static_cast<size_t>(size) * 2);
        std::memcpy(frame_copy, frame, static_cast<size_t>(size) * 2);
        depth_group = depth_copy;
        frame_group = frame_copy;
      }
    }
    const uint16x8_t stored = vandq_u16(vld1q_u16(depth_group), vdupq_n_u16(depth_mask));
    // After a hidden group, first try the span's nearest depth, which needs no arithmetic.
    Word2 visible{};
    if(hidden) {
      visible = words(vand_u8(vmovn_u16(vcgtq_u16(nearest, stored)), inside));
      if(!(visible.low | visible.high)) {
        behind += 8;
        continue;
      }
    }
    uint16x8_t values = level ? nearest : depths(centres, surface, span);
    if constexpr(Effect) if(!level) values = vaddq_u16(values, vdupq_n_u16(depth_offset));
    visible = words(vand_u8(vmovn_u16(vcgtq_u16(values, stored)), inside));
    hidden = !(visible.low | visible.high);
    if(hidden) {
      behind += 8;
      continue;
    }

    if(behind) {
      if(!constant_q) q.skip(behind);
      u.skip(behind);
      if(!constant_row) v.skip(behind);
      behind = 0;
    }
    const bool more = count > 8;
    if(!constant_q) {
      if(q.even()) {
        const Floats8 group = q.take_even();
        inverse = {reciprocals(group.low), reciprocals(group.high)};
      } else {
        float each[8];
        q.take_each(each, more);
        for(float &value : each) value = 1.0f / value;
        inverse = {vld1q_f32(each), vld1q_f32(each + 4)};
      }
    }
    const Floats8 sample_u = scale(u.take(more), inverse);
    Word2 cover = visible;
    uint16x8_t colors;
    if constexpr(PixelArt) {
      const Floats8 sample_v = scale(v.take(more), inverse);
      float at_u[8], at_v[8], inverses[8];
      vst1q_f32(at_u, sample_u.low);
      vst1q_f32(at_u + 4, sample_u.high);
      vst1q_f32(at_v, sample_v.low);
      vst1q_f32(at_v + 4, sample_v.high);
      vst1q_f32(inverses, inverse.low);
      vst1q_f32(inverses + 4, inverse.high);
      uint16_t sampled[8] = {};
      uint32_t covers[2] = {};
      for(int i = 0; i < size; ++i) {
        if(!((i < 4 ? visible.low : visible.high) >> (i & 3) * 8 & 1u)) continue;
        const auto sample = sample_pixel_art(surface, inverses[i], at_u[i], at_v[i]);
        sampled[i] = sample.color;
        covers[i >> 2] |= static_cast<uint32_t>(sample.alpha) << (i & 3) * 8;
      }
      cover = {covers[0], covers[1]};
      if(!(cover.low | cover.high)) continue;
      colors = vld1q_u16(sampled);
    } else {
      const bool wrap = Effect && surface.wrap;
      uint16x8_t address = wrap ? wrapped_texels(sample_u, surface.max_u) : texels(sample_u, low_u, high_u);
      if(!constant_row) {
        const Floats8 sample_v = scale(v.take(more), inverse);
        const uint16x8_t row = wrap ? wrapped_texels(sample_v, surface.max_v)
            : vsubq_u16(texels(sample_v, low_v, high_v), vreinterpretq_u16_s16(low_v));
        address = vorrq_u16(address, vshlq_u16(row, vdupq_n_s16(static_cast<int16_t>(surface.shift))));
      }
      const Word2 low = words(vreinterpret_u8_u16(vget_low_u16(address)));
      const Word2 high = words(vreinterpret_u8_u16(vget_high_u16(address)));
      if(alpha) {
        cover.low &= gather(alpha, low);
        cover.high &= gather(alpha, high);
        if(!(cover.low | cover.high)) continue;
      }
      colors = vcombine_u16(gather(pixels, low), gather(pixels, high));
    }

    uint8x8_t covers = bytes(cover);
    const uint16x8_t old = vld1q_u16(frame_group);
    if constexpr(Blend) {
      // Hidden pixels have no cover, which mixes them to exactly what they were.
      if(surface.opacity != 255) covers = divide8<8>(vmull_u8(covers, opacity));
      Channels color = split(colors);
      if(Effect && surface.swapped) std::swap(color.red, color.blue);
      if(surface.tinted) color = tint(color, surface);
      const Channels under = split(old);
      const uint8x8_t keep = vmvn_u8(Effect ? divide8<8>(vmull_u8(covers, vdup_n_u8(surface.hide))) : covers);
      Channels mixed{mix(under.red, keep, color.red, covers),
          mix(under.green, keep, color.green, covers), mix(under.blue, keep, color.blue, covers)};
      if constexpr(Effect)
        mixed = {vmin_u8(mixed.red, vdup_n_u8(31)), vmin_u8(mixed.green, vdup_n_u8(63)), vmin_u8(mixed.blue, vdup_n_u8(31))};
      vst1q_u16(frame_group, join(mixed));
    } else {
      const uint8x8_t draw = vcge_u8(covers, vdup_n_u8(static_cast<uint8_t>(surface.lowest_alpha)));
      const uint16x8_t write = vreinterpretq_u16_s16(vmovl_s8(vreinterpret_s8_u8(draw)));
      if(surface.tinted) colors = join(tint(split(colors), surface));
      vst1q_u16(frame_group, vbslq_u16(write, colors, old));
      vst1q_u16(depth_group, vbslq_u16(write, values, vld1q_u16(depth_group)));
    }
    if(frame_group != frame) {
      std::memcpy(depth, depth_copy, static_cast<size_t>(size) * 2);
      std::memcpy(frame, frame_copy, static_cast<size_t>(size) * 2);
    }
  }
}
#endif

template<bool Blend, bool PixelArt, bool Effect = false>
inline void draw(const Surface &surface, const Span &span) noexcept {
#if BLIT3D_BILLBOARD_NEON
  // Addresses are 16 bits from the rectangle's first row.
  if((static_cast<uint32_t>(surface.max_v - surface.min_v) << surface.shift | static_cast<uint32_t>(surface.max_u)) <= 0xffffu)
    return draw_neon<Blend, PixelArt, Effect>(surface, span);
#endif
  draw_scalar<Blend, PixelArt, Effect>(surface, span);
}

using Draw = void (*)(const Surface &, const Span &) noexcept;
inline Draw select(bool blend, bool pixel_art) noexcept {
  if(blend) return pixel_art ? draw<true, true> : draw<true, false>;
  return pixel_art ? draw<false, true> : draw<false, false>;
}

}

#undef BLIT3D_BILLBOARD_NEON
