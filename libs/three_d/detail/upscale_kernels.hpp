#pragma once
// Private to Blit3D: the 2x enlargement kernels behind upscale3d(). `Simd` false selects the scalar
// code on every target, so the tests can compare the two.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace sdk::upscale_detail {
  /// @brief Whether this build has the NEON kernels.
#if defined(__ARM_NEON)
  constexpr bool has_simd = true;
#else
  constexpr bool has_simd = false;
#endif

#if defined(__ARM_NEON)
  /// @brief Writes eight pixels as 2x2 blocks.
  inline void store_doubled(uint16_t *top, uint16_t *bottom, uint16x8_t pixels) noexcept {
    const uint16x8x2_t pairs = vzipq_u16(pixels, pixels);
    vst1q_u16(top, pairs.val[0]);
    vst1q_u16(top + 8, pairs.val[1]);
    vst1q_u16(bottom, pairs.val[0]);
    vst1q_u16(bottom + 8, pairs.val[1]);
  }
#endif

  /// @brief Every pixel becomes a 2x2 block.
  template<bool Simd>
  void nearest(const uint16_t *source, size_t source_stride, int width, int height, uint16_t *target,
               size_t target_stride) noexcept {
    for(int y = 0; y < height; ++y, source += source_stride, target += 2 * target_stride) {
      uint16_t *const below = target + target_stride;
      int x = 0;
#if defined(__ARM_NEON)
      if constexpr(Simd)
        for(; x + 8 <= width; x += 8) store_doubled(target + 2 * x, below + 2 * x, vld1q_u16(source + x));
#endif
      for(; x < width; ++x) {
        const uint32_t pair = source[x] * 0x10001u;
        std::memcpy(target + 2 * x, &pair, sizeof(pair));
        std::memcpy(below + 2 * x, &pair, sizeof(pair));
      }
    }
  }

  /// @brief The contrast below which nothing is blended.
  // Colour difference: twice the red and green steps plus the blue steps, 0 to 219, so it fits a byte.
  // Green has twice as many steps as the others, which weighs it highest, as the eye does.
  // An edge must exceed this plus twice the difference between the two pixels blended toward. The
  // renderer's ordered dither differs by at most one or two steps a channel (5 to 10 here).
  constexpr int edge_threshold = 24;
  /// @brief Columns handled at a time. The row buffers live on the stack, so this bounds them to 3 KB.
  constexpr int strip_width = 320;

  /// @brief Bytes from one plane of a Row to the next.
  // A multiple of 16 keeps the plane offsets short enough for one ARM instruction.
  constexpr int plane = strip_width + 16;
  /// @brief One source row as byte planes, with one pixel more at each end: index x + 1 holds column x.
  struct Row {
    /// @brief Twice the red steps, twice the green steps, then the blue steps.
    uint8_t bytes[3 * plane];

    /// @brief Stores one pixel.
    void put(int index, unsigned pixel) noexcept {
      bytes[index] = uint8_t((pixel & 31) << 1);
      bytes[index + plane] = uint8_t((pixel >> 5 & 63) << 1);
      bytes[index + 2 * plane] = uint8_t(pixel >> 11);
    }
  };

  /// @brief Unpacks columns [first, first + count) of a `width` wide row. The picture's own border pixels repeat past it.
  template<bool Simd>
  void unpack(const uint16_t *source, int width, int first, int count, Row &row) noexcept {
    row.put(0, source[first ? first - 1 : 0]);
    row.put(count + 1, source[std::min(first + count, width - 1)]);
    source += first;
    int x = 0;
#if defined(__ARM_NEON)
    if constexpr(Simd)
      for(; x + 16 <= count; x += 16) {
        const uint16x8_t a = vld1q_u16(source + x), b = vld1q_u16(source + x + 8);
        uint8_t *const out = row.bytes + 1 + x;
        vst1q_u8(out, vandq_u8(vcombine_u8(vmovn_u16(vshlq_n_u16(a, 1)), vmovn_u16(vshlq_n_u16(b, 1))), vdupq_n_u8(62)));
        vst1q_u8(out + plane, vandq_u8(vcombine_u8(vshrn_n_u16(a, 4), vshrn_n_u16(b, 4)), vdupq_n_u8(126)));
        vst1q_u8(out + 2 * plane, vshrq_n_u8(vcombine_u8(vshrn_n_u16(a, 8), vshrn_n_u16(b, 8)), 3));
      }
#endif
    for(; x < count; ++x) row.put(x + 1, source[x]);
  }

  /// @brief How different two pixels are, 0 to 219.
  inline int difference(const Row &a, int i, const Row &b, int j) noexcept {
    return std::abs(a.bytes[i] - b.bytes[j]) + std::abs(a.bytes[i + plane] - b.bytes[j + plane]) +
           std::abs(a.bytes[i + 2 * plane] - b.bytes[j + 2 * plane]);
  }

  /// @brief Half the pixel, a quarter of each neighbour: a 45 degree edge covers half of the corner quarter.
  inline uint16_t blend(const Row &row, int i, const Row &a, int j, const Row &b, int k) noexcept {
    const auto mix = [&](int offset) {
      const unsigned toward = (unsigned(a.bytes[j + offset]) + b.bytes[k + offset] + 1) >> 1;
      return (row.bytes[i + offset] + toward + 1) >> 1;
    };
    return uint16_t((mix(0) >> 1) | (mix(plane) >> 1) << 5 | mix(2 * plane) << 11);
  }

  /// @brief Enlarges one pixel, blending the corners that cut a stair step.
  inline void edge_pixel(const Row &above, const Row &row, const Row &below, int i, uint16_t pixel, uint16_t *top,
                         uint16_t *bottom) noexcept {
    top[0] = top[1] = bottom[0] = bottom[1] = pixel;
    // Like pixels on opposite sides mean a single pixel or a thin line, which a blend would wear away.
    const int through = std::min(difference(above, i, below, i), difference(row, i - 1, row, i + 1));
    if(through <= edge_threshold) return;
    const int up = difference(row, i, above, i), down = difference(row, i, below, i);
    const int left = difference(row, i, row, i - 1), right = difference(row, i, row, i + 1);
    const auto corner = [&](uint16_t &out, const Row &vertical, int to_vertical, int side, int to_side) {
      if(std::min({through, to_vertical, to_side}) > 2 * difference(vertical, i, row, side) + edge_threshold)
        out = blend(row, i, vertical, i, row, side);
    };
    corner(top[0], above, up, i - 1, left);
    corner(top[1], above, up, i + 1, right);
    corner(bottom[0], below, down, i - 1, left);
    corner(bottom[1], below, down, i + 1, right);
  }

