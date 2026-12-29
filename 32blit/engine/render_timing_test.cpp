#include "engine/render_timing.hpp"
#include "engine/engine.hpp"
#include "../../libs/tests/support/api_stub.hpp"

#include <gtest/gtest.h>

namespace {
  const blit::APIConst timing_api{};
  unsigned updates = 0;
  unsigned presses = 0, releases = 0;

  class RenderTiming : public testing::Test {
  protected:
    void SetUp() override {
      previous_update = blit::update;
      ASSERT_TRUE(blit::set_render_rate(60));
    }
    void TearDown() override {
      blit::update = previous_update;
      blit::set_render_rate(60);
    }
  private:
    void (*previous_update)(uint32_t) = nullptr;
  };
}

BLIT_TEST_API(timing_api)

using blit::detail::RenderCadence;

TEST_F(RenderTiming, InvalidRatesLeaveThePreviousTargetUnchanged) {
  ASSERT_TRUE(blit::set_render_rate(30));
  EXPECT_EQ(blit::render_rate(), 30);
  for(const uint16_t invalid : {uint16_t(0), uint16_t(241), uint16_t(UINT16_MAX)}) {
    EXPECT_FALSE(blit::set_render_rate(invalid));
    EXPECT_EQ(blit::render_rate(), 30);
  }
  EXPECT_TRUE(blit::set_render_rate(1));
  EXPECT_EQ(blit::render_rate(), 1);
  EXPECT_TRUE(blit::set_render_rate(240));
  EXPECT_EQ(blit::render_rate(), 240);
}

TEST_F(RenderTiming, FractionalPeriodsDoNotDriftOrRenderEarly) {
  for(const uint16_t fps : {uint16_t(30), uint16_t(60), uint16_t(240)}) {
    RenderCadence cadence;
    constexpr uint64_t origin = 1234567;
    cadence.configure(origin, fps);
    for(uint64_t frame = 0; frame <= uint64_t(fps) * 10; ++frame) {
      const uint64_t deadline = origin + (frame * 1000000 + fps - 1) / fps;
      EXPECT_EQ(cadence.next_deadline_us(), deadline);
      if(frame) EXPECT_FALSE(cadence.due(deadline - 1));
      ASSERT_TRUE(cadence.due(deadline));
      cadence.advance(deadline, deadline);
      EXPECT_FALSE(cadence.due(deadline));
    }
  }
}

TEST_F(RenderTiming, ChangingRateReplacesAnOldDeadlineWithoutAnExtraImmediateFrame) {
  RenderCadence cadence;
  cadence.configure(0, 1);
  cadence.advance(0, 0);
  EXPECT_EQ(cadence.next_deadline_us(), 1000000u);
  cadence.configure(10000, 60);
  EXPECT_EQ(cadence.next_deadline_us(), 16667u);
  EXPECT_FALSE(cadence.due(10000));
  ASSERT_TRUE(cadence.due(16667));
  cadence.advance(16667, 16667);
  cadence.configure(17000, 30);
  EXPECT_EQ(cadence.next_deadline_us(), 50001u);
  EXPECT_FALSE(cadence.due(33334));
}

TEST_F(RenderTiming, LongStallsSkipMissedFramesAndRetainTheRationalPhase) {
  RenderCadence cadence;
  cadence.configure(0, 60);
  cadence.advance(0, 0);
  constexpr uint64_t resumed = 10000005;
  ASSERT_TRUE(cadence.due(resumed));
  cadence.advance(resumed, resumed);
  EXPECT_FALSE(cadence.due(resumed));
  EXPECT_EQ(cadence.next_deadline_us(), 10016667u);
  cadence.advance(10016667, 10016667);
  EXPECT_EQ(cadence.next_deadline_us(), 10033334u);
}

TEST_F(RenderTiming, OverBudgetCompletionStartsAFreshPhaseWithoutQueuedCatchup) {
  RenderCadence cadence;
  cadence.configure(0, 60);
  ASSERT_TRUE(cadence.due(0));
  cadence.advance(0, 75000);
  EXPECT_EQ(cadence.next_deadline_us(), 75000u);
  ASSERT_TRUE(cadence.due(75000));
  cadence.advance(75000, 76000);
  EXPECT_EQ(cadence.next_deadline_us(), 91667u);
  EXPECT_FALSE(cadence.due(76000));
}

TEST_F(RenderTiming, LateStartDoesNotLoseAWholeSlotWhenRenderingFitsItsPeriod) {
  for(const uint64_t display_minimum : {uint64_t(0), uint64_t(16667)}) {
    RenderCadence cadence;
    cadence.configure(0, 60, display_minimum);
    cadence.advance(2500, 17000);
    EXPECT_EQ(cadence.next_deadline_us(), 19167u);
    EXPECT_FALSE(cadence.due(19166));
    ASSERT_TRUE(cadence.due(19167));
    cadence.advance(19167, 32000);
    EXPECT_EQ(cadence.next_deadline_us(), 35834u);
    EXPECT_FALSE(cadence.due(32000));
  }
}

