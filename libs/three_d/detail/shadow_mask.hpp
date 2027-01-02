#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#define BLIT3D_SHADOW_NEON 1
#include <arm_neon.h>
#else
#define BLIT3D_SHADOW_NEON 0
#endif

namespace sdk::shadow_detail {

// Screen positions are integers in units of 2^-20 pixel. Coordinates up to `guard` pixels leave
// room for the difference of two of them in 32 bits.
inline constexpr int screen_fraction = 20;
inline constexpr int32_t screen_one = int32_t(1) << screen_fraction;
inline constexpr int32_t screen_half = screen_one / 2;
inline constexpr int guard = 1000;

struct ScreenVertex {
  int32_t x, y;
  uint32_t outside;
};

// First row or column whose centre is at or after the coordinate.
inline int first_center(int32_t coordinate) noexcept { return (coordinate + (screen_half - 1)) >> screen_fraction; }

// Ground depth of a whole frame in units of 2^-15. Sums wrap: only values at covered pixels,
// which lie in front of the near plane, have to fit.
struct GroundDepth {
  uint32_t origin = 0, dx = 0, dy = 0;
};
struct Blend {
  // The source in the channel order of the framebuffer, and its weight out of 64.
  uint16_t color = 0, weight = 0;
};

// A flat camera's stored depth as a function of a world position: linear, where a perspective one is one over the
// distance. Its steps are equally far apart everywhere.
struct FlatDepth {
  float x, y, z, constant;
};

// Whether the stored depth of a pixel is the receiving surface, whose depth there is `surface`. A share of a flat
// camera's depth would be a distance in metres, and darken what stands on the surface.
template<bool Flat = false>
inline bool on_surface(uint16_t stored, int surface) noexcept {
  const int tolerance = Flat ? 4 : (surface >> 8) + 4;
  // Zero is a cleared pixel. Each subtraction wraps to a large number below the range it tests.
  return uint32_t(stored) - 1u < 0x7fffu && uint32_t(int(stored) - surface + tolerance) <= uint32_t(2 * tolerance);
}
#if BLIT3D_SHADOW_NEON
template<bool Flat = false>
inline uint16x8_t on_surface(int16x8_t stored, int16x8_t surface) noexcept {
  const int16x8_t tolerance = Flat ? vdupq_n_s16(4) : vaddq_s16(vshrq_n_s16(surface, 8), vdupq_n_s16(4));
  const uint16x8_t near = vcleq_u16(vreinterpretq_u16_s16(vabdq_s16(stored, surface)), vreinterpretq_u16_s16(tolerance));
  return vandq_u16(near, vcgtq_s16(stored, vdupq_n_s16(0)));
}
// Channels times 64 to RGB565, keeping the whole part of each.
inline uint16x8_t pack_64ths(uint16x8_t r, uint16x8_t g, uint16x8_t b) noexcept {
  return vsriq_n_u16(vsriq_n_u16(vshlq_n_u16(r, 5), vshlq_n_u16(g, 4), 5), vshlq_n_u16(b, 5), 11);
}
#endif

// One bit per pixel of a band. Triangles of every caster set bits; shade() then visits each covered
// pixel once, so overlapping triangles and casters cost no depth reads and cannot darken twice.
// shade() leaves the mask empty for the next band.
template<int Width, int Rows>
class Mask {
  static_assert(Width > 0 && Width % 32 == 0 && Width <= guard && Rows > 0);
  static constexpr int words = Width / 32;

public:
  // Draws the rows [top, top + Rows) of a triangle whose vertices lie within the guard range.
  // An edge is the same function of its two vertices in every triangle and band, so neighbouring
  // triangles leave no gap between them.
  void fill(const ScreenVertex *a, const ScreenVertex *b, const ScreenVertex *c, int top) noexcept {
    if(b->y < a->y) std::swap(a, b);
    if(c->y < b->y) {
      std::swap(b, c);
      if(b->y < a->y) std::swap(a, b);
    }
    const int first = first_center(a->y), middle = first_center(b->y), last = first_center(c->y);
    const int begin = std::max(first, top), end = std::min(last, top + Rows);
    if(begin >= end) return;
    Edge along = edge(*a, *c, first, last, begin);
    if(begin < middle) {
      Edge upper = edge(*a, *b, first, middle, begin);
      fill_rows(begin - top, std::min(middle, end) - top, along, upper);
    }
    if(middle < end) {
      Edge lower = edge(*b, *c, middle, last, std::max(begin, middle));
      fill_rows(std::max(begin, middle) - top, end - top, along, lower);
    }
  }

