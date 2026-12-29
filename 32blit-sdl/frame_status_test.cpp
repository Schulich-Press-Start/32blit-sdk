#include "FrameStatus.hpp"
#include <gtest/gtest.h>

using blit::simulator::FrameStatus;
using blit::simulator::frame_status;

TEST(FrameStatus, IdleAndRedrawWaitsDoNotReportSlowOrFrozen) {
  // No active user callback: even an arbitrarily delayed redraw is healthy.
  EXPECT_EQ(frame_status(400, 0, 16667), FrameStatus::normal);
  EXPECT_EQ(frame_status(16667, 0, 16667), FrameStatus::normal);
}

TEST(FrameStatus, OverBudgetWorkIsSlowBeforeAndAfterCallbackCompletion) {
  EXPECT_EQ(frame_status(500, 16668, 16667), FrameStatus::slow);
  EXPECT_EQ(frame_status(16668, 0, 16667), FrameStatus::slow);
}

TEST(FrameStatus, FrozenRequiresAnActiveStalledCallbackNotAnOldSlowFrame) {
  EXPECT_EQ(frame_status(2000000, 0, 33334), FrameStatus::slow);
  EXPECT_EQ(frame_status(2000000, 999999, 33334), FrameStatus::slow);
  EXPECT_EQ(frame_status(400, 1000000, 33334), FrameStatus::frozen);
}

TEST(FrameStatus, CompletingStalledWorkAndRenderingAHealthyFrameRecovers) {
  EXPECT_EQ(frame_status(500, 1200000, 33334), FrameStatus::frozen);
  EXPECT_EQ(frame_status(1200000, 0, 33334), FrameStatus::slow);
  EXPECT_EQ(frame_status(500, 0, 33334), FrameStatus::normal);
}

TEST(FrameStatus, SlowThresholdFollowsTheChosenRenderBudget) {
  EXPECT_EQ(frame_status(20000, 0, 16667), FrameStatus::slow);
  EXPECT_EQ(frame_status(20000, 0, 33334), FrameStatus::normal);
  EXPECT_EQ(frame_status(500, 33334, 33334), FrameStatus::normal);
  EXPECT_EQ(frame_status(33335, 0, 33334), FrameStatus::slow);
}

