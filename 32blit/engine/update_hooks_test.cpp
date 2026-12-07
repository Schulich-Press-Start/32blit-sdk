#include <gtest/gtest.h>
#include "engine.hpp"
#include "api_private.hpp"
#include "update_hooks.hpp"
#include <array>

namespace {
  struct Trace {
    std::array<uint32_t, 8> starts{};
    unsigned before = 0, after = 0;
    blit::UpdateObserverHandle victim{};
  };
  void before(void *context, uint32_t start, uint32_t step) {
    auto &trace = *static_cast<Trace *>(context);
    trace.starts[trace.before++] = start;
    EXPECT_EQ(step, 10u);
  }
  void after(void *context, uint32_t, uint32_t) {
    ++static_cast<Trace *>(context)->after;
  }
  void detach(void *context, uint32_t, uint32_t) {
    auto &trace = *static_cast<Trace *>(context);
    EXPECT_TRUE(blit::remove_update_observer(trace.victim));
  }
  unsigned updates = 0;
  void update(uint32_t) { ++updates; }
}

TEST(UpdateHooks, EveryCatchupStepHasAnIntervalAndRenderFraction) {
  Trace trace;
  const auto handle = blit::add_update_observer({&trace, before, after});
  ASSERT_TRUE(handle);
  const auto previous_update = blit::update;
  blit::update = update;
  blit::api_data.tick_function_changed = false;
  updates = 0;
  blit::detail::reset_fixed_update_clock();
  EXPECT_FLOAT_EQ(blit::fixed_update_alpha(1000), 1.0f);
  EXPECT_EQ(blit::tick(1000), 10);
  EXPECT_EQ(blit::tick(1010), 10);
  EXPECT_EQ(blit::tick(1035), 5);
  EXPECT_EQ(updates, 3u);
  EXPECT_EQ(trace.before, 3u);
  EXPECT_EQ(trace.after, 3u);
  EXPECT_EQ(trace.starts[0], 1000u);
  EXPECT_EQ(trace.starts[1], 1010u);
  EXPECT_EQ(trace.starts[2], 1020u);
  EXPECT_FLOAT_EQ(blit::fixed_update_alpha(1030), 0.0f);
  EXPECT_FLOAT_EQ(blit::fixed_update_alpha(1035), 0.5f);
  EXPECT_FLOAT_EQ(blit::fixed_update_alpha(1050), 1.0f);
  // Switching tick functions must not interpolate across inactive time.
  blit::api_data.tick_function_changed = true;
  blit::tick(2000);
  EXPECT_EQ(updates, 3u);
  EXPECT_FLOAT_EQ(blit::fixed_update_alpha(2000), 1.0f);
  blit::update = previous_update;
  EXPECT_TRUE(blit::remove_update_observer(handle));
}

TEST(UpdateHooks, RemovalDuringBeforePreventsStaleContextCallbacks) {
  Trace remover, victim;
  const auto removing = blit::add_update_observer({&remover, detach, after});
  ASSERT_TRUE(removing);
  remover.victim = blit::add_update_observer({&victim, before, after});
  ASSERT_TRUE(remover.victim);
  blit::detail::begin_fixed_update(20, 10);
  const auto replacement = blit::add_update_observer({&victim, before, after});
  ASSERT_TRUE(replacement);
  blit::detail::end_fixed_update(20, 10);
  EXPECT_EQ(victim.before, 0u);
  EXPECT_EQ(victim.after, 0u);
  EXPECT_EQ(remover.after, 1u);
  EXPECT_FALSE(blit::remove_update_observer(remover.victim));
  EXPECT_TRUE(blit::remove_update_observer(replacement));
  EXPECT_TRUE(blit::remove_update_observer(removing));
}

TEST(UpdateHooks, CapacityAndClockRolloverRemainBounded) {
  Trace trace;
  std::array<blit::UpdateObserverHandle, 16> handles;
  for(auto &handle : handles) {
    handle = blit::add_update_observer({&trace, nullptr, after});
    ASSERT_TRUE(handle);
  }
  EXPECT_FALSE(blit::add_update_observer({&trace, nullptr, after}));
  blit::detail::begin_fixed_update(UINT32_MAX - 4, 10);
  blit::detail::end_fixed_update(UINT32_MAX - 4, 10);
  EXPECT_FLOAT_EQ(blit::fixed_update_alpha(10), 0.5f);
  EXPECT_EQ(trace.after, 16u);
  for(const auto handle : handles) EXPECT_TRUE(blit::remove_update_observer(handle));
  EXPECT_FALSE(blit::add_update_observer({}));
  EXPECT_FALSE(blit::remove_update_observer({}));
}
