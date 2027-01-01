#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#include <arm_neon.h>
#define BLIT3D_EDGES_NEON 1
#else
#define BLIT3D_EDGES_NEON 0
#endif

// For code expanded once per specialization, whose call would spill every live float.
#if defined(__GNUC__)
#define BLIT3D_ALWAYS_INLINE inline __attribute__((always_inline))
#define BLIT3D_INLINE_LAMBDA __attribute__((always_inline))
#else
#define BLIT3D_ALWAYS_INLINE inline
#define BLIT3D_INLINE_LAMBDA
#endif

namespace sdk::raster_detail {
// Keep affine origins, scaled gradients, row stepping and span stepping wide
// until depth storage or shading. An offscreen origin and its x/y terms can
// exceed 32 bits even when their covered-pixel sum is in the original range.
using interpolated_fixed = std::int64_t;

// A linear plane's extrema on a rectangle occur at its four corners. Include
// the one-past span/row advances, four-pixel gradient multiples and the shader's
// Bayer addition, not just the samples that survive depth testing. Reject large
// slopes before forming the proof's sums, so the proof itself cannot overflow.
inline bool plane_fits_i32(interpolated_fixed origin, interpolated_fixed dx,
                           interpolated_fixed dy, int width, int rows,
                           int shader_margin = 0) noexcept {
  constexpr auto low = std::numeric_limits<std::int32_t>::min();
  constexpr auto high = std::numeric_limits<std::int32_t>::max();
  const auto upper = interpolated_fixed(high) - shader_margin;
  if (origin < low || origin > upper || dx < low / 4 || dx > high / 4 ||
      dy < low || dy > high) return false;
  const auto right = origin + dx * width;
  const auto bottom = origin + dy * rows;
  const auto corner = right + dy * rows;
  return right >= low && right <= upper && bottom >= low && bottom <= upper &&
         corner >= low && corner <= upper;
}

// Raster bounds are positive screen dimensions; coordinates are finite.
// Clipping makes conversion defined and avoids a libm call for every edge.
inline int clipped_ceil(float coordinate, int bound) noexcept {
  const float clipped = std::clamp(coordinate, 0.0f, float(bound));
  const int truncated = static_cast<int>(clipped);
  return truncated + int(float(truncated) < clipped);
}

/// @brief The pixels of one row whose centres lie between two edges: [first, end).
struct RowSpan {
  int first, end;
};

// Two triangle edges, in either order, stepped one row at a time. clipped_ceil never decreases, so
// clipping each edge and then ordering the results equals ordering the edges first. Both edges go
// through one NEON register: a VFP comparison and its flag transfer stall a Cortex-A7, and the
// scalar form needs seven of them per row.
class RowEdges {
public:
#if BLIT3D_EDGES_NEON
  RowEdges(float a, float b, float step_a, float step_b, int width) noexcept
      : x_(pair(a, b)), step_(pair(step_a, step_b)), limit_(vdup_n_f32(float(width))) {}
  void next() noexcept { x_ = vadd_f32(x_, step_); }
  RowSpan covered() const noexcept {
    const float32x2_t centre = vsub_f32(x_, vdup_n_f32(0.5f));
    const float32x2_t clipped = vmax_f32(vmin_f32(centre, limit_), vdup_n_f32(0.0f));
    const int32x2_t truncated = vcvt_s32_f32(clipped);
    // Truncation never exceeds a clipped value, so its error is positive or zero. Testing the bits
    // as an integer avoids GCC's scalar expansion of NEON float comparisons.
    const int32x2_t error = vreinterpret_s32_f32(vsub_f32(clipped, vcvt_f32_s32(truncated)));
    const int32x2_t ceiling = vsub_s32(truncated, vreinterpret_s32_u32(vcgt_s32(error, vdup_n_s32(0))));
    // One transfer of both lanes; each transfer waits for the NEON pipeline.
    const uint64_t both = vget_lane_u64(vreinterpret_u64_s32(ceiling), 0);
    const int a = int(uint32_t(both)), b = int(uint32_t(both >> 32));
    return {std::min(a, b), std::max(a, b)};
  }

private:
  static float32x2_t pair(float a, float b) noexcept {
    const float lanes[2] = {a, b};
    return vld1_f32(lanes);
  }
  float32x2_t x_, step_, limit_;
#else
  RowEdges(float a, float b, float step_a, float step_b, int width) noexcept
      : a_(a), b_(b), step_a_(step_a), step_b_(step_b), width_(width) {}
  void next() noexcept { a_ += step_a_; b_ += step_b_; }
  RowSpan covered() const noexcept {
    const int a = clipped_ceil(a_ - 0.5f, width_), b = clipped_ceil(b_ - 0.5f, width_);
    return {std::min(a, b), std::max(a, b)};
  }

private:
  float a_, b_, step_a_, step_b_;
  int width_;
#endif
};

// Calls draw(y, first, last) for every covered row of a triangle sorted by y. The halves share one
// loop so that draw is expanded once. A half less than a row tall covers at most one pixel centre,
// so the step of its edge is never used and no slope needs protecting from a tiny height.
template<class Draw>
BLIT3D_ALWAYS_INLINE void rasterize_rows(bool run_top, int top_start, int top_end,
                                         bool run_bottom, int bottom_start, int bottom_end,
                                         float x0, float y0, float x1, float y1, float x2, float y2,
                                         int width, Draw &&draw) noexcept {
  if (!run_top && !run_bottom) return;
  const float long_slope = (x2 - x0) / (y2 - y0);
  for (int half = run_top ? 0 : 1; half < (run_bottom ? 2 : 1); ++half) {
    const bool top = half == 0;
    const float from_x = top ? x0 : x1, from_y = top ? y0 : y1;
    const float short_slope = top ? (x1 - x0) / (y1 - y0) : (x2 - x1) / (y2 - y1);
    int y = top ? top_start : bottom_start;
    const int end = top ? top_end : bottom_end;
    const float centre = float(y) + 0.5f;
    RowEdges edges(x0 + long_slope * (centre - y0), from_x + short_slope * (centre - from_y),
                   long_slope, short_slope, width);
    for (; y < end; ++y, edges.next()) {
      const RowSpan span = edges.covered();
      if (span.first < span.end)
        draw(y, static_cast<std::int16_t>(span.first), static_cast<std::int16_t>(span.end - 1));
    }
  }
}
}

#undef BLIT3D_EDGES_NEON
