#include "graphics/surface.hpp"
#include "../../libs/tests/support/api_stub.hpp"

#include <gtest/gtest.h>

#include <array>

// Surface code links the engine's file support, which refers to the port's API table.
namespace { const blit::APIConst test_api{}; }
BLIT_TEST_API(test_api)

namespace {
  // Row functions receive raw bytes: count pixels of three bytes each for RGB.
  void fill_row_white(uint8_t *p, int16_t count) {
    for(int i = 0; i < count * 3; ++i)
      p[i] = 255;
  }

  void copy_row(uint8_t *source, uint8_t *dest, int16_t count) {
    for(int i = 0; i < count * 3; ++i)
      dest[i] = source[i];
  }

  bool is_white(blit::Surface &surface, int x, int y) {
    const blit::Pen pen = surface.get_pixel(blit::Point(x, y));
    return pen.r == 255 && pen.g == 255 && pen.b == 255;
  }
}

TEST(SurfaceBlit, RGBARowsOntoRGB565MatchThePixelFormula) {
  // Every alpha, mixed with empty and solid runs, at every start and length around the group sizes.
  constexpr int w = 67, h = 256;
  static std::array<uint8_t, w * h * 4> source_pixels;
  static std::array<uint16_t, w * h> before, pixels;
  uint32_t seed = 1;
  const auto next = [&] { return seed = seed * 1664525u + 1013904223u, seed >> 16; };
  for(int y = 0; y < h; ++y)
    for(int x = 0; x < w; ++x) {
      uint8_t *p = &source_pixels[size_t(y * w + x) * 4];
      for(int c = 0; c < 3; ++c) p[c] = uint8_t(next());
      const int run = (x / (y & 4 ? 23 : 9) + y) % 4;
      p[3] = run == 0 ? 0 : run == 1 ? uint8_t(255 - (next() & 1)) : run == 2 ? uint8_t(y) : uint8_t(next());
      before[size_t(y * w + x)] = uint16_t(next());
    }
  blit::Surface source(source_pixels.data(), blit::PixelFormat::RGBA, {w, h});
  blit::Surface dest(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, {w, h});
  const auto mix = [](int s, int d, int a) { return d + ((a * (s - d) + 127) >> 8); };
  for(int left = 0; left < 9; ++left)
    for(int count : {1, 3, 4, 7, 8, 9, 15, 16, 17, 31, w - left}) {
      pixels = before;
      dest.blit(&source, blit::Rect(left, 0, count, h), blit::Point(left, 0));
      int wrong = 0;
      for(int y = 0; y < h; ++y)
        for(int x = 0; x < w; ++x) {
          const size_t k = size_t(y * w + x);
          const uint8_t *p = &source_pixels[k * 4];
          const int under = before[k], r = (under & 31) << 3, g = (under >> 5 & 63) << 2, b = (under >> 11) << 3, a = p[3] + 1;
          int expected = under;
          if(x >= left && x < left + count && p[3]) {
            const bool solid = a >= 255;
            expected = (solid ? p[0] : mix(p[0], r, a)) >> 3 | ((solid ? p[1] : mix(p[1], g, a)) >> 2) << 5 | ((solid ? p[2] : mix(p[2], b, a)) >> 3) << 11;
          }
          wrong += pixels[k] != expected;
        }
      EXPECT_EQ(wrong, 0) << "left " << left << " count " << count;
    }
}

TEST(SurfaceCustom, ModifyStepsWholeRowsOnRGBSurfaces) {
  std::array<uint8_t, 6 * 4 * 3> pixels{};
  blit::Surface surface(pixels.data(), blit::PixelFormat::RGB, {6, 4});

  surface.custom_modify(blit::Rect(1, 1, 3, 2), fill_row_white);

  for(int y = 0; y < 4; ++y) {
    for(int x = 0; x < 6; ++x) {
      const bool inside = x >= 1 && x < 4 && y >= 1 && y < 3;
      EXPECT_EQ(is_white(surface, x, y), inside) << x << "," << y;
    }
  }
}

TEST(SurfaceCustom, BlendStepsWholeRowsAndKeepsLargeClipOffsets) {
  std::array<uint8_t, 300 * 3 * 3> source_pixels{};
  blit::Surface source(source_pixels.data(), blit::PixelFormat::RGB, {300, 3});
  source.pen = blit::Pen(255, 255, 255);
  source.rectangle(blit::Rect(296, 1, 2, 2));

  std::array<uint8_t, 4 * 4 * 3> dest_pixels{};
  blit::Surface dest(dest_pixels.data(), blit::PixelFormat::RGB, {4, 4});

  // Drawn 296 pixels to the left, so clipping skips more than 255 source columns.
  dest.custom_blend(&source, blit::Rect(0, 0, 300, 3), blit::Point(-296, 0), copy_row);

  for(int y = 0; y < 4; ++y) {
    for(int x = 0; x < 4; ++x) {
      const bool inside = x < 2 && y >= 1 && y < 3;
      EXPECT_EQ(is_white(dest, x, y), inside) << x << "," << y;
    }
  }
}
