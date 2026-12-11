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
