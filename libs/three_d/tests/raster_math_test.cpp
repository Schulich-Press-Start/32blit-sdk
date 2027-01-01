#include "raster_math.hpp"
#include <algorithm>
#include <array>
#include <initializer_list>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>
#include <vector>

static void check(bool condition) {
  if (!condition) { std::fprintf(stderr, "raster boundary mismatch\n"); std::exit(1); }
}

// The row loop this walker replaced: order the edges, clip with ceil, and step each half separately.
struct Row { int y, first, last; };
static bool operator==(const Row &a, const Row &b) { return a.y == b.y && a.first == b.first && a.last == b.last; }
static void reference_half(std::vector<Row> &rows, int from, int to, float long_x, float long_y, float long_slope,
                           float short_x, float short_y, float short_slope, int width) {
  const float centre = float(from) + 0.5f;
  float a = long_x + long_slope * (centre - long_y), b = short_x + short_slope * (centre - short_y);
  for (int y = from; y < to; ++y, a += long_slope, b += short_slope) {
    const auto edge = [&](float x) { return int(std::ceil(std::clamp(x - 0.5f, 0.0f, float(width)))); };
    const int first = edge(std::min(a, b)), last = edge(std::max(a, b)) - 1;
    if (first <= last) rows.push_back({y, first, last});
  }
}
static size_t rows_match_reference() {
  std::mt19937 random(7);
  size_t covered = 0;
  for (int i = 0; i < 200000; ++i) {
    const float size = i % 3 == 0 ? 2.0f : i % 3 == 1 ? 40.0f : 4000.0f;
    std::uniform_real_distribution<float> offset(-size, size), origin(-20.0f, 340.0f);
    std::array<std::array<float, 2>, 3> p;
    const float ox = origin(random), oy = origin(random) * 0.2f;
    for (auto &v : p) v = {ox + offset(random), oy + offset(random)};
    // Snap some coordinates onto pixel centres, and flatten some edges to less than a row.
    if (i % 5 == 0) for (auto &v : p) for (float &c : v) c = std::floor(c) + 0.5f;
    if (i % 7 == 0) p[1][1] = std::nextafter(p[0][1], 1000.0f);
    std::sort(p.begin(), p.end(), [](const auto &a, const auto &b) { return a[1] < b[1]; });
    const auto [a, b, c] = p;
    if (a[1] == c[1]) continue;
    const auto row = [](float y) { return sdk::raster_detail::clipped_ceil(y - 0.5f, 60); };
    const int top = row(a[1]), middle = row(b[1]), bottom = row(c[1]), width = 320;
    const float long_slope = (c[0] - a[0]) / (c[1] - a[1]);
    std::vector<Row> expected, actual;
    if (top < middle)
      reference_half(expected, top, middle, a[0], a[1], long_slope, a[0], a[1], (b[0] - a[0]) / (b[1] - a[1]), width);
    if (middle < bottom)
      reference_half(expected, middle, bottom, a[0], a[1], long_slope, b[0], b[1], (c[0] - b[0]) / (c[1] - b[1]), width);
    sdk::raster_detail::rasterize_rows(top < middle, top, middle, middle < bottom, middle, bottom,
        a[0], a[1], b[0], b[1], c[0], c[1], width,
        [&](int y, int16_t first, int16_t last) { actual.push_back({y, first, last}); });
    check(actual == expected);
    covered += actual.size();
  }
  return covered;
}
int main() {
  using sdk::raster_detail::clipped_ceil;
  using sdk::raster_detail::plane_fits_i32;
  constexpr auto low = std::numeric_limits<std::int32_t>::min();
  constexpr auto high = std::numeric_limits<std::int32_t>::max();
  check(plane_fits_i32(0, 100, -100, 320, 60, 960));
  check(plane_fits_i32(high - 960, 0, 0, 320, 60, 960));
  check(!plane_fits_i32(high - 959, 0, 0, 320, 60, 960));
  check(plane_fits_i32(low, 0, 0, 320, 60));
  check(!plane_fits_i32(low, -1, 0, 1, 1));
  check(!plane_fits_i32(high, 0, 1, 1, 1));
  check(!plane_fits_i32(high - 1, 1, 1, 1, 1));
  check(!plane_fits_i32(0, high / 4 + 1, 0, 1, 1));
  check(!plane_fits_i32(0, low / 4 - 1, 0, 1, 1));
  check(!plane_fits_i32(std::numeric_limits<std::int64_t>::max(), 1, 1, 320, 60));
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
  check(rows_match_reference() > 100000);
  std::puts("Raster pixel boundaries match the original clipping/ceil algorithm.");
}
