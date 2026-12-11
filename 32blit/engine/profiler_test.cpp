#include "engine/profiler.hpp"
#include "engine/running_average.hpp"
#include "../../libs/tests/support/api_stub.hpp"

#include <gtest/gtest.h>

namespace { const blit::APIConst test_api = test_support::make_api(); }
BLIT_TEST_API(test_api)

TEST(RunningAverage, AddAllFillsTheBufferWithOneValue) {
  blit::RunningAverage<float> average(4);
  average.add(100.0f);
  average.add_all(8.0f);
  EXPECT_EQ(average.data_count(), 4u);
  EXPECT_EQ(average.count(), 4u);
  EXPECT_FLOAT_EQ(average.average(), 8.0f);
  for(std::size_t i = 0; i < 4; ++i)
    EXPECT_FLOAT_EQ(average[i], 8.0f);

  // The next value replaces the oldest of the four.
  average.add(12.0f);
  EXPECT_EQ(average.data_count(), 4u);
  EXPECT_FLOAT_EQ(average.average(), 9.0f);
  EXPECT_FLOAT_EQ(average[3], 12.0f);
}

TEST(ProfilerProbe, ClearWorksWithoutARunningAverage) {
  blit::ProfilerProbe probe("plain");
  ASSERT_EQ(probe.get_running_average(), nullptr);
  probe.start();
  test_support::clock_ms += 3;
  EXPECT_EQ(probe.store_elapsed_us(), 3000u);
  probe.clear();
  EXPECT_EQ(probe.elapsed_metrics().uElapsedUs, 0u);
  EXPECT_EQ(probe.elapsed_metrics().uMaxElapsedUs, 0u);
}

TEST(ProfilerProbe, ClearEmptiesTheRunningAverage) {
  blit::ProfilerProbe probe("averaged", 4);
  probe.start();
  test_support::clock_ms += 2;
  probe.store_elapsed_us();
  ASSERT_EQ(probe.get_running_average()->count(), 1u);
  probe.clear();
  EXPECT_EQ(probe.get_running_average()->count(), 0u);
}

TEST(Profiler, RemoveProbeDetachesOnlyThatProbe) {
  blit::Profiler profiler;
  blit::ProfilerProbe *first = profiler.add_probe("first");
  blit::ProfilerProbe *second = profiler.add_probe("second", 8);
  ASSERT_EQ(profiler.get_probe_count(), 2u);

  profiler.remove_probe(first);
  EXPECT_EQ(profiler.get_probe_count(), 1u);

  // A probe the profiler does not own is left alone.
  blit::ProfilerProbe outside("outside");
  profiler.remove_probe(&outside);
  EXPECT_EQ(profiler.get_probe_count(), 1u);

  // The remaining probe still works and clear_all_probes() reaches it.
  second->start();
  test_support::clock_ms += 1;
  EXPECT_EQ(second->store_elapsed_us(), 1000u);
  profiler.clear_all_probes();
  EXPECT_EQ(second->elapsed_metrics().uElapsedUs, 0u);

  profiler.remove_probe(second);
  EXPECT_EQ(profiler.get_probe_count(), 0u);
}
