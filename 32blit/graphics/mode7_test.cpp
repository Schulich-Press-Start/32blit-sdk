#include "graphics/mode7.hpp"
#include "../../libs/tests/support/api_stub.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>

// Surface and map code link the engine's file support, which refers to the port's API table.
namespace { const blit::APIConst test_api{}; }
BLIT_TEST_API(test_api)

namespace {
  const float fov = 1.5707964f;
  const float angle = 0.0f;
  const blit::Vec2 camera(400.0f, 460.0f);
  const float near_distance = 1.0f;
  const float far_distance = 1000.0f;
  const blit::Rect viewport(0, 0, 64, 48);
}

// The camera looks at world (400, 400), far outside the small map, so nothing may be drawn.
TEST(Mode7, DrawsNothingWhereTheMapHasNoTiles) {
  std::array<uint8_t, 64 * 48 * 3> pixels{};
  blit::Surface dest(pixels.data(), blit::PixelFormat::RGB, {64, 48});
  std::array<uint8_t, 16 * 16 * 3> tile_pixels{};
  blit::Surface tiles(tile_pixels.data(), blit::PixelFormat::RGB, {16, 16});

  blit::Map map(blit::Rect(0, 0, 4, 4));
  blit::MapLayer layer;
  layer.map = &map;

  blit::mode7(&dest, &tiles, &layer, fov, angle, camera, near_distance, far_distance, viewport);

  for(uint8_t value : pixels)
    ASSERT_EQ(value, 0);
}

TEST(Mode7, WorldToScaleMatchesTheProjection) {
  const blit::Vec2 point(400.0f, 400.0f);
  const blit::Vec2 beside(410.0f, 400.0f);
  const blit::Vec2 point_screen = blit::world_to_screen(point, fov, angle, camera, near_distance, far_distance, viewport);
  const blit::Vec2 beside_screen = blit::world_to_screen(beside, fov, angle, camera, near_distance, far_distance, viewport);
  const float scale = blit::world_to_scale(point, fov, angle, camera, near_distance, far_distance, viewport);

  // 10 world pixels across the view at depth 60 span 10 * scale screen pixels.
  EXPECT_NEAR(beside_screen.x - point_screen.x, 10.0f * scale, 0.01f);
  EXPECT_NEAR(scale, 64.0f / 120.0f, 0.001f);

  // Twice as far away, everything is drawn half as large.
  const float far_scale = blit::world_to_scale(blit::Vec2(400.0f, 340.0f), fov, angle, camera, near_distance, far_distance, viewport);
  EXPECT_NEAR(far_scale, scale / 2.0f, 0.001f);
}

TEST(Mode7, WorldToScaleIsZeroBehindTheCamera) {
  EXPECT_EQ(blit::world_to_scale(blit::Vec2(400.0f, 500.0f), fov, angle, camera, near_distance, far_distance, viewport), 0.0f);
}
