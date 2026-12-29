#include "detail/shadow_span.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using sdk::shadow_span_detail::Blend;
using Span = void (*)(uint16_t *, uint16_t *, int, int, float, float, const Blend &);
constexpr int width = 320;
constexpr int rows = 32;
constexpr int stride = width + 8;
constexpr int storage_count = rows * stride;
using Storage = std::array<uint16_t, storage_count>;

alignas(16) Storage source_depth;
alignas(16) Storage source_pixels;
alignas(16) Storage working_depth;
alignas(16) Storage working_pixels;
alignas(16) Storage reference_depth;
alignas(16) Storage reference_pixels;
volatile uint32_t consumed_checksum = 0;

struct Case {
  const char *name;
  int pattern;
  int count;
  int x_start;
  int offset;
  float fixed;
  float step;
};

constexpr Case cases[] = {
  {"all_pass",       0, width,     0, 4, 4096.0f * 4096, 0},
  {"all_flagged",    1, width,     0, 4, 4096.0f * 4096, 0},
  {"all_clear",      2, width,     0, 4, 4096.0f * 4096, 0},
  {"no_depth_match", 3, width,     0, 4, 4096.0f * 4096, 0},
  {"mixed_flags",    4, width - 1, 1, 3, 4096.0f * 4096, 0},
  {"tolerance_mix",  5, width,     0, 4, 4096.0f * 4096, 0},
  {"positive_step",  0, width - 1, 1, 3, 2048.75f * 4096, 2049},
  {"negative_step",  0, width - 1, 1, 3, 8192.75f * 4096, -2049},
};
const Blend blend = {32, uint32_t(0x0821 & 0xf81f) * 32,
                           uint32_t(0x0821 & 0x07e0) * 32};

int projected_depth(float fixed) {
  const float scaled = fixed / 4096.0f;
  if (scaled <= 0)
    return 0;
  if (scaled >= 32766)
    return 32766;
  return static_cast<int>(scaled);
}

void prepare(const Case &test_case) {
  source_depth.fill(0x1234);
  source_pixels.fill(0xabcd);
  uint32_t random = 0x36a217c5u;
  for (int row = 0; row < rows; ++row) {
    float fixed = test_case.fixed;
    const float pair_step = test_case.step * 2;
    int in_pair = (test_case.x_start & 1) ? -1 : 0;
    for (int pixel = 0; pixel < test_case.count; ++pixel) {
      const int index = row * stride + test_case.offset + pixel;
      const float lane_fixed = in_pair == 1 ? fixed + test_case.step : fixed;
      const int projected = projected_depth(lane_fixed);
      const int tolerance = projected / 256 + 4;
      uint16_t stored = static_cast<uint16_t>(std::max(1, projected));
      switch (test_case.pattern) {
      case 1: stored |= 0x8000; break;
      case 2: stored = 0; break;
      case 3: stored = 30000; break;
      case 4:
        switch (pixel % 4) {
        case 0: stored = 0; break;
        case 1: stored |= 0x8000; break;
        case 2: break;
        default: stored = 30000; break;
        }
        break;
      case 5: {
        const int offsets[] = {-tolerance, tolerance, -tolerance - 1, tolerance + 1};
        stored = static_cast<uint16_t>(projected + offsets[pixel % 4]);
        break;
      }
      default: break;
      }
      source_depth[index] = stored;
      random ^= random << 13;
      random ^= random >> 17;
      random ^= random << 5;
      source_pixels[index] = static_cast<uint16_t>(random);
      if (in_pair == -1) {
        fixed += test_case.step;
        in_pair = 0;
      } else if (in_pair == 1) {
        fixed += pair_step;
        in_pair = 0;
      } else {
        in_pair = 1;
      }
    }
  }
}

void reset() {
  working_depth = source_depth;
  working_pixels = source_pixels;
}

void draw(const Case &test_case, Span span) {
  for (int row = 0; row < rows; ++row) {
    const int index = row * stride + test_case.offset;
    span(working_depth.data() + index, working_pixels.data() + index,
         test_case.count, test_case.x_start, test_case.fixed, test_case.step, blend);
  }
}

uint32_t checksum() {
  uint32_t value = 2166136261u;
  for (int index = 0; index < storage_count; ++index) {
    value = (value ^ working_depth[index]) * 16777619u;
    value = (value ^ working_pixels[index]) * 16777619u;
  }
  return value;
}

bool verify(const Case &test_case) {
  reset();
  draw(test_case, sdk::shadow_span_detail::shade_span_scalar);
  reference_depth = working_depth;
  reference_pixels = working_pixels;
  reset();
  draw(test_case, sdk::shadow_span_detail::shade_span);
  if (working_depth != reference_depth || working_pixels != reference_pixels)
    return false;
  // Check both the guards and one-blend behavior before any measurement.
  for (int row = 0; row < rows; ++row) {
    for (int pixel = 0; pixel < stride; ++pixel) {
      if (pixel >= test_case.offset && pixel < test_case.offset + test_case.count)
        continue;
      const int index = row * stride + pixel;
      if (working_depth[index] != source_depth[index] ||
          working_pixels[index] != source_pixels[index])
        return false;
    }
  }
  draw(test_case, sdk::shadow_span_detail::shade_span);
  return working_depth == reference_depth && working_pixels == reference_pixels;
}

uint32_t measure(const Case &test_case, Span span, const char *path, int batches) {
  using Clock = std::chrono::steady_clock;
  std::chrono::nanoseconds elapsed{0};
  for (int batch = 0; batch < batches; ++batch) {
    // Reset both mutated buffers outside the clock. Every batch sees the same
    // fresh receivers, rather than timing already-written shadow flags.
    reset();
    const auto start = Clock::now();
    draw(test_case, span);
    const auto end = Clock::now();
    elapsed += std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
  }
  const uint32_t result = checksum();
  consumed_checksum = consumed_checksum ^ result;
  const double pixels = double(batches) * rows * test_case.count;
  std::printf("shadow_span case=%s path=%s ns_per_pixel=%.3f checksum=%08x pixels=%.0f\n",
              test_case.name, path, double(elapsed.count()) / pixels,
              static_cast<unsigned>(result), pixels);
  return result;
}
}

int main(int argc, char **argv) {
  int batches = 96;
  for (int argument = 1; argument < argc; ++argument) {
    if (std::strcmp(argv[argument], "--iterations") == 0 && argument + 1 < argc) {
      const unsigned long requested = std::strtoul(argv[++argument], nullptr, 10);
      batches = static_cast<int>(std::clamp(requested, 1ul, 512ul));
    }
    // Unknown device-wrapper options (including --save_dir) are ignored.
  }
  const char *selected = sdk::shadow_span_detail::selected_uses_neon ?
                             "selected_neon" : "selected_scalar";
  std::printf("shadow_span backend=%s batches=%d rows=%d width=%d\n",
              selected, batches, rows, width);
  for (const Case &test_case : cases) {
    prepare(test_case);
    if (!verify(test_case)) {
      std::fprintf(stderr, "shadow_span case=%s verification=FAIL\n", test_case.name);
      return 1;
    }
    const uint32_t reference = measure(test_case, sdk::shadow_span_detail::shade_span_scalar,
                                       "reference_scalar", batches);
    const uint32_t optimized = measure(test_case, sdk::shadow_span_detail::shade_span,
                                       selected, batches);
    if (reference != optimized) {
      std::fprintf(stderr, "shadow_span case=%s checksum=FAIL\n", test_case.name);
      return 1;
    }
  }
  std::printf("shadow_span verification=PASS checksum_sink=%08x\n",
              static_cast<unsigned>(consumed_checksum));
}
