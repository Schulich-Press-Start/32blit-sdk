#include <gtest/gtest.h>
#include "phase_timer.hpp"

#include <cstdint>

TEST(PhaseTimer, ElapsedStaysCorrectAcrossTheClockWrap) {
  blit::PhaseTimer timer;
  timer.start(UINT32_MAX - 99);
  EXPECT_EQ(timer.elapsed(150), 250u);
  EXPECT_FALSE(timer.after(251, 150));
  EXPECT_TRUE(timer.after(250, 150));
}