  // `depth` and `pixels` start at screen row `top`. Only pixels on the ground plane change.
  template<bool Flat = false>
  void shade(const uint16_t *depth, uint16_t *pixels, int top, const GroundDepth &plane, const Blend &blend) noexcept {
    uint32_t *word = bits_;
#if BLIT3D_SHADOW_NEON
    static constexpr int32_t ramp_values[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    static constexpr uint16_t lane_values[8] = {1, 2, 4, 8, 16, 32, 64, 128};
    const int32x4_t ramp0 = vmulq_n_s32(vld1q_s32(ramp_values), int32_t(plane.dx));
    const int32x4_t ramp1 = vmulq_n_s32(vld1q_s32(ramp_values + 4), int32_t(plane.dx));
    const uint16x8_t lanes = vld1q_u16(lane_values);
    const uint16x8_t keep = vdupq_n_u16(uint16_t(64 - blend.weight));
    const uint16x8_t red = vdupq_n_u16(uint16_t((blend.color >> 11) * blend.weight));
    const uint16x8_t green = vdupq_n_u16(uint16_t(((blend.color >> 5) & 63) * blend.weight));
    const uint16x8_t blue = vdupq_n_u16(uint16_t((blend.color & 31) * blend.weight));
#else
    // Red and blue are far enough apart to be scaled together.
    const uint32_t keep = 64u - blend.weight;
    const uint32_t red_blue = (blend.color & 0xf81fu) * uint32_t(blend.weight), green = (blend.color & 0x07e0u) * uint32_t(blend.weight);
#endif
    for(int y = 0; y < Rows; ++y, depth += Width, pixels += Width) {
      const uint32_t row = plane.origin + uint32_t(top + y) * plane.dy;
      for(int i = 0; i < words; ++i, ++word) {
        uint32_t covered = *word;
        if(!covered) continue;
        *word = 0;
        for(int x = i * 32; covered; x += 8, covered >>= 8) {
          const uint32_t group = covered & 0xffu;
          if(!group) continue;
          const uint32_t start = row + uint32_t(x) * plane.dx;
#if BLIT3D_SHADOW_NEON
          const int32x4_t start4 = vdupq_n_s32(int32_t(start));
          const int16x8_t ground = vmaxq_s16(vcombine_s16(vqshrn_n_s32(vaddq_s32(start4, ramp0), 15),
                                                          vqshrn_n_s32(vaddq_s32(start4, ramp1), 15)), vdupq_n_s16(0));
          uint16x8_t write = on_surface<Flat>(vreinterpretq_s16_u16(vld1q_u16(depth + x)), ground);
          write = vandq_u16(write, vtstq_u16(vdupq_n_u16(uint16_t(group)), lanes));
          const uint8x8_t any = vmovn_u16(write);
          if(!vget_lane_u64(vreinterpret_u64_u8(any), 0)) continue;
          const uint16x8_t pixel = vld1q_u16(pixels + x);
          const uint16x8_t r = vmlaq_u16(red, vshrq_n_u16(pixel, 11), keep);
          const uint16x8_t g = vmlaq_u16(green, vandq_u16(vshrq_n_u16(pixel, 5), vdupq_n_u16(63)), keep);
          const uint16x8_t b = vmlaq_u16(blue, vandq_u16(pixel, vdupq_n_u16(31)), keep);
          vst1q_u16(pixels + x, vbslq_u16(write, pack_64ths(r, g, b), pixel));
#else
          uint32_t fixed = start;
          for(int lane = 0; lane < 8; ++lane, fixed += plane.dx) {
            if(!(group >> lane & 1u) || !on_ground<Flat>(depth[x + lane], fixed)) continue;
            const uint32_t pixel = pixels[x + lane];
            pixels[x + lane] = uint16_t((((pixel & 0xf81fu) * keep + red_blue) >> 6 & 0xf81fu) | (((pixel & 0x07e0u) * keep + green) >> 6 & 0x07e0u));
          }
#endif
        }
      }
    }
  }

  // Calls visit(stored depth, whether shade() would darken it) for every covered pixel. For work counters.
  template<class Visit>
  void observe(const uint16_t *depth, int top, const GroundDepth &plane, Visit &&visit) const {
    for(int y = 0; y < Rows; ++y)
      for(int x = 0; x < Width; ++x)
        if(covers(x, y)) {
          const uint16_t stored = depth[y * Width + x];
          visit(stored, on_ground(stored, plane.origin + uint32_t(top + y) * plane.dy + uint32_t(x) * plane.dx));
        }
  }

  bool covers(int x, int row) const noexcept { return bits_[row * words + x / 32] >> (x % 32) & 1u; }

private:
  struct Edge {
    uint32_t x, step;
  };

  // `first` and `last` bound the rows the edge crosses. Its column at each row is a whole number of
  // steps after the first one, whichever row a band starts at.
  static Edge edge(const ScreenVertex &a, const ScreenVertex &b, int first, int last, int row) noexcept {
    const float slope = float(b.x - a.x) / float(b.y - a.y);
    const float offset = float(first * screen_one + screen_half - a.y);
    Edge result{uint32_t(a.x + int32_t(offset * slope) + (screen_half - 1)), 0};
    // An edge that crosses one row may be too flat for its slope to fit, and needs no step.
    if(last - first > 1) {
      result.step = uint32_t(int32_t(slope * float(screen_one)));
      result.x += uint32_t(row - first) * result.step;
    }
    return result;
  }

  void fill_rows(int begin, int end, Edge &a, Edge &b) noexcept {
    uint32_t *row = bits_ + begin * words;
    uint32_t ax = a.x, bx = b.x;
    for(int y = begin; y < end; ++y, row += words, ax += a.step, bx += b.step) {
      int left = int32_t(ax) >> screen_fraction, right = int32_t(bx) >> screen_fraction;
      if(left > right) std::swap(left, right);
      left = std::max(left, 0);
      right = std::min(right, Width);
      if(left >= right) continue;
      --right;
      const uint32_t head = ~uint32_t(0) << (left & 31), tail = ~uint32_t(0) >> (31 - (right & 31));
      int word = left >> 5;
      const int last = right >> 5;
      if(word == last) {
        row[word] |= head & tail;
        continue;
      }
      row[word] |= head;
      while(++word < last) row[word] = ~uint32_t(0);
      row[last] |= tail;
    }
    a.x = ax;
    b.x = bx;
  }

  template<bool Flat = false>
  static bool on_ground(uint16_t stored, uint32_t fixed) noexcept {
    return on_surface<Flat>(stored, std::max(int(int32_t(fixed) >> 15), 0));
  }

  uint32_t bits_[words * Rows]{};
};

}
