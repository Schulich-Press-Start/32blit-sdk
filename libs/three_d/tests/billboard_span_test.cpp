#include "billboard_reference.hpp"

#include "Rendering/Pipeline/Rasterizer/Billboard.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace {
namespace spans = sdk::billboard_span_detail;
using billboard_reference::Corner;
using billboard_reference::Look;

constexpr int width = pip3D::SCREEN_WIDTH, height = pip3D::SCREEN_BAND_HEIGHT;
std::mt19937 random_bits(0x51ab7u);

#define CHECK(x) do { if(!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while(false)

int pick(int low, int high) { return low + int(random_bits() % unsigned(high - low + 1)); }
float pick(float low, float high) { return low + (high - low) * float(random_bits() >> 8) / 16777216.0f; }

void divisions_round_like_the_reference() {
  for(uint32_t a = 0; a < 256; ++a)
    for(uint32_t b = 0; b < 256; ++b) {
      CHECK(spans::divide<8>(a * b) == (a * b + 127) / 255);
      if(a < 64 && b < 64) CHECK(spans::divide<6>(a * b) == (a * b + 31) / 63);
      if(a < 32 && b < 32) CHECK(spans::divide<5>(a * b) == (a * b + 15) / 31);
    }
  // The sums that blending divides reach the same largest value.
  for(uint32_t sum = 0; sum <= 255 * 255; ++sum) CHECK(spans::divide<8>(sum) == (sum + 127) / 255);
}

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
uint32_t bits(float value) {
  uint32_t result;
  std::memcpy(&result, &value, sizeof(result));
  return result;
}
float from_bits(uint32_t value) {
  float result;
  std::memcpy(&result, &value, sizeof(result));
  return result;
}

void reciprocals_round_like_a_division() {
  for(uint32_t mantissa = 0; mantissa < 0x7fffff; mantissa += 4) {
    float q[4], inverse[4];
    for(uint32_t i = 0; i < 4; ++i) q[i] = from_bits(0x3e000000u | std::min(mantissa + i, 0x7ffffeu));
    vst1q_f32(inverse, spans::reciprocals(vld1q_f32(q)));
    for(int i = 0; i < 4; ++i) CHECK(bits(inverse[i]) == bits(1.0f / q[i]));
  }
}

void running_sums_equal_repeated_addition() {
  for(int round = 0; round < 200000; ++round) {
    // Few significant bits make additions land halfway between two floats.
    const uint32_t keep = round & 1 ? ~0u : ~0u << pick(8, 22);
    float value = from_bits(bits(std::ldexp(pick(-1.0f, 1.0f), pick(-12, 8))) & keep);
    const float step = round % 11 ? from_bits(bits(std::ldexp(pick(-1.0f, 1.0f), pick(-24, 2))) & keep) : 0.0f;
    if(round % 13 == 0) value = 0.0f;
    spans::RunningSum sum(value, step);
    sum.measure();
    float expected = value;
    for(int group = pick(1, 30); group > 0; --group) {
      if(pick(0, 4) == 0) {
        const int count = 8 * pick(1, 6);
        sum.skip(count);
        for(int i = 0; i < count; ++i) expected += step;
      }
      float values[8];
      const auto taken = sum.take(true);
      vst1q_f32(values, taken.low);
      vst1q_f32(values + 4, taken.high);
      for(int i = 0; i < 8; ++i, expected += step) CHECK(bits(values[i]) == bits(expected));
    }
  }
}
#endif

struct Image {
  int shift_u, shift_v;
  std::vector<uint16_t> pixels;
  std::vector<uint8_t> alpha;
};

// Clear, partly clear and solid texels come in runs, as they do in artwork, so whole groups of pixels
// are skipped or kept.
std::vector<Image> random_images() {
  std::vector<Image> images(60);
  for(size_t i = 0; i < images.size(); ++i) {
    auto &image = images[i];
    const bool large = i < 4;
    image.shift_u = large ? pick(8, 10) : pick(0, 6);
    image.shift_v = large ? pick(7, 9) : pick(0, 6);
    image.pixels.resize(size_t(1) << (image.shift_u + image.shift_v));
    for(auto &pixel : image.pixels) pixel = uint16_t(random_bits());
    if(i % 6 == 5) continue;
    image.alpha.resize(image.pixels.size());
    int left = 0, kind = 0;
    for(auto &alpha : image.alpha) {
      if(!left--) {
        left = pick(0, 12);
        kind = pick(0, 3);
      }
      alpha = uint8_t(kind == 0 ? 0 : kind == 1 ? 255 : random_bits());
    }
  }
  return images;
}

