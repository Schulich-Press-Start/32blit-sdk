#include "graphics/surface.hpp"
#include "engine/api_private.hpp"

#include <gtest/gtest.h>

#include <array>
#include <string>

// Surface code links the engine's file support, which refers to the port's API table.
namespace {
  const blit::APIConst test_api{};
  blit::APIData test_api_data;
}
namespace blit {
  const APIConst &api = test_api;
  APIData &api_data = test_api_data;
}

namespace {
  // An 8x6 RGB canvas, read back as one character per pixel: '.' untouched, 'B' border, 'F' fill.
  struct Canvas {
    std::array<uint8_t, 8 * 6 * 3> pixels{};
    blit::Surface surface{pixels.data(), blit::PixelFormat::RGB, {8, 6}};

    std::string row(int y) {
      std::string text;
      for(int x = 0; x < 8; ++x) {
        const auto pen = surface.get_pixel(blit::Point(x, y));
        if(pen.r == 200) text += 'B';
        else if(pen.g == 100) text += 'F';
        else text += '.';
      }
      return text;
    }
  };

  const blit::Pen border(200, 0, 0), fill(0, 100, 0);
}

TEST(DrawFrame, FillsInsideABorderOfTheGivenThickness) {
  Canvas canvas;
  canvas.surface.pen = blit::Pen(1, 2, 3);
  blit::draw_frame(canvas.surface, blit::Rect(1, 0, 6, 6), border, fill, 2);
  EXPECT_EQ(canvas.row(0), ".BBBBBB.");
  EXPECT_EQ(canvas.row(1), ".BBBBBB.");
  EXPECT_EQ(canvas.row(2), ".BBFFBB.");
  EXPECT_EQ(canvas.row(3), ".BBFFBB.");
  EXPECT_EQ(canvas.row(5), ".BBBBBB.");
  // The caller's pen is left as it was.
  EXPECT_EQ(canvas.surface.pen.r, 1);
}

TEST(DrawOutline, LeavesTheInsideAndRespectsTheClip) {
  Canvas canvas;
  canvas.surface.clip = blit::Rect(0, 0, 8, 3);
  blit::draw_outline(canvas.surface, blit::Rect(0, 0, 5, 5), border);
  EXPECT_EQ(canvas.row(0), "BBBBB...");
  EXPECT_EQ(canvas.row(1), "B...B...");
  EXPECT_EQ(canvas.row(2), "B...B...");
  // Below the clip.
  EXPECT_EQ(canvas.row(3), "........");
  EXPECT_EQ(canvas.row(4), "........");
}

TEST(DrawOutline, ABorderWiderThanHalfFillsTheRectangle) {
  Canvas canvas;
  blit::draw_outline(canvas.surface, blit::Rect(0, 0, 4, 3), border, 2);
  EXPECT_EQ(canvas.row(0), "BBBB....");
  EXPECT_EQ(canvas.row(1), "BBBB....");
  EXPECT_EQ(canvas.row(2), "BBBB....");
  blit::draw_outline(canvas.surface, blit::Rect(5, 0, 2, 2), fill, 0);
  EXPECT_EQ(canvas.row(0), "BBBB....");
}
