#pragma once

#include "detail/effect_view.hpp"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

// Shared by the atmosphere kernel tests: a frame whose unused columns and surrounding rows are filled
// with a marker, so any write outside the picture is seen.
namespace effects_test {

[[noreturn]] inline void fail(const char *expression, const char *file, int line) {
  std::fprintf(stderr, "%s:%d: %s\n", file, line, expression);
  std::exit(1);
}
#define CHECK(x) do { if(!(x)) effects_test::fail(#x, __FILE__, __LINE__); } while(false)

inline constexpr uint16_t marker = 0xa5c3;

struct Frame {
  int width, height;
  size_t stride;
  std::vector<uint16_t> pixels, depth;

  Frame(int w, int h)
    : width(w), height(h), stride(size_t(w) + 5), pixels(stride * size_t(h + 2), marker), depth(stride * size_t(h + 2), marker) {}

  uint16_t &pixel(int x, int y) { return pixels[size_t(y + 1) * stride + size_t(x)]; }
  uint16_t &deep(int x, int y) { return depth[size_t(y + 1) * stride + size_t(x)]; }

  template<class Color, class Depth>
  void fill(Color &&color, Depth &&deep_at) {
    for(int y = 0; y < height; ++y)
      for(int x = 0; x < width; ++x) {
        pixel(x, y) = uint16_t(color(x, y));
        deep(x, y) = uint16_t(deep_at(x, y));
      }
  }
  sdk::effects::Band band(int first_row, int rows) {
    return {&pixel(0, first_row), stride, &deep(0, first_row), stride, width, first_row, rows};
  }
  template<class Draw>
  void draw(int bands, Draw &&paint) {
    for(int i = bands - 1; i >= 0; --i) {
      const int from = height * i / bands, to = height * (i + 1) / bands;
      if(to > from) paint(band(from, to - from));
    }
    check_margins();
  }
  void check_margins() {
    for(int y = -1; y <= height; ++y)
      for(int x = 0; x < int(stride); ++x)
        if(y < 0 || y == height || x >= width) CHECK(pixel(x, y) == marker && deep(x, y) == marker);
  }
  bool operator==(const Frame &other) const { return pixels == other.pixels && depth == other.depth; }
};

inline constexpr int widths[] = {1, 7, 8, 9, 45, 160, 163};

inline sdk::Camera3DValue camera(sdk::Vec3D eye, float yaw, float pitch) {
  constexpr float radians = 3.14159265f / 180.0f;
  const float flat = std::cos(pitch * radians);
  sdk::Camera3DValue result;
  result.position = eye;
  result.target = {eye.x - std::sin(yaw * radians) * flat, eye.y + std::sin(pitch * radians), eye.z - std::cos(yaw * radians) * flat};
  return result;
}
inline sdk::effects::View view(const sdk::Camera3DValue &camera, int width, int height) {
  sdk::effects::View result;
  CHECK(result.set(camera, width, height));
  return result;
}
// Noise for pixels, and depth with background, near and far parts.
inline void scramble(Frame &frame, uint32_t seed) {
  std::mt19937 random(seed);
  frame.fill([&](int, int) { return random(); },
             [&](int x, int y) { return (x / 11 + y / 7) % 3 == 0 ? 0 : random() % 5 == 0 ? random() % 32767 : random() % 900; });
}

}
