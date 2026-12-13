#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace sdk::shadow_span_detail {

inline constexpr uint16_t clear_depth = 0x0000u;
inline constexpr uint16_t shadow_flag = 0x8000u;
inline constexpr uint16_t depth_max = 0x7ffeu;

struct alignas(4) Blend {
  uint32_t inv_a;
  uint32_t s_rb_a;
  uint32_t s_g_a;
};

inline uint16_t blend_pixel(uint16_t pixel, const Blend &blend) noexcept {
  const uint32_t rb = pixel & 0xf81fu;
  const uint32_t g = pixel & 0x07e0u;
  return static_cast<uint16_t>(
      (((rb * blend.inv_a + blend.s_rb_a) >> 6) & 0xf81fu) |
      (((g * blend.inv_a + blend.s_g_a) >> 6) & 0x07e0u));
}

inline bool eligible(uint16_t stored) noexcept {
  return stored != clear_depth && stored < shadow_flag;
}

inline uint16_t convert_depth(float depth_fixed) noexcept {
  return static_cast<uint16_t>(
      std::clamp(depth_fixed / 4096.0f, 0.0f, float(depth_max)));
}

inline bool depth_matches(uint16_t stored, float depth_fixed) noexcept {
  const uint16_t projected = convert_depth(depth_fixed);
  const int tolerance = (static_cast<int>(projected) >> 8) + 4;
  return std::abs(static_cast<int>(stored) - static_cast<int>(projected)) <= tolerance;
}

inline void shade_pixel(uint16_t &stored, uint16_t &pixel,
                        float depth_fixed, const Blend &blend) noexcept {
  if (eligible(stored) && depth_matches(stored, depth_fixed)) {
    pixel = blend_pixel(pixel, blend);
    stored |= shadow_flag;
  }
}

// Halfword accesses preserve the native pair ordering without uint32_t pointer
// punning or a four-byte alignment requirement. Depth/framebuffer spans are
// disjoint, as in the scan converter; no access extends past the supplied count.
inline void shade_pair(uint16_t *depth, uint16_t *pixels, float depth_fixed,
                       float step, const Blend &blend) noexcept {
  const uint16_t stored0 = depth[0];
  const uint16_t stored1 = depth[1];
  const bool write0 = eligible(stored0) && depth_matches(stored0, depth_fixed);
  const bool write1 = eligible(stored1) && depth_matches(stored1, depth_fixed + step);
  if (write0 || write1) {
    const uint16_t pixel0 = pixels[0];
    const uint16_t pixel1 = pixels[1];
    pixels[0] = write0 ? blend_pixel(pixel0, blend) : pixel0;
    pixels[1] = write1 ? blend_pixel(pixel1, blend) : pixel1;
    depth[0] = write0 ? static_cast<uint16_t>(stored0 | shadow_flag) : stored0;
    depth[1] = write1 ? static_cast<uint16_t>(stored1 | shadow_flag) : stored1;
  }
}

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
inline uint16x4_t blend_four(uint16x4_t pixels, const Blend &blend) noexcept {
  const uint32x4_t rb = vmovl_u16(vand_u16(pixels, vdup_n_u16(0xf81fu)));
  const uint32x4_t g = vmovl_u16(vand_u16(pixels, vdup_n_u16(0x07e0u)));
  const uint32x4_t blended_rb = vandq_u32(
      vshrq_n_u32(vaddq_u32(vmulq_n_u32(rb, blend.inv_a),
                            vdupq_n_u32(blend.s_rb_a)), 6),
      vdupq_n_u32(0xf81fu));
  const uint32x4_t blended_g = vandq_u32(
      vshrq_n_u32(vaddq_u32(vmulq_n_u32(g, blend.inv_a),
                            vdupq_n_u32(blend.s_g_a)), 6),
      vdupq_n_u32(0x07e0u));
  return vmovn_u32(vorrq_u32(blended_rb, blended_g));
}

