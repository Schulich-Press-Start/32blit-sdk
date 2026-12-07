#include "raster_math.hpp"
#include <initializer_list>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

static void check(bool condition) {
  if (!condition) { std::fprintf(stderr, "raster boundary mismatch\n"); std::exit(1); }
}
int main() {
  using sdk::raster_detail::clipped_ceil;
  // Half-pixel coverage: the left edge includes the first centre on the edge.
  check(clipped_ceil(0.5f - 0.5f, 320) == 0);
  check(clipped_ceil(std::nextafter(0.5f, 1.0f) - 0.5f, 320) == 1);
  check(clipped_ceil(-1000000.0f, 320) == 0);
  check(clipped_ceil(1000000.0f, 320) == 320);
  check(clipped_ceil(319.25f, 320) == 320);
  check(clipped_ceil(-0.0f, 320) == 0);
  check(clipped_ceil(std::numeric_limits<float>::denorm_min(), 320) == 1);
  // The reference is the production algorithm being replaced, not another
  // cast-based helper. Check every boundary and its adjacent representable values.
  const int bounds[] = {120, 160, 240, 272, 320, 480, 640};
  for (int bound : bounds) {
    for (int value = -2; value <= bound + 2; ++value) {
      for (float fraction : {0.0f, 0.25f, 0.5f, 0.75f}) {
        const float centre = float(value) + fraction;
        const float coordinates[] = {centre, std::nextafter(centre, -1000000.0f), std::nextafter(centre, 1000000.0f)};
        for (float coordinate : coordinates) {
          const int expected = int(std::ceil(std::clamp(coordinate, 0.0f, float(bound))));
          check(clipped_ceil(coordinate, bound) == expected);
        }
      }
    }
  }
  std::puts("Raster pixel boundaries match the original clipping/ceil algorithm.");
}