Look random_look() {
  static const std::vector<Image> images = random_images();
  const Image &image = images[random_bits() % images.size()];
  Look look{};
  look.pixels = image.pixels.data();
  look.alpha = image.alpha.empty() ? nullptr : image.alpha.data();
  look.shift_u = image.shift_u, look.shift_v = image.shift_v;
  const int across = 1 << look.shift_u, down = 1 << look.shift_v;
  look.source_width = across, look.source_height = down;
  if(pick(0, 1)) {
    look.source_x = pick(0, across - 1), look.source_y = pick(0, down - 1);
    look.source_width = pick(1, across - look.source_x), look.source_height = pick(1, down - look.source_y);
  }
  look.red = look.green = look.blue = 1.0f;
  if(pick(0, 2)) look.red = pick(0.0f, 1.2f), look.green = pick(0.0f, 1.2f), look.blue = pick(0.0f, 1.2f);
  look.opacity = uint8_t(pick(0, 2) ? 255 : pick(0, 255));
  look.cutoff = uint8_t(pick(0, 2) ? 128 : pick(0, 255));
  look.blend = pick(0, 1);
  look.pixel_art = pick(0, 2) == 0;
  return look;
}

void fill(std::vector<uint16_t> &frame, std::vector<uint16_t> &depth, int farthest, int nearest) {
  for(auto &pixel : frame) pixel = uint16_t(random_bits());
  int left = 0;
  uint16_t value = 0;
  for(auto &stored : depth) {
    if(!left--) {
      left = pick(0, 20);
      value = uint16_t(pick(0, 2) ? pick(std::max(farthest - 20, 0), nearest) : pick(0, 2) * 16383);
    }
    stored = uint16_t(value | (random_bits() & 0x8000u));
  }
}

// The helper alone, on memory that ends where the row does.
void spans_match(int rounds) {
  for(int round = 0; round < rounds; ++round) {
    const Look look = random_look();
    const int count = round % 3 ? pick(1, 17) : pick(1, width);
    const int first = pick(0, 1) ? width - count : pick(0, width - count);
    billboard_reference::Row row{};
    const float eye = std::ldexp(1.0f, pick(-3, 7));
    const float end_eye = pick(0, 2) ? eye * pick(0.3f, 3.0f) : eye;
    row.q = 1.0f / eye;
    row.q_dx = (1.0f / end_eye - row.q) / float(count);
    // Whole and half texels are where a rounding difference would show.
    const auto texel = [](int size) { return pick(0, 1) ? float(pick(-1, 2 * size + 1)) * 0.5f : pick(-1.0f, float(size) + 1.0f); };
    const float u = texel(1 << look.shift_u), v = texel(1 << look.shift_v);
    const float end_u = pick(0, 3) ? texel(1 << look.shift_u) : u, end_v = pick(0, 1) ? texel(1 << look.shift_v) : v;
    row.u = u / eye, row.v = v / eye;
    row.u_dx = (end_u / end_eye - row.u) / float(count), row.v_dx = (end_v / end_eye - row.v) / float(count);
    row.q_dy = row.q_dx * pick(-1.0f, 1.0f), row.u_dy = row.u_dx * pick(-1.0f, 1.0f), row.v_dy = row.v_dx * pick(-1.0f, 1.0f);
    row.x_origin = pick(0.0f, float(width));
    row.depth_row = pick(0.0f, 33000.0f);
    row.depth_dx = pick(0, 2) ? pick(-3.0f, 3.0f) * (pick(0, 7) ? 1.0f : 300.0f) : 0.0f;
    row.red = uint32_t(pick(0, 31)), row.green = uint32_t(pick(0, 63)), row.blue = uint32_t(pick(0, 31));
    if(pick(0, 1)) row.red = 31, row.green = 63, row.blue = 31;

    std::vector<uint16_t> frame(width), depth(width);
    const int center = std::clamp(int(row.depth_row + (float(first) - row.x_origin) * row.depth_dx), 0, 32766);
    fill(frame, depth, center, std::min(center + 20, 32767));
    std::vector<uint16_t> expected_frame = frame, expected_depth = depth;
    billboard_reference::draw_row(look, row, first, first + count - 1, expected_depth.data() + first, expected_frame.data() + first);

    spans::Surface surface{};
    surface.q_dx = row.q_dx, surface.u_dx = row.u_dx, surface.v_dx = row.v_dx;
    surface.q_dy = row.q_dy, surface.u_dy = row.u_dy, surface.v_dy = row.v_dy;
    surface.depth_dx = row.depth_dx, surface.x_origin = row.x_origin;
    surface.pixels = look.pixels, surface.alpha = look.alpha, surface.shift = uint32_t(look.shift_u);
    surface.min_u = look.source_x, surface.min_v = look.source_y;
    surface.max_u = look.source_x + look.source_width - 1, surface.max_v = look.source_y + look.source_height - 1;
    surface.red = uint8_t(row.red), surface.green = uint8_t(row.green), surface.blue = uint8_t(row.blue);
    surface.opacity = look.opacity, surface.cutoff = look.cutoff;
    CHECK(spans::prepare(surface, look.blend, row.q, row.u, row.v, 0.0f, 0.0f));
    const spans::Span span{row.q, row.u, row.v, row.depth_row, first, count, depth.data() + first, frame.data() + first, width - first};
    CHECK(spans::regular_span(surface, span));
    if(surface.lowest_alpha <= 255) spans::select(look.blend, look.pixel_art)(surface, span);
    CHECK(frame == expected_frame);
    CHECK(depth == expected_depth);
  }
}

