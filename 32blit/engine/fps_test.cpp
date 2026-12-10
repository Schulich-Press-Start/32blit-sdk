#include "engine/fps.hpp"

#include <array>
#include <vector>

#include <gtest/gtest.h>

#ifdef BLIT_FPS_TEST_API
#include "engine/api_private.hpp"
namespace {
  const blit::APIConst fps_api{};
  blit::APIData fps_data;
}
namespace blit {
  const APIConst &api = fps_api;
  APIData &api_data = fps_data;
}
#endif

TEST(FrameRateCounter, FirstCompletionAnchorsAndWindowsShareTheirBoundary) {
  blit::FrameRateCounter counter;
  EXPECT_EQ(counter.fps_tenths(), 0u);
  for(uint32_t frame = 0; frame <= 60; ++frame)
    counter.frame(100 + frame * 1000 / 60);
  EXPECT_EQ(counter.fps_tenths(), 600u);
  for(uint32_t frame = 1; frame <= 30; ++frame)
    counter.frame(1100 + frame * 1000 / 30);
  EXPECT_EQ(counter.fps_tenths(), 300u);
}

TEST(FrameRateCounter, MeasuresCompletedCallbacksNotInstantaneousIntervals) {
  blit::FrameRateCounter counter;
  counter.frame(0);
  for(uint32_t frame = 1; frame <= 40; ++frame)
    counter.frame(frame * 10);
  counter.frame(1000);
  EXPECT_EQ(counter.fps_tenths(), 410u);
  counter.frame(1001);
  EXPECT_EQ(counter.fps_tenths(), 410u);
  counter.frame(2000);
  EXPECT_EQ(counter.fps_tenths(), 20u);
}

TEST(FrameRateCounter, SameMillisecondCallbacksAreNotDiscarded) {
  blit::FrameRateCounter counter;
  counter.frame(0);
  for(unsigned frame = 0; frame < 119; ++frame)
    counter.frame(0);
  counter.frame(1000);
  EXPECT_EQ(counter.fps_tenths(), 1200u);
}

TEST(FrameRateCounter, SlowRendersAndPausesReplaceStaleMeasurements) {
  blit::FrameRateCounter counter;
  counter.frame(100);
  counter.frame(2100);
  EXPECT_EQ(counter.fps_tenths(), 5u);
  counter.frame(12100);
  EXPECT_EQ(counter.fps_tenths(), 1u);
  for(uint32_t frame = 1; frame <= 60; ++frame)
    counter.frame(12100 + frame * 1000 / 60);
  EXPECT_EQ(counter.fps_tenths(), 600u);
  counter.frame(18100);
  EXPECT_EQ(counter.fps_tenths(), 2u);
}

TEST(FrameRateCounter, WrapAndClockDiscontinuitiesHaveDeterministicAnchors) {
  blit::FrameRateCounter counter;
  const uint32_t start = UINT32_MAX - 499;
  counter.frame(start);
  for(uint32_t frame = 1; frame <= 60; ++frame)
    counter.frame(start + frame * 1000 / 60);
  EXPECT_EQ(counter.fps_tenths(), 600u);
  counter.frame(400);
  EXPECT_EQ(counter.fps_tenths(), 0u);
  counter.frame(1400);
  EXPECT_EQ(counter.fps_tenths(), 10u);
  counter.frame(1400 + (uint32_t(1) << 31));
  EXPECT_EQ(counter.fps_tenths(), 0u);
  counter.frame(2400 + (uint32_t(1) << 31));
  EXPECT_EQ(counter.fps_tenths(), 10u);
}

TEST(FrameRateCounter, ResetDiscardsPartialWindowsAndOldRate) {
  blit::FrameRateCounter counter;
  counter.frame(0);
  counter.frame(1000);
  counter.frame(1500);
  counter.reset();
  EXPECT_EQ(counter.fps_tenths(), 0u);
  counter.frame(2000);
  counter.frame(3000);
  EXPECT_EQ(counter.fps_tenths(), 10u);
}

TEST(FrameRateCounter, RateArithmeticDoesNotOverflowAtHighRenderRates) {
  blit::FrameRateCounter counter;
  counter.frame(0);
  for(uint32_t frame = 1; frame <= 500000; ++frame)
    counter.frame(frame / 500);
  EXPECT_EQ(counter.fps_tenths(), 5000000u);
}

namespace {
  class FrameRateSurface : public testing::TestWithParam<blit::PixelFormat> {};
}

