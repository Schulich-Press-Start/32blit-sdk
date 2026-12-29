#pragma once

#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace sdk::profile_detail {
inline bool read_enabled() noexcept {
  const char *value = std::getenv("BLIT3D_CPU_PROFILE");
  return value && value[0] == '1' && value[1] == '\0';
}
inline bool enabled() noexcept {
  static const bool value = read_enabled();
  return value;
}
inline uint64_t nanoseconds(const timespec &value) noexcept {
  return uint64_t(value.tv_sec) * 1000000000 + uint64_t(value.tv_nsec);
}
struct Stamp {
  uint64_t wall = 0;
  uint64_t cpu = 0;
  bool cpu_valid = false;
};
inline Stamp mark() noexcept {
  timespec wall{}, cpu{};
  clock_gettime(CLOCK_MONOTONIC, &wall);
  const bool valid = clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu) == 0;
  return {nanoseconds(wall), nanoseconds(cpu), valid};
}
inline uint64_t resolution(clockid_t clock) noexcept {
  timespec value{};
  return clock_getres(clock, &value) == 0 ? nanoseconds(value) : 0;
}
struct Totals {
  uint64_t calls = 0;
  uint64_t wall_ns = 0;
  uint64_t cpu_ns = 0;
  uint64_t cpu_samples = 0;
  uint64_t max_wall_ns = 0;

  // CPU deltas are meaningful only for marks taken on the same thread.
  void add(Stamp begin, Stamp end) noexcept {
    add_wall(begin.wall, end.wall);
    if(begin.cpu_valid && end.cpu_valid) {
      cpu_ns += end.cpu - begin.cpu;
      ++cpu_samples;
    }
  }
  // Use for cross-thread dispatch latency; do not subtract unrelated CPU clocks.
  void add_wall(uint64_t begin, uint64_t end) noexcept {
    const uint64_t elapsed = end - begin;
    ++calls;
    wall_ns += elapsed;
    if(elapsed > max_wall_ns) max_wall_ns = elapsed;
  }
  void report(const char *owner, const char *stage) const noexcept {
    if(!calls) return;
    std::fprintf(stderr,
      "blit3d-cpu: owner=%s stage=%s calls=%llu wall_ms=%.6f cpu_ms=%.6f cpu_samples=%llu max_wall_ms=%.6f wall_resolution_ns=%llu cpu_resolution_ns=%llu\n",
      owner, stage, static_cast<unsigned long long>(calls),
      double(wall_ns) / 1000000.0, double(cpu_ns) / 1000000.0,
      static_cast<unsigned long long>(cpu_samples), double(max_wall_ns) / 1000000.0,
      static_cast<unsigned long long>(resolution(CLOCK_MONOTONIC)),
      static_cast<unsigned long long>(resolution(CLOCK_THREAD_CPUTIME_ID)));
  }
};
class Scope {
public:
  explicit Scope(Totals &totals) noexcept : totals_(enabled() ? &totals : nullptr) {
    if(totals_) begin_ = mark();
  }
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;
  ~Scope() { if(totals_) totals_->add(begin_, mark()); }
private:
  Totals *totals_;
  Stamp begin_;
};
}
#endif
