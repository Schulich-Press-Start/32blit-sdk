#pragma once
#include <algorithm>

namespace sdk::raster_detail {
// Raster bounds are positive screen dimensions; coordinates are finite.
// Clipping makes conversion defined and avoids a libm call for every edge.
inline int clipped_ceil(float coordinate, int bound) noexcept {
  const float clipped = std::clamp(coordinate, 0.0f, float(bound));
  const int truncated = static_cast<int>(clipped);
  return truncated + int(float(truncated) < clipped);
}
}
