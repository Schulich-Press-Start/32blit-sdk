#include "FrameStatus.hpp"
#include <gtest/gtest.h>

using blit::simulator::FrameStatus;
using blit::simulator::frame_status;

TEST(FrameStatus, IdleAndRedrawWaitsDoNotReportSlowOrFrozen) {
  // No active user callback: even an arbitrarily delayed redraw is healthy.
  EXPECT_EQ(frame_status(400, 0), FrameStatus::normal);
  EXPECT_EQ(frame_status(16600, 0), FrameStatus::normal);
}

TEST(FrameStatus, OverBudgetWorkIsSlowBeforeAndAfterCallbackCompletion) {
  EXPECT_EQ(frame_status(500, 16601), FrameStatus::slow);
  EXPECT_EQ(frame_status(16601, 0), FrameStatus::slow);
}

TEST(FrameStatus, FrozenRequiresAnActiveStalledCallbackNotAnOldSlowFrame) {
  EXPECT_EQ(frame_status(2000000, 0), FrameStatus::slow);
  EXPECT_EQ(frame_status(2000000, 999999), FrameStatus::slow);
  EXPECT_EQ(frame_status(400, 1000000), FrameStatus::frozen);
}

TEST(FrameStatus, CompletingStalledWorkAndRenderingAHealthyFrameRecovers) {
  EXPECT_EQ(frame_status(500, 1200000), FrameStatus::frozen);
  EXPECT_EQ(frame_status(1200000, 0), FrameStatus::slow);
  EXPECT_EQ(frame_status(500, 0), FrameStatus::normal);
}

TEST(FrameStatus, DelayedRenderingKeepsTheOriginalPhaseWithoutCatchupFrames) {
  using blit::simulator::advance_render_anchor;
  EXPECT_EQ(advance_render_anchor(0, 21), 20u);
  EXPECT_EQ(advance_render_anchor(20, 40), 40u);
  EXPECT_EQ(advance_render_anchor(40, 1005), 1000u);
  EXPECT_EQ(advance_render_anchor(1000, 1019), 1000u);
}

TEST(FrameStatus, RenderPhaseSurvivesTheMillisecondClockWrapping) {
  EXPECT_EQ(blit::simulator::advance_render_anchor(UINT32_MAX - 5, 14), 14u);
}