TEST_F(RenderTiming, SustainedSlowFramesDoNotSnapToAnIntegerDivisorOfTheTarget) {
  for(const uint16_t fps : {uint16_t(30), uint16_t(60), uint16_t(240)}) {
    for(const uint64_t extra_work : {uint64_t(333), uint64_t(17000)}) {
      RenderCadence cadence;
      cadence.configure(0, fps, 16667);
      const auto work = cadence.period_us() + extra_work;
      uint64_t now = 0;
      for(uint64_t frame = 0; frame < 60; ++frame) {
        ASSERT_TRUE(cadence.due(now));
        cadence.advance(now, now + work);
        now += work;
        EXPECT_EQ(cadence.next_deadline_us(), now);
      }
    }
  }
}

TEST_F(RenderTiming, NativeDisplayMinimumCapsOnlyTargetsFasterThanTheDisplay) {
  RenderCadence cadence;
  cadence.configure(0, 240, 16667);
  EXPECT_EQ(cadence.period_us(), 16667u);
  cadence.advance(0, 0);
  EXPECT_EQ(cadence.next_deadline_us(), 16667u);
  cadence.configure(1000, 30, 16667);
  EXPECT_EQ(cadence.period_us(), 33334u);
  EXPECT_EQ(cadence.next_deadline_us(), 33334u);
}

TEST_F(RenderTiming, LateFramesStillRespectTheNativePresentationMinimum) {
  RenderCadence cadence;
  cadence.configure(0, 240, 16667);
  cadence.advance(33000, 33100);
  EXPECT_EQ(cadence.next_deadline_us(), 49667u);
  EXPECT_FALSE(cadence.due(49666));
  EXPECT_TRUE(cadence.due(49667));
}

TEST_F(RenderTiming, MicrosecondCadenceSurvivesThePortsMillisecondClockWrapping) {
  RenderCadence cadence;
  constexpr uint64_t origin = uint64_t(UINT32_MAX - 5) * 1000;
  cadence.configure(origin, 60);
  cadence.advance(origin, origin);
  EXPECT_EQ(cadence.next_deadline_us(), origin + 16667);
  EXPECT_FALSE(cadence.due(origin + 16666));
  EXPECT_TRUE(cadence.due(origin + 16667));
}

TEST_F(RenderTiming, ThirtyAndSixtyRenderTargetsKeepRealFixedUpdatesAtOneHundredHertz) {
  blit::update = [](uint32_t) {
    ++updates;
    presses += (blit::api_data.buttons.pressed & 1u) != 0;
    releases += (blit::api_data.buttons.released & 1u) != 0;
  };
  updates = 0;
  // Prime the engine's fixed-update clock.
  blit::tick(1);
  uint32_t first_time = 2;
  for(const uint16_t fps : {uint16_t(30), uint16_t(60)}) {
    ASSERT_TRUE(blit::set_render_rate(fps));
    RenderCadence cadence;
    cadence.configure(uint64_t(first_time) * 1000, blit::render_rate());
    unsigned renders = 0;
    const auto updates_before = updates;
    presses = releases = 0;
    for(uint32_t offset = 0; offset < 1000; ++offset) {
      const auto now = first_time + offset;
      // At 30 Hz this entire tap happens between two rendered frames.
      blit::api_data.buttons.state = offset >= 2 && offset < 20 ? 1u : 0u;
      blit::tick(now);
      const auto now_us = uint64_t(now) * 1000;
      if(cadence.due(now_us)) {
        ++renders;
        cadence.advance(now_us, now_us);
      }
    }
    EXPECT_EQ(renders, fps);
    EXPECT_EQ(updates - updates_before, 100u);
    EXPECT_EQ(presses, 1u);
    EXPECT_EQ(releases, 1u);
    first_time += 1000;
  }
}

TEST_F(RenderTiming, MinimumEqualToTheTruncatedTargetPeriodKeepsTheRationalPeriod) {
  // 1000000 / 60 truncates to 16666 us; using it as the period would drift 2 us every three frames.
  RenderCadence cadence;
  cadence.configure(0, 60, 1000000 / 60);
  cadence.advance(0, 1000);
  EXPECT_EQ(cadence.next_deadline_us(), 16667u);
  cadence.advance(16667, 17000);
  EXPECT_EQ(cadence.next_deadline_us(), 33334u);
  cadence.advance(33334, 34000);
  EXPECT_EQ(cadence.next_deadline_us(), 50000u);
}
