#include "raster_setup_fixture.hpp"
#include "Rendering/Pipeline/Rasterizer/Textured.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#if defined(__linux__)
#include <time.h>
#endif

namespace blit_checks::raster_setup {

bool draw_triangle(const Triangle &triangle, const pip3D::Texture &texture,
    uint16_t *pixels, pip3D::ZBuffer &depth, const pip3D::DisplayConfig &config) {
  const Vertex &a = triangle.vertex[0];
  const Vertex &b = triangle.vertex[1];
  const Vertex &c = triangle.vertex[2];
  return pip3D::Rasterizer::fillTriangleTextured(
      a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z,
      a.u, a.v, b.u, b.v, c.u, c.v, a.w, b.w, c.w,
      a.r, a.g, a.b, b.r, b.g, b.b, c.r, c.g, c.b,
      texture, pixels, &depth, config, false, false);
}

}

namespace {
namespace fixture = blit_checks::raster_setup;
using Clock = std::chrono::steady_clock;
constexpr size_t width = pip3D::SCREEN_WIDTH;
constexpr size_t height = pip3D::SCREEN_BAND_HEIGHT;
constexpr size_t pixel_count = width * height;
constexpr size_t triangle_capacity = 128;
constexpr size_t packet_capacity = 8192;
constexpr unsigned samples = 4;
static_assert(width >= 64 && height >= 9);
static_assert(pixel_count == pip3D::ZBuffer::kPixelCount);

struct Buffers {
  alignas(64) std::array<uint16_t, pixel_count> color;
  pip3D::ZBuffer depth;
};
struct Case {
  const char *name;
  bool gradient;
  bool broad;
  bool reject;
  bool linear = false;
};
constexpr Case cases[] = {
    {"thin_flat", false, false, false},
    {"thin_gradient", true, false, false},
    {"broader", true, true, false},
    {"depth_rejection", false, false, true},
    {"linear_flat", false, false, false, true},
    {"linear_gradient", true, false, false, true},
};
static Buffers initial, full, recorded, played;
static std::array<uint16_t, 64 * 64> texels;
static std::array<fixture::Triangle, triangle_capacity> triangles;
static std::array<fixture::Packet, packet_capacity> packets;
static size_t triangle_count;
static volatile uint64_t consumed_hash;
const pip3D::DisplayConfig config(static_cast<uint16_t>(width), static_cast<uint16_t>(height));

[[noreturn]] void fail(const char *reason) {
  std::fprintf(stderr, "raster_setup_error=%s\n", reason);
  std::exit(EXIT_FAILURE);
}

void barrier() {
#if defined(__GNUC__) || defined(__clang__)
  asm volatile("" ::: "memory");
#else
  std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
}

void reset(Buffers &target) {
  std::memcpy(target.color.data(), initial.color.data(), sizeof(initial.color));
  std::memcpy(target.depth.data(), initial.depth.data(), pip3D::ZBuffer::kByteSize);
}

uint64_t hash(const Buffers &buffers) {
  uint64_t result = 14695981039346656037ull;
  for (size_t i = 0; i < pixel_count; ++i) {
    result = (result ^ buffers.color[i]) * 1099511628211ull;
    result = (result ^ buffers.depth.data()[i]) * 1099511628211ull;
  }
  return result;
}

void require_equal(const Buffers &a, const Buffers &b, const char *reason) {
  if (std::memcmp(a.color.data(), b.color.data(), sizeof(a.color)) != 0 ||
      std::memcmp(a.depth.data(), b.depth.data(), pip3D::ZBuffer::kByteSize) != 0)
    fail(reason);
}

void prepare_texture(pip3D::Texture &texture) {
  for (unsigned y = 0; y < 64; ++y) {
    for (unsigned x = 0; x < 64; ++x) {
      texels[y * 64 + x] = static_cast<uint16_t>(
          (((x * 3 + y * 5 + 1) & 31u) << 11) |
          (((x * 7 + y * 3 + 9) & 63u) << 5) |
          ((x * 11 + y + 3) & 31u));
    }
  }
  texture.data = texels.data();
  texture.shiftU = 6;
  texture.shiftV = 6;
  texture.explicitHeight = true;
  texture.mipData = nullptr;
  texture.mipCount = 0;
  pip3D::Rasterizer::g_fogState.enabled = false;
}

void append_triangle(const fixture::Triangle &triangle) {
  if (triangle_count == triangles.size())
    fail("triangle_capacity_exhausted");
  triangles[triangle_count++] = triangle;
}

void prepare_case(const Case &test) {
  for (size_t i = 0; i < pixel_count; ++i) {
    initial.color[i] = static_cast<uint16_t>((i * 73 + 0x1234u) & 0xffffu);
    // Reverse-depth comparison: these initialized pixels reject every fixture
    // triangle. Remaining pixels still exercise accepted textured writes.
    initial.depth.data()[i] = test.reject && i % 8 != 0 ? 26000 : 0;
  }
  triangle_count = 0;
  // Four repeated passes preserve overlap and call ordering. Later passes are
  // farther away, so the benchmark includes rejection even in the flat case.
  for (unsigned pass = 0; pass < 4; ++pass) {
    for (unsigned i = 0; i < 24; ++i) {
      constexpr float thin_widths[] = {2.0f, 3.5f, 6.0f, 9.0f};
      constexpr float thin_heights[] = {2.0f, 4.0f, 5.0f, 7.0f};
      const float dx = test.broad ? 28.0f + (i % 4) * 7.0f : thin_widths[i % 4];
      const float dy = test.broad ? 8.0f + (i % 3) * 3.0f : thin_heights[i % 4];
      const unsigned x_room = static_cast<unsigned>(width - static_cast<size_t>(dx) - 2);
      const unsigned y_room = static_cast<unsigned>(height - std::min<size_t>(height - 2, static_cast<size_t>(dy)) - 1);
      const float x = 0.25f + static_cast<float>((i * 37) % x_room);
      const float y = 0.25f + static_cast<float>((i * 11) % y_room);
      const float z = 18000.0f + static_cast<float>(i * 7) - static_cast<float>(pass * 100);
      // Small positive camera-distance variation keeps q positive even at the
      // extrapolated end of a 16-pixel chunk on the thinnest triangles. UV,
      // lighting and depth intermediates remain well inside signed fixed point.
      fixture::Triangle triangle{{
          {x, y, z, 0.125f, 0.125f, 4.0f, 0.80f, 0.70f, 0.60f},
          {x + dx, y + 0.75f, z, 0.625f, 0.25f, 4.015625f, 0.80f, 0.70f, 0.60f},
          {x + 0.375f, y + dy, z, 0.25f, 0.625f, 4.03125f, 0.80f, 0.70f, 0.60f},
      }};
      if (test.gradient) {
        triangle.vertex[1].r = 0.50f;
        triangle.vertex[1].g = 0.90f;
        triangle.vertex[1].b = 0.75f;
        triangle.vertex[2].r = 0.95f;
        triangle.vertex[2].g = 0.55f;
        triangle.vertex[2].b = 0.85f;
      }
      // Exercise the rasterizer's own sorting, moving complete vertices only.
      std::rotate(std::begin(triangle.vertex), std::begin(triangle.vertex) + i % 3,
          std::end(triangle.vertex));
      if (test.linear)
        for (auto &vertex : triangle.vertex) vertex.w = 4.0f;
      append_triangle(triangle);
    }
  }
}

void draw_full(Buffers &target, const pip3D::Texture &texture) {
  for (size_t i = 0; i < triangle_count; ++i)
    fixture::draw_triangle(triangles[i], texture, target.color.data(), target.depth, config);
}

fixture::Capture capture_and_validate(const pip3D::Texture &texture) {
  reset(full);
  draw_full(full, texture);
  reset(recorded);
  fixture::Capture capture{packets.data(), packets.size(), recorded.depth.data(), recorded.color.data()};
  for (size_t i = 0; i < triangle_count; ++i) {
    capture.triangle = static_cast<uint32_t>(i);
    if (!fixture::capture_triangle(triangles[i], texture, recorded.color.data(), recorded.depth, config, capture))
      fail("recorded_triangle_rejected");
  }
  if (capture.overflow)
    fail("packet_capacity_exhausted");
  if (capture.count == 0)
    fail("empty_packet_capture");
  require_equal(full, recorded, "original_recorded_buffer_mismatch");
  reset(played);
  fixture::replay(capture, played.depth.data(), played.color.data());
  require_equal(full, played, "original_replay_buffer_mismatch");
  return capture;
}

void validate_exhaustion(const pip3D::Texture &texture) {
  reset(full);
  const bool original_result = fixture::draw_triangle(triangles[0], texture,
      full.color.data(), full.depth, config);
  reset(recorded);
  fixture::Capture exhausted{packets.data(), 0, recorded.depth.data(), recorded.color.data()};
  const bool recorded_result = fixture::capture_triangle(triangles[0], texture,
      recorded.color.data(), recorded.depth, config, exhausted);
  if (!exhausted.overflow || exhausted.count != 0 || original_result != recorded_result)
    fail("zero_capacity_not_reported");
  require_equal(full, recorded, "zero_capacity_changed_rendering");
}

void print_statistics(const Case &test, const fixture::Capture &capture) {
  std::array<size_t, 17> histogram{};
  size_t pixels = 0, passed = 0, rows = 0, short_rows = 0, row_pixels = 0;
  size_t previous_row = pixel_count;
  uint32_t previous_triangle = std::numeric_limits<uint32_t>::max();
  reset(played);
  for (size_t i = 0; i < capture.count; ++i) {
    const fixture::Packet &packet = capture.packets[i];
    if (packet.count == 0 || packet.count > 16 || packet.triangle >= triangle_count ||
        packet.depth_offset >= pixel_count || packet.frame_offset >= pixel_count ||
        packet.count > pixel_count - packet.depth_offset ||
        packet.count > pixel_count - packet.frame_offset)
      fail("invalid_captured_packet");
    ++histogram[packet.count];
    pixels += packet.count;
    const size_t row = packet.frame_offset / width;
    if (row != previous_row || packet.triangle != previous_triangle) {
      if (row_pixels != 0 && row_pixels <= 3)
        ++short_rows;
      ++rows;
      row_pixels = 0;
      previous_row = row;
      previous_triangle = packet.triangle;
    }
    row_pixels += packet.count;
    int32_t z = packet.state.z;
    for (unsigned pixel = 0; pixel < packet.count; ++pixel) {
      auto &stored = played.depth.data()[packet.depth_offset + pixel];
      const uint16_t depth = static_cast<uint16_t>(z >> 14);
      if (depth > (stored & pip3D::Z_DEPTH_MASK)) {
        stored = depth;
        ++passed;
      }
      z += packet.steps.z;
    }
  }
  if (row_pixels != 0 && row_pixels <= 3)
    ++short_rows;
  std::printf("case=%s triangle_calls=%zu packets=%zu pixels=%zu depth_pass=%zu depth_reject=%zu rows=%zu rows_1_3=%zu chunks_1_to_16=",
      test.name, triangle_count, capture.count, pixels, passed, pixels - passed, rows, short_rows);
  for (size_t i = 1; i < histogram.size(); ++i)
    std::printf("%s%zu", i == 1 ? "" : ",", histogram[i]);
  std::printf(" verified_hash=%016llx\n", static_cast<unsigned long long>(hash(full)));
}

int64_t thread_nanoseconds() {
#if defined(__linux__)
  timespec value{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) != 0)
    fail("thread_cpu_clock_failed");
  return static_cast<int64_t>(value.tv_sec) * 1000000000ll + value.tv_nsec;
#else
  return 0;
#endif
}