inline void shade_four_eligible(uint16_t *depth, uint16_t *pixels,
                                uint16x4_t stored, float pair0, float pair1,
                                float step, const Blend &blend) noexcept {
  // Gather the two scalar pair bases, not base + lane * step. Power-of-two
  // scaling, clipping to [0,32766], and truncation match convert_depth exactly;
  // flushing a subnormal here also truncates to the same integer zero.
  const float32x2_t first = vset_lane_f32(pair0 + step, vdup_n_f32(pair0), 1);
  const float32x2_t second = vset_lane_f32(pair1 + step, vdup_n_f32(pair1), 1);
  const float32x4_t scaled = vmulq_n_f32(vcombine_f32(first, second), 1.0f / 4096.0f);
  const float32x4_t clipped = vminq_f32(
      vmaxq_f32(scaled, vdupq_n_f32(0.0f)), vdupq_n_f32(float(depth_max)));
  const uint16x4_t projected = vmovn_u32(vcvtq_u32_f32(clipped));
  const uint16x4_t tolerance = vadd_u16(vshr_n_u16(projected, 8), vdup_n_u16(4));
  const uint16x4_t writes = vcle_u16(vabd_u16(stored, projected), tolerance);
  const uint32x2_t write_words = vreinterpret_u32_u16(writes);
  if ((vget_lane_u32(write_words, 0) | vget_lane_u32(write_words, 1)) == 0)
    return;

  const uint16x4_t original = vld1_u16(pixels);
  vst1_u16(pixels, vbsl_u16(writes, blend_four(original, blend), original));
  vst1_u16(depth, vorr_u16(stored, vand_u16(writes, vdup_n_u16(shadow_flag))));
}
#endif

// x_start supplies the original scan converter's leading-halfword parity.
// Even an unaligned span retains its original single/pair/tail depth schedule.
// The scan converter supplies nonnegative counts and already-clipped row spans.
template<bool Neon>
inline void shade_span_impl(uint16_t *depth, uint16_t *pixels, int count,
                            int x_start, float depth_fixed, float step,
                            const Blend &blend) noexcept {
  if (count > 0 && (x_start & 1)) {
    shade_pixel(*depth, *pixels, depth_fixed, blend);
    depth_fixed += step;
    ++depth;
    ++pixels;
    --count;
  }
  const float pair_step = step * 2;

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
  if constexpr (Neon) {
    while (count >= 4) {
      const uint16x4_t stored = vld1_u16(depth);
      const uint16x4_t flags = vand_u16(
          vcgt_u16(stored, vdup_n_u16(clear_depth)),
          vclt_u16(stored, vdup_n_u16(shadow_flag)));
      const uint32x2_t flag_words = vreinterpret_u32_u16(flags);
      const uint32_t low_flags = vget_lane_u32(flag_words, 0);
      const uint32_t high_flags = vget_lane_u32(flag_words, 1);
      if ((low_flags | high_flags) == 0) {
        // Two additions, never depth_fixed += step * 4: rounding is observable.
        depth_fixed += pair_step;
        depth_fixed += pair_step;
      } else if (low_flags == 0xffffffffu && high_flags == 0xffffffffu) {
        const float pair0 = depth_fixed;
        depth_fixed += pair_step;
        const float pair1 = depth_fixed;
        depth_fixed += pair_step;
        shade_four_eligible(depth, pixels, stored, pair0, pair1, step, blend);
      } else {
        // Stop vector inspection once the row becomes mixed; scalar pairs
        // keep the same depth schedule without repeated mask overhead.
        break;
      }
      depth += 4;
      pixels += 4;
      count -= 4;
    }
  }
#endif

  while (count >= 2) {
    shade_pair(depth, pixels, depth_fixed, step, blend);
    depth_fixed += pair_step;
    depth += 2;
    pixels += 2;
    count -= 2;
  }
  if (count > 0)
    shade_pixel(*depth, *pixels, depth_fixed, blend);
}

inline void shade_span_scalar(uint16_t *depth, uint16_t *pixels, int count,
                              int x_start, float depth_fixed, float step,
                              const Blend &blend) noexcept {
  shade_span_impl<false>(depth, pixels, count, x_start, depth_fixed, step, blend);
}

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
inline void shade_span_neon(uint16_t *depth, uint16_t *pixels, int count,
                            int x_start, float depth_fixed, float step,
                            const Blend &blend) noexcept {
  shade_span_impl<true>(depth, pixels, count, x_start, depth_fixed, step, blend);
}
#endif

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
inline constexpr bool selected_uses_neon = true;
#else
inline constexpr bool selected_uses_neon = false;
#endif

inline void shade_span(uint16_t *depth, uint16_t *pixels, int count,
                       int x_start, float depth_fixed, float step,
                       const Blend &blend) noexcept {
  shade_span_impl<selected_uses_neon>(depth, pixels, count, x_start,
                                    depth_fixed, step, blend);
}

}
