#include "math/interpolation.hpp"

#include <gtest/gtest.h>

// A range that does not start at zero catches dividing value instead of (value - start).
TEST(Lerp, MapsARangeThatDoesNotStartAtZero) {
  EXPECT_FLOAT_EQ(blit::lerp(10.0f, 10.0f, 20.0f, 0.0f, 100.0f), 0.0f);
  EXPECT_FLOAT_EQ(blit::lerp(15.0f, 10.0f, 20.0f, 0.0f, 100.0f), 50.0f);
  EXPECT_FLOAT_EQ(blit::lerp(20.0f, 10.0f, 20.0f, 0.0f, 100.0f), 100.0f);
  EXPECT_FLOAT_EQ(blit::lerp(99.0f, 10.0f, 20.0f, 0.0f, 100.0f), 100.0f);

  const auto middle = blit::lerp(15.0f, 10.0f, 20.0f, blit::Vec2(0, 10), blit::Vec2(10, 30));
  EXPECT_FLOAT_EQ(middle.x, 5.0f);
  EXPECT_FLOAT_EQ(middle.y, 20.0f);
  const auto first = blit::lerp(10.0f, 10.0f, 20.0f, blit::Vec2(0, 10), blit::Vec2(10, 30));
  EXPECT_FLOAT_EQ(first.x, 0.0f);
  EXPECT_FLOAT_EQ(first.y, 10.0f);
}
