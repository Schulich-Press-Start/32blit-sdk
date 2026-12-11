#include "engine/tweening.hpp"
#include "../../libs/tests/support/api_stub.hpp"

#include <gtest/gtest.h>

namespace { const blit::APIConst test_api{}; }
BLIT_TEST_API(test_api)

// An ease-in starts slowly, so a quarter of the way through it is below the straight line.
TEST(TweenCurves, EaseInQuadStartsSlowly) {
  EXPECT_FLOAT_EQ(blit::tween_ease_in_quad(0, 10.0f, 50.0f, 100), 10.0f);
  EXPECT_FLOAT_EQ(blit::tween_ease_in_quad(25, 10.0f, 50.0f, 100), 12.5f);
  EXPECT_FLOAT_EQ(blit::tween_ease_in_quad(100, 10.0f, 50.0f, 100), 50.0f);
  EXPECT_LT(blit::tween_ease_in_quad(25, 0.0f, 1.0f, 100), blit::tween_linear(25, 0.0f, 1.0f, 100));
}

// An ease-out starts fast, so a quarter of the way through it is above the straight line.
TEST(TweenCurves, EaseOutQuadStartsFast) {
  EXPECT_FLOAT_EQ(blit::tween_ease_out_quad(0, 10.0f, 50.0f, 100), 10.0f);
  EXPECT_FLOAT_EQ(blit::tween_ease_out_quad(25, 10.0f, 50.0f, 100), 27.5f);
  EXPECT_FLOAT_EQ(blit::tween_ease_out_quad(100, 10.0f, 50.0f, 100), 50.0f);
  EXPECT_GT(blit::tween_ease_out_quad(25, 0.0f, 1.0f, 100), blit::tween_linear(25, 0.0f, 1.0f, 100));
}