#if defined(__ARM_NEON)
  /// @brief Sixteen pixels of a Row.
  struct Planes { uint8x16_t red, green, blue; };
  /// @brief Loads sixteen pixels from `pixel`, a position in the red plane.
  inline Planes load(const uint8_t *pixel) noexcept {
    return {vld1q_u8(pixel), vld1q_u8(pixel + plane), vld1q_u8(pixel + 2 * plane)};
  }
  /// @brief difference() of sixteen pixels.
  inline uint8x16_t difference(const Planes &a, const Planes &b) noexcept {
    return vabaq_u8(vabaq_u8(vabdq_u8(a.red, b.red), a.green, b.green), a.blue, b.blue);
  }
  /// @brief Whether any lane of a mask is set.
  inline bool any(uint8x16_t mask) noexcept {
    const uint8x8_t either = vorr_u8(vget_low_u8(mask), vget_high_u8(mask));
    return vget_lane_u64(vreinterpret_u64_u8(either), 0) != 0;
  }
  /// @brief The pixels whose corner between neighbours `a` and `b` is blended.
  inline uint8x16_t corner_mask(uint8x16_t strength, const Planes &a, const Planes &b) noexcept {
    const uint8x16_t near = difference(a, b);
    return vcgtq_u8(strength, vqaddq_u8(vqaddq_u8(near, near), vdupq_n_u8(edge_threshold)));
  }
  /// @brief Sixteen pixels as low and high bytes, which takes half the registers of whole pixels.
  struct Split { uint8x16_t low, high; };
  /// @brief The corners that `mask` selects, blended.
  inline Split corner(const Split &pixels, uint8x16_t mask, const Planes &p, const Planes &a, const Planes &b) noexcept {
    const uint8x16_t red = vshrq_n_u8(vrhaddq_u8(p.red, vrhaddq_u8(a.red, b.red)), 1);
    const uint8x16_t green = vshrq_n_u8(vrhaddq_u8(p.green, vrhaddq_u8(a.green, b.green)), 1);
    const uint8x16_t blue = vrhaddq_u8(p.blue, vrhaddq_u8(a.blue, b.blue));
    return {vbslq_u8(mask, vsliq_n_u8(red, green, 5), pixels.low),
            vbslq_u8(mask, vsliq_n_u8(vshrq_n_u8(green, 3), blue, 3), pixels.high)};
  }
  /// @brief Writes the left and right halves of sixteen pixels in turn.
  inline void store_halves(uint16_t *target, const Split &left, const Split &right) noexcept {
    const uint8x16x2_t a = vzipq_u8(left.low, left.high), b = vzipq_u8(right.low, right.high);
    vst2q_u16(target, {{vreinterpretq_u16_u8(a.val[0]), vreinterpretq_u16_u8(b.val[0])}});
    vst2q_u16(target + 16, {{vreinterpretq_u16_u8(a.val[1]), vreinterpretq_u16_u8(b.val[1])}});
  }
  /// @brief Writes sixteen enlarged pixels when a corner of any of them is blended; otherwise returns false.
  // Out of line, so that the common case keeps its values in registers.
  [[gnu::noinline]] inline bool edge_block(const uint8_t *above, const uint8_t *row, const uint8_t *below, const uint16_t *pixels,
                         uint16_t *top, uint16_t *bottom) noexcept {
    const Planes p = load(row), u = load(above), d = load(below), l = load(row - 1), r = load(row + 1);
    const uint8x16_t through = vminq_u8(difference(u, d), difference(l, r));
    const uint8x16_t up = vminq_u8(through, difference(p, u)), down = vminq_u8(through, difference(p, d));
    const uint8x16_t left = difference(p, l), right = difference(p, r);
    const uint8x16_t top_left = corner_mask(vminq_u8(up, left), u, l), top_right = corner_mask(vminq_u8(up, right), u, r);
    const uint8x16_t bottom_left = corner_mask(vminq_u8(down, left), d, l), bottom_right = corner_mask(vminq_u8(down, right), d, r);
    if(!any(vorrq_u8(vorrq_u8(top_left, top_right), vorrq_u8(bottom_left, bottom_right)))) return false;
    const uint16x8_t a = vld1q_u16(pixels), b = vld1q_u16(pixels + 8);
    const Split plain{vcombine_u8(vmovn_u16(a), vmovn_u16(b)), vcombine_u8(vshrn_n_u16(a, 8), vshrn_n_u16(b, 8))};
    store_halves(top, corner(plain, top_left, p, u, l), corner(plain, top_right, p, u, r));
    store_halves(bottom, corner(plain, bottom_left, p, d, l), corner(plain, bottom_right, p, d, r));
    return true;
  }
