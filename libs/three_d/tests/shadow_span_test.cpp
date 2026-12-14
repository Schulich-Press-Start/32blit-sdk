#include "detail/shadow_span.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {
using sdk::shadow_span_detail::Blend;
using Span = void (*)(uint16_t *, uint16_t *, int, int, float, float, const Blend &);

[[noreturn]] void fail(const char *expression, int line) {
  std::fprintf(stderr, "shadow_span_test.cpp:%d: %s\n", line, expression);
  std::exit(1);
}
#define CHECK(x) do { if (!(x)) fail(#x, __LINE__); } while (false)

const Span implementations[] = {
  sdk::shadow_span_detail::shade_span_scalar,
  sdk::shadow_span_detail::shade_span,
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
  sdk::shadow_span_detail::shade_span_neon,
#endif
};

Blend parameters(uint16_t color, uint8_t alpha) {
  const uint32_t strength = alpha >> 2;
  return {64 - strength, uint32_t(color & 0xf81f) * strength,
          uint32_t(color & 0x07e0) * strength};
}

// Independent channel arithmetic, not the helper's packed RB/G expression.
uint16_t expected_color(uint16_t pixel, uint16_t source, uint8_t alpha) {
  const unsigned strength = alpha / 4;
  const unsigned inverse = 64 - strength;
  const unsigned red = (((pixel >> 11) * inverse) + ((source >> 11) * strength)) / 64;
  const unsigned green = ((((pixel >> 5) & 63) * inverse) +
                          (((source >> 5) & 63) * strength)) / 64;
  const unsigned blue = (((pixel & 31) * inverse) + ((source & 31) * strength)) / 64;
  return static_cast<uint16_t>((red << 11) | (green << 5) | blue);
}

int expected_depth(float fixed) {
  const float scaled = fixed / 4096.0f;
  if (scaled <= 0.0f)
    return 0;
  if (scaled >= 32766.0f)
    return 32766;
  return static_cast<int>(scaled);
}

void expected_pixel(uint16_t &depth, uint16_t &pixel, float fixed,
                    uint16_t source, uint8_t alpha) {
  if (depth == 0 || (depth & 0x8000))
    return;
  const int projected = expected_depth(fixed);
  const int tolerance = projected / 256 + 4;
  const int difference = int(depth) - projected;
  if (difference >= -tolerance && difference <= tolerance) {
    pixel = expected_color(pixel, source, alpha);
    depth = static_cast<uint16_t>(depth | 0x8000);
  }
}

void expected_span(uint16_t *depth, uint16_t *pixels, int count, int x_start,
                   float fixed, float step, uint16_t source, uint8_t alpha) {
  int index = 0;
  if (count > 0 && (x_start & 1)) {
    expected_pixel(depth[index], pixels[index], fixed, source, alpha);
    fixed += step;
    ++index;
  }
  const float pair_step = step * 2.0f;
  while (index + 1 < count) {
    expected_pixel(depth[index], pixels[index], fixed, source, alpha);
    expected_pixel(depth[index + 1], pixels[index + 1], fixed + step, source, alpha);
    fixed += pair_step;
    index += 2;
  }
  if (index < count)
    expected_pixel(depth[index], pixels[index], fixed, source, alpha);
}

void clear_flags_proximity_and_repeated_shadow() {
  constexpr std::array<uint16_t, 8> original =
      {0, 0x8000, 0x8200, 506, 518, 505, 519, 1};
  constexpr std::array<bool, 8> accepted =
      {false, false, false, true, true, false, false, false};
  const Blend blend = parameters(0, 128);
  for (Span span : implementations) {
    auto depth = original;
    std::array<uint16_t, 8> pixels;
    pixels.fill(0xffff);
    span(depth.data(), pixels.data(), 8, 0, 512.0f * 4096, 0, blend);
    for (int i = 0; i < 8; ++i) {
      CHECK(depth[i] == (accepted[i] ? uint16_t(original[i] | 0x8000) : original[i]));
      CHECK(pixels[i] == (accepted[i] ? 0x7bef : 0xffff));
    }
    const auto once_depth = depth;
    const auto once_pixels = pixels;
    span(depth.data(), pixels.data(), 8, 0, 512.0f * 4096, 0, blend);
    CHECK(depth == once_depth);
    CHECK(pixels == once_pixels);
  }
}