struct Duration {
  double wall_ns;
  double cpu_ns;
};

template<bool Replay>
Duration measure(const pip3D::Texture &texture, const fixture::Capture &capture, unsigned batches) {
  // Both paths use the same destination and identical reset work. Recording,
  // allocation, validation and hashing are all outside the measured interval.
  barrier();
  const int64_t cpu_start = thread_nanoseconds();
  const auto wall_start = Clock::now();
  for (unsigned batch = 0; batch < batches; ++batch) {
    reset(full);
    if constexpr (Replay)
      fixture::replay(capture, full.depth.data(), full.color.data());
    else
      draw_full(full, texture);
    barrier();
  }
  const auto wall_end = Clock::now();
  const int64_t cpu_end = thread_nanoseconds();
  barrier();
  consumed_hash = hash(full);
  return {std::chrono::duration<double, std::nano>(wall_end - wall_start).count() / batches,
#if defined(__linux__)
      static_cast<double>(cpu_end - cpu_start) / batches
#else
      -1.0
#endif
  };
}

unsigned parse_batches(const char *text) {
  if (*text < '0' || *text > '9')
    fail("batches_must_be_positive_integer");
  errno = 0;
  char *end = nullptr;
  const unsigned long value = std::strtoul(text, &end, 10);
  if (errno != 0 || *end != '\0' || value == 0 || value > std::numeric_limits<unsigned>::max())
    fail("batches_must_be_positive_integer");
  return static_cast<unsigned>(value);
}

}

