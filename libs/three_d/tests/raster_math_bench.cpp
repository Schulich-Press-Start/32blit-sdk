#include "raster_math.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>

namespace {
constexpr int count = 8192;
std::array<float, count> coordinates;
std::array<int, count> result;
volatile uint64_t consumed = 0;
void barrier() { std::atomic_signal_fence(std::memory_order_seq_cst); }
int reference(float value) { return int(std::ceil(std::clamp(value, 0.0f, 320.0f))); }
int selected(float value) { return sdk::raster_detail::clipped_ceil(value, 320); }
template<int (*Round)(float)>
void run(const char *name) {
  using Clock = std::chrono::steady_clock;
  constexpr int batches = 128;
  barrier();
  const auto start = Clock::now();
  for (int batch = 0; batch < batches; ++batch) {
    for (int i = 0; i < count; ++i) result[i] = Round(coordinates[i]);
    barrier();
  }
  const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
  uint64_t checksum = 0;
  for (int value : result) checksum = checksum * 131 + unsigned(value);
  consumed = consumed ^ checksum;
  std::printf("raster_round path=%s ns_per_edge=%.3f checksum=%llu\n", name,
      double(elapsed) / (batches * count), static_cast<unsigned long long>(checksum));
}
}
int main() {
  uint32_t seed = 123456789u;
  for (float &coordinate : coordinates) {
    seed = seed * 1664525u + 1013904223u;
    coordinate = float(int(seed % (324 * 1024)) - 2048) / 1024.0f;
    if (reference(coordinate) != selected(coordinate)) return 1;
  }
  run<reference>("original_ceil");
  run<selected>("bounded_cast");
}