void exact_tolerance_borders() {
  // Four eligible lanes also exercise the vector depth mask, including a
  // mixed proximity result with no clear/shadow flag to trigger scalar fallback.
  constexpr int projected_values[] = {0, 255, 256, 511, 512, 4096, 32766};
  const Blend blend = parameters(0, 128);
  for (int projected : projected_values) {
    const int tolerance = projected / 256 + 4;
    const int candidates[] = {projected - tolerance - 1, projected - tolerance,
                              projected + tolerance, projected + tolerance + 1};
    for (Span span : implementations) {
      std::array<uint16_t, 4> depth;
      std::array<uint16_t, 4> pixels;
      std::array<bool, 4> accepted;
      for (int lane = 0; lane < 4; ++lane) {
        const int stored = std::clamp(candidates[lane], 1, 32767);
        depth[lane] = static_cast<uint16_t>(stored);
        accepted[lane] = stored >= projected - tolerance && stored <= projected + tolerance;
        pixels[lane] = 0xffff;
      }
      const auto original = depth;
      span(depth.data(), pixels.data(), 4, 0, float(projected) * 4096, 0, blend);
      for (int lane = 0; lane < 4; ++lane) {
        CHECK(depth[lane] == (accepted[lane] ? uint16_t(original[lane] | 0x8000) : original[lane]));
        CHECK(pixels[lane] == (accepted[lane] ? 0x7bef : 0xffff));
      }
    }
  }
}

void clipped_depth_and_strength_math() {
  constexpr float fixed_values[] = {
      -4096.0f, -0.25f, 0.0f, 1.75f * 4096, 255.75f * 4096,
      256.75f * 4096, 32765.75f * 4096, 40000.0f * 4096};
  constexpr int projected_values[] = {0, 0, 0, 1, 255, 256, 32765, 32766};
  const Blend half_black = parameters(0, 128);
  for (Span span : implementations) {
    for (int item = 0; item < 8; ++item) {
      const uint16_t stored = static_cast<uint16_t>(std::max(1, projected_values[item]));
      std::array<uint16_t, 4> depth;
      std::array<uint16_t, 4> pixels;
      depth.fill(stored);
      pixels.fill(0xffff);
      span(depth.data(), pixels.data(), 4, 0, fixed_values[item], 0, half_black);
      for (int lane = 0; lane < 4; ++lane) {
        CHECK(depth[lane] == uint16_t(stored | 0x8000));
        CHECK(pixels[lane] == 0x7bef);
      }
    }
  }

  constexpr uint16_t colors[] = {0, 0xf800, 0x07e0, 0x001f, 0xffff, 0xa35c};
  constexpr uint8_t alphas[] = {0, 1, 3, 4, 127, 128, 129, 252, 255};
  constexpr std::array<uint16_t, 8> original_pixels =
      {0, 0xffff, 0xf800, 0x07e0, 0x001f, 0x8410, 0x1234, 0xdead};
  for (uint16_t source : colors) {
    for (uint8_t alpha : alphas) {
      const Blend blend = parameters(source, alpha);
      for (Span span : implementations) {
        std::array<uint16_t, 8> depth;
        depth.fill(4096);
        auto pixels = original_pixels;
        span(depth.data(), pixels.data(), 8, 0, 4096.0f * 4096, 0, blend);
        for (int lane = 0; lane < 8; ++lane) {
          CHECK(depth[lane] == 0x9000);
          CHECK(pixels[lane] == expected_color(original_pixels[lane], source, alpha));
        }
      }
    }
  }
}

void float_pair_advance_is_not_reassociated() {
  // At this magnitude a float ULP is eight fixed-depth units. Adding +/-3
  // to an individual lane does not advance it, but the pair increment +/-6
  // rounds to +/-8 and crosses a depth integer boundary after the first pair.
  const Blend blend = parameters(0, 128);
  for (Span span : implementations) {
    for (int odd = 0; odd < 2; ++odd) {
      for (int direction : {-1, 1}) {
        std::array<uint16_t, 8> depth;
        std::array<uint16_t, 8> pixels;
        depth.fill(direction > 0 ? 16316 : 16453);
        pixels.fill(0xffff);
        const auto original = depth;
        const float fixed = direction > 0 ? 67112952.0f : 67112960.0f;
        span(depth.data(), pixels.data(), 8, odd, fixed, float(direction * 3), blend);
        for (int lane = 0; lane < 8; ++lane) {
          const bool accepted = lane < 2 + odd;
          CHECK(depth[lane] == (accepted ? uint16_t(original[lane] | 0x8000) : original[lane]));
          CHECK(pixels[lane] == (accepted ? 0x7bef : 0xffff));
        }
      }
    }
  }
}

uint32_t random_value(uint32_t &state) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

constexpr int max_count = 513;
constexpr int storage_count = max_count + 24;
using Storage = std::array<uint16_t, storage_count>;