int main(int argc, char **argv) {
  unsigned batches = 32;
  bool verify_only = false;
  bool batches_set = false;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--verify-only") == 0)
      verify_only = true;
    else if (!batches_set) {
      batches = parse_batches(argv[i]);
      batches_set = true;
    } else
      fail("usage_raster_setup_bench_[positive_batches]_[--verify-only]");
  }
  pip3D::Texture texture{};
  prepare_texture(texture);
  std::printf("benchmark=raster_setup width=%zu band_height=%zu screen_height=%u bands=%u batches=%u samples=%u verify_only=%u thread_cpu=%s span_backend=%s\n",
      width, height, unsigned(pip3D::SCREEN_HEIGHT), unsigned(pip3D::SCREEN_BAND_COUNT), batches,
      samples, unsigned(verify_only),
#if defined(__linux__)
      "CLOCK_THREAD_CPUTIME_ID",
#else
      "unavailable_wall_only",
#endif
      sdk::textured_span_detail::selected_neon ? "neon" : "scalar");
  std::printf("timing_unit=ns_per_batch reset=included_equal clock_khz=external cpu_time_is_not_a_hardware_cycle_count=1\n");
  std::printf("interpretation=replay_memory_locality_and_dispatch_differ_difference_is_not_an_exact_additive_CPU_stage_percentage\n");
  bool exhaustion_checked = false;
  for (const Case &test : cases) {
    prepare_case(test);
    if (!exhaustion_checked) {
      validate_exhaustion(texture);
      exhaustion_checked = true;
    }
    const fixture::Capture capture = capture_and_validate(texture);
    print_statistics(test, capture);
    if (verify_only)
      continue;
    const uint64_t expected_hash = hash(full);
    for (unsigned sample = 0; sample < samples; ++sample) {
      Duration original{}, replayed{};
      if ((sample & 1u) == 0) {
        original = measure<false>(texture, capture, batches);
        if (consumed_hash != expected_hash)
          fail("timed_original_hash_mismatch");
        replayed = measure<true>(texture, capture, batches);
      } else {
        replayed = measure<true>(texture, capture, batches);
        if (consumed_hash != expected_hash)
          fail("timed_replay_hash_mismatch");
        original = measure<false>(texture, capture, batches);
      }
      if (consumed_hash != expected_hash)
        fail("timed_final_hash_mismatch");
      std::printf("case=%s sample=%u first=%s full_wall_ns=%.0f replay_wall_ns=%.0f wall_difference_ns=%.0f full_cpu_ns=%.0f replay_cpu_ns=%.0f\n",
          test.name, sample, (sample & 1u) == 0 ? "full" : "replay", original.wall_ns,
          replayed.wall_ns, original.wall_ns - replayed.wall_ns, original.cpu_ns, replayed.cpu_ns);
    }
  }
  std::printf("validation=passed capacity_zero_overflow=passed\n");
  return EXIT_SUCCESS;
}