TEST_P(FrameRateSurface, DrawsRealLabelPixelsAndRestoresAllDrawingState) {
  constexpr blit::Size bounds(160, 32);
  const auto format = GetParam();
  std::vector<uint8_t> pixels(bounds.w * bounds.h * blit::pixel_format_stride[int(format)]);
  auto expected_pixels = pixels;
  std::array<blit::Pen, 256> palette;
  palette.fill(blit::Pen(127, 127, 127));
  palette[0] = blit::Pen(255, 255, 255);
  palette[2] = blit::Pen(31, 63, 95);
  palette[3] = blit::Pen(0, 0, 0);
  palette[7] = blit::Pen(255, 255, 255);
  blit::Surface surface(pixels.data(), format, bounds);
  blit::Surface expected(expected_pixels.data(), format, bounds);
  surface.palette = expected.palette = palette.data();
  surface.pen = expected.pen = format == blit::PixelFormat::P ? blit::Pen(2) : palette[2];
  surface.clear();
  expected.clear();

  std::array<uint8_t, bounds.w * bounds.h> mask_pixels{};
  blit::Surface mask(mask_pixels.data(), blit::PixelFormat::M, bounds);
  const blit::Pen original_pen(19, 23, 29, 37);
  const blit::Rect original_clip(110, 20, 8, 7);
  surface.pen = original_pen;
  surface.clip = original_clip;
  surface.alpha = 17;
  surface.mask = &mask;

  blit::FrameRateCounter counter;
  for(uint32_t frame = 0; frame <= 60; ++frame)
    counter.frame(frame * 1000 / 60);
  blit::draw_fps(surface, counter, blit::Point(2, 2));

  expected.pen = format == blit::PixelFormat::P ? blit::Pen(3) : blit::Pen(0, 0, 0);
  expected.text("Render FPS 60.0", blit::minimal_font, blit::Point(3, 3));
  expected.pen = format == blit::PixelFormat::P ? blit::Pen(7) : blit::Pen(255, 255, 255);
  expected.text("Render FPS 60.0", blit::minimal_font, blit::Point(2, 2));
  EXPECT_EQ(pixels, expected_pixels);
  EXPECT_TRUE(surface.pen == original_pen);
  EXPECT_EQ(surface.clip, original_clip);
  EXPECT_EQ(surface.alpha, 17);
  EXPECT_EQ(surface.mask, &mask);

  unsigned white = 0, black = 0;
  for(int y = 0; y < bounds.h; ++y) {
    for(int x = 0; x < bounds.w; ++x) {
      const auto colour = surface.get_pixel(blit::Point(x, y));
      white += colour.r >= 248 && colour.g >= 248 && colour.b >= 248;
      black += colour.r == 0 && colour.g == 0 && colour.b == 0;
    }
  }
  EXPECT_GT(white, 40u);
  EXPECT_GT(black, 40u);
  if(format != blit::PixelFormat::P) {
    surface.pixel(blit::Point(112, 22));
    EXPECT_EQ(pixels, expected_pixels);
  }
}

TEST(FrameRateCounter, DrawsTheWholePlaceholderBeforeTheFirstWindow) {
  constexpr blit::Size bounds(96, 12);
  std::vector<uint8_t> pixels(bounds.w * bounds.h * 3), expected_pixels(pixels.size());
  blit::Surface surface(pixels.data(), blit::PixelFormat::RGB, bounds);
  blit::Surface expected(expected_pixels.data(), blit::PixelFormat::RGB, bounds);

  blit::FrameRateCounter counter;
  counter.frame(0);
  blit::draw_fps(surface, counter, blit::Point(0, 0));

  expected.pen = blit::Pen(0, 0, 0);
  expected.text("Render FPS --.-", blit::minimal_font, blit::Point(1, 1));
  expected.pen = blit::Pen(255, 255, 255);
  expected.text("Render FPS --.-", blit::minimal_font, blit::Point(0, 0));
  EXPECT_EQ(pixels, expected_pixels);
}

TEST_P(FrameRateSurface, ClipsHudAtSurfaceEdgesWithoutTouchingGuardBytes) {
  constexpr blit::Size bounds(16, 16);
  const auto format = GetParam();
  const auto size = bounds.w * bounds.h * blit::pixel_format_stride[int(format)];
  std::vector<uint8_t> pixels(size + 32, 0xa5);
  std::array<blit::Pen, 256> palette{};
  palette[7] = blit::Pen(255, 255, 255);
  blit::Surface surface(pixels.data() + 16, format, bounds);
  surface.palette = palette.data();
  blit::FrameRateCounter counter;
  blit::draw_fps(surface, counter, blit::Point(-5, -2));
  for(unsigned i = 0; i < 16; ++i) {
    EXPECT_EQ(pixels[i], 0xa5);
    EXPECT_EQ(pixels[size + 16 + i], 0xa5);
  }
}

INSTANTIATE_TEST_SUITE_P(PixelFormats, FrameRateSurface,
  testing::Values(blit::PixelFormat::RGB, blit::PixelFormat::RGB565,
                  blit::PixelFormat::RGBA, blit::PixelFormat::P));