void differential_case(int count, int offset, int x_start, float fixed,
                       float step, int pattern, uint32_t seed) {
  alignas(16) Storage initial_depth;
  alignas(16) Storage initial_pixels;
  alignas(16) Storage expected_depths;
  alignas(16) Storage expected_pixels;
  initial_depth.fill(0x6a35);
  initial_pixels.fill(0xc19e);
  // Interior spans start at each halfword alignment modulo eight bytes; both
  // sides retain independently checked guard pixels, including a zero span.
  const int first = 8 + offset;
  float current = fixed;
  int in_pair = (x_start & 1) ? -1 : 0;
  const float pair_step = step * 2;
  for (int index = 0; index < count; ++index) {
    float lane_fixed = current;
    if (in_pair == 1)
      lane_fixed += step;
    const int projected = expected_depth(lane_fixed);
    const int tolerance = projected / 256 + 4;
    const uint32_t value = random_value(seed);
    uint16_t stored;
    switch (pattern) {
    case 0: stored = 0; break;
    case 1: stored = static_cast<uint16_t>(value | 0x8000); break;
    case 2: stored = static_cast<uint16_t>(std::max(1, projected)); break;
    case 3: stored = static_cast<uint16_t>(projected < 16000 ? 30000 : 1000); break;
    case 4:
      switch (index % 5) {
      case 0: stored = 0; break;
      case 1: stored = static_cast<uint16_t>(value | 0x8000); break;
      case 2: stored = static_cast<uint16_t>(std::max(1, projected)); break;
      case 3: stored = static_cast<uint16_t>(std::clamp(projected - tolerance, 1, 32767)); break;
      default: stored = static_cast<uint16_t>(value & 0x7fff); break;
      }
      break;
    default: {
      const int border_offsets[] = {-tolerance - 1, -tolerance, tolerance, tolerance + 1};
      stored = static_cast<uint16_t>(std::clamp(projected + border_offsets[index % 4], 1, 32767));
      break;
    }
    }
    initial_depth[first + index] = stored;
    initial_pixels[first + index] = static_cast<uint16_t>(random_value(seed));
    if (in_pair == -1) {
      current += step;
      in_pair = 0;
    } else if (in_pair == 1) {
      current += pair_step;
      in_pair = 0;
    } else {
      in_pair = 1;
    }
  }
  const uint16_t source = static_cast<uint16_t>(random_value(seed));
  const uint8_t alpha = static_cast<uint8_t>(random_value(seed));
  const Blend blend = parameters(source, alpha);
  expected_depths = initial_depth;
  expected_pixels = initial_pixels;
  expected_span(expected_depths.data() + first, expected_pixels.data() + first,
                count, x_start, fixed, step, source, alpha);
  for (Span span : implementations) {
    alignas(16) Storage actual_depth = initial_depth;
    alignas(16) Storage actual_pixels = initial_pixels;
    span(actual_depth.data() + first, actual_pixels.data() + first,
         count, x_start, fixed, step, blend);
    CHECK(actual_depth == expected_depths);
    CHECK(actual_pixels == expected_pixels);
    // A second caster must not darken flagged receivers, including mixed groups.
    span(actual_depth.data() + first, actual_pixels.data() + first,
         count, x_start, fixed, step, blend);
    CHECK(actual_depth == expected_depths);
    CHECK(actual_pixels == expected_pixels);
  }
}

void differential_spans_and_guards() {
  const Blend blend = parameters(0, 128);
  for (Span span : implementations) {
    span(nullptr, nullptr, 0, 0, 0, 0, blend);
    span(nullptr, nullptr, 0, 1, 0, 0, blend);
  }
  constexpr int lengths[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 15, 16, 17,
                             31, 32, 33, 127, 128, 129, 320, 321, 511, 512, 513};
  constexpr float bases[] = {0.75f * 4096, 512.75f * 4096, 67112952.0f,
                            32766.5f * 4096};
  constexpr float steps[] = {-32768.0f, -4097.0f, -3.0f, 0.0f, 3.0f, 4097.0f, 32768.0f};
  uint32_t seed = 0x81397a65u;
  for (int length : lengths)
    for (int offset = 0; offset < 4; ++offset)
      for (int parity = 0; parity < 2; ++parity)
        for (float base : bases)
          for (float step : steps)
            for (int pattern = 0; pattern < 6; ++pattern)
              differential_case(length, offset, parity, base, step, pattern, random_value(seed));

  const float extremes[] = {std::numeric_limits<float>::max(),
                           -std::numeric_limits<float>::max(),
                           std::numeric_limits<float>::denorm_min(),
                           -std::numeric_limits<float>::denorm_min()};
  for (float base : extremes)
    differential_case(17, 1, 0, base, 0, 5, random_value(seed));
}
}

int main() {
  clear_flags_proximity_and_repeated_shadow();
  exact_tolerance_borders();
  clipped_depth_and_strength_math();
  float_pair_advance_is_not_reassociated();
  differential_spans_and_guards();
  std::printf("shadow_span_test passed (selected=%s)\n",
              sdk::shadow_span_detail::selected_uses_neon ? "neon" : "scalar");
}
