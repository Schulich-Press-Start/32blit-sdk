#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>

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
}