void spans_outside_the_limits_are_refused() {
  spans::Surface surface{};
  surface.q_dx = -0.1f;
  spans::Span span{1.0f, 0.0f, 0.0f, 0.0f, 0, 20, nullptr, nullptr, width};
  CHECK(!spans::regular_span(surface, span));
  surface.q_dx = 0.0f;
  CHECK(spans::regular_span(surface, span));
  span.q = std::numeric_limits<float>::infinity();
  CHECK(!spans::regular_span(surface, span));
  span.q = 1.0f;
  surface.u_dx = 1e30f;
  CHECK(!spans::regular_span(surface, span));
}

// The rasterizer the renderer calls, band by band, so split and clipped rows are covered too.
void triangles_match(int rounds) {
  static pip3D::ZBuffer zbuffer;
  const size_t area = size_t(width) * height;
  for(int round = 0; round < rounds; ++round) {
    const Look look = random_look();
    const bool facing = pick(0, 2) == 0, small = pick(0, 1);
    const float eye = pick(0.1f, 30.0f);
    const float near_depth = 32766.0f * 0.1f;
    const float left = pick(0.0f, float(width)), top = pick(-float(height), 2.0f * height);
    Corner corners[3];
    for(auto &corner : corners) {
      corner.x = small ? std::clamp(left + pick(-14.0f, 14.0f), 0.0f, float(width)) : pick(0.0f, float(width));
      corner.y = small ? top + pick(-14.0f, 14.0f) : pick(-float(height), 2.0f * height);
      if(pick(0, 3) == 0) corner.x = std::round(corner.x), corner.y = std::round(corner.y);
      corner.w = facing ? eye : pick(0, 9) ? pick(0.1f, 30.0f) : pick(0.1f, 2000.0f);
      corner.z = near_depth / corner.w;
      corner.u = pick(0, 2) ? pick(0.0f, 1.0f) : float(pick(0, 4)) * 0.25f;
      corner.v = pick(0, 2) ? pick(0.0f, 1.0f) : float(pick(0, 4)) * 0.25f;
    }
    if(pick(0, 3) == 0) corners[1].y = corners[0].y;
    std::vector<uint16_t> frame(area), depth(area);
    const int center = int(near_depth / (facing ? eye : corners[0].w));
    fill(frame, depth, center, std::min(center + 4, 32767));
    std::memcpy(zbuffer.data(), depth.data(), area * 2);
    std::vector<uint16_t> expected = frame;
    billboard_reference::draw_triangle(corners[0], corners[1], corners[2], look, {expected.data(), depth.data(), width, height});

    pip3D::Texture texture;
    texture.data = look.pixels;
    texture.shiftU = uint8_t(look.shift_u), texture.shiftV = uint8_t(look.shift_v);
    texture.explicitHeight = true;
    const auto &[a, b, c] = corners;
    pip3D::Rasterizer::fillTriangleBillboard(a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z, a.u, a.v, b.u, b.v, c.u, c.v,
        a.w, b.w, c.w, look.red, look.green, look.blue, look.red, look.green, look.blue, look.red, look.green, look.blue,
        texture, look.blend ? pip3D::BB_BLEND_ALPHA : pip3D::BB_BLEND_CUTOUT, 0, look.opacity, false, frame.data(), &zbuffer,
        pip3D::DisplayConfig(width, height), look.alpha, look.cutoff, uint16_t(look.source_x), uint16_t(look.source_y),
        uint16_t(look.source_width), uint16_t(look.source_height), look.pixel_art);
    CHECK(frame == expected);
    CHECK(std::memcmp(zbuffer.data(), depth.data(), area * 2) == 0);
  }
}
}

int main() {
  divisions_round_like_the_reference();
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
  reciprocals_round_like_a_division();
  running_sums_equal_repeated_addition();
#endif
  spans_outside_the_limits_are_refused();
  spans_match(40000);
  triangles_match(40000000 / (width * height));
  std::puts("billboard spans match the reference");
}