#endif

  /// @brief As nearest(), with the stair steps of strong edges softened.
  template<bool Simd>
  void edges(const uint16_t *source, size_t source_stride, int width, int height, uint16_t *target,
             size_t target_stride) noexcept {
    for(int first = 0; first < width; first += strip_width) {
      const int count = std::min(strip_width, width - first);
      Row rows[3];
      Row *above = &rows[0], *row = &rows[1], *below = &rows[2];
      unpack<Simd>(source, width, first, count, *row);
      *above = *row;
      for(int y = 0; y < height; ++y) {
        const uint16_t *const pixels = source + size_t(y) * source_stride;
        // Past the last row it repeats, so the border blends only with pixels of the picture.
        unpack<Simd>(y + 1 < height ? pixels + source_stride : pixels, width, first, count, *below);
        uint16_t *const top = target + size_t(2 * y) * target_stride + 2 * first, *const bottom = top + target_stride;
        int x = 0;
#if defined(__ARM_NEON)
        if constexpr(Simd)
          for(; x + 16 <= count; x += 16) {
            const uint8_t *const u = above->bytes + 1 + x, *const p = row->bytes + 1 + x, *const d = below->bytes + 1 + x;
            const uint8x16_t through = vminq_u8(difference(load(u), load(d)), difference(load(p - 1), load(p + 1)));
            const uint16x8_t first_half = vld1q_u16(pixels + first + x), second_half = vld1q_u16(pixels + first + x + 8);
            if(any(vcgtq_u8(through, vdupq_n_u8(edge_threshold))) && edge_block(u, p, d, pixels + first + x, top + 2 * x, bottom + 2 * x))
              continue;
            store_doubled(top + 2 * x, bottom + 2 * x, first_half);
            store_doubled(top + 2 * x + 16, bottom + 2 * x + 16, second_half);
          }
#endif
        for(; x < count; ++x)
          edge_pixel(*above, *row, *below, x + 1, pixels[first + x], top + 2 * x, bottom + 2 * x);
        Row *const spare = above;
        above = row;
        row = below;
        below = spare;
      }
    }
  }
}
