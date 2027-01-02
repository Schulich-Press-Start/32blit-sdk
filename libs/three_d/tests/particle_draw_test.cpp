// The particle pixel loop against the plain one, and against the billboard loop it shares its blending with.
#include "../detail/particle_draw.hpp"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {
using namespace sdk::particle_detail;
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while(false)

struct Row {
  std::vector<uint16_t> pixels, depth;
  std::vector<uint8_t> coverage;
};
Row random_row(std::mt19937 &random, int count) {
  Row row{std::vector<uint16_t>(size_t(count)), std::vector<uint16_t>(size_t(count)), std::vector<uint8_t>(size_t(count))};
  for(int i = 0; i < count; ++i) {
    row.pixels[size_t(i)] = uint16_t(random());
    // Background, far, near, and everything in between, with the top bit in use as the renderer does.
    row.depth[size_t(i)] = uint16_t((random() % 3 == 0 ? 0 : random() % 2 ? random() % 1200 : random() % 32767) | (random() & 0x8000));
    row.coverage[size_t(i)] = uint8_t(random() % 4 == 0 ? 0 : random() % 4 == 0 ? 255 : random());
  }
  return row;
}
Paint random_paint(std::mt19937 &random) {
  Paint paint{};
  paint.high = uint8_t(random() & 31);
  paint.middle = uint8_t(random() & 63);
  paint.low = uint8_t(random() & 31);
  paint.opacity = uint8_t(random());
  paint.hide = uint8_t(random() % 3 == 0 ? 255 : random() % 2 ? 0 : random());
  paint.depth = uint16_t(1 + random() % 1500);
  const uint32_t gap = 1 + random() % 255;
  paint.shift = uint8_t(random() % 4);
  paint.reach = uint16_t(gap);
  paint.slope = uint16_t((65280 + gap - 1) / gap);
  return paint;
}

void the_fast_loop_equals_the_plain_one() {
  std::mt19937 random(1);
  for(int i = 0; i < 20000; ++i) {
    const int count = int(random() % 70);
    const Row row = random_row(random, count);
    const Paint paint = random_paint(random);
    auto fast = row.pixels, plain = row.pixels;
    blend_row(fast.data(), row.depth.data(), row.coverage.data(), count, paint);
    blend_scalar(plain.data(), row.depth.data(), row.coverage.data(), count, paint);
    CHECK(fast == plain);
    for(int x = 0; x < count; ++x)
      if(!row.coverage[size_t(x)] || (row.depth[size_t(x)] & 0x7fff) >= paint.depth) CHECK(fast[size_t(x)] == row.pixels[size_t(x)]);
  }
}

// An ordinary billboard of one colour with the same coverage map gives the same pixels, except where the
// particle fades near a surface.
void covering_particles_blend_like_alpha_billboards() {
  namespace spans = sdk::billboard_span_detail;
  std::mt19937 random(2);
  constexpr int width = 64;
  const std::vector<uint16_t> white(width, 0xffff);
  for(int i = 0; i < 5000; ++i) {
    const int count = int(1 + random() % width);
    const Row row = random_row(random, width);
    Paint paint = random_paint(random);
    paint.hide = 255;
    // Full strength right in front of any surface.
    paint.shift = 0;
    paint.reach = 1;
    paint.slope = 65280;
    spans::Surface surface{};
    surface.u_dx = 1;
    surface.pixels = white.data();
    surface.alpha = row.coverage.data();
    surface.shift = 6;
    surface.max_u = width - 1;
    surface.red = paint.high;
    surface.green = paint.middle;
    surface.blue = paint.low;
    surface.opacity = paint.opacity;
    if(!spans::prepare(surface, true, 1, width / 2, .5f, width / 2, .5f)) continue;
    auto particle = row.pixels, billboard = row.pixels;
    auto depth = row.depth;
    const spans::Span span{1, .5f, .5f, float(paint.depth), 0, count, depth.data(), billboard.data(), width};
    spans::select(true, false)(surface, span);
    blend_row(particle.data(), row.depth.data(), row.coverage.data(), count, paint);
    CHECK(particle == billboard);
  }
}

// The loop for effect pictures against the plain one: shining, repeating, with red and blue swapped and with
// depths that have something added.
void the_fast_picture_loop_equals_the_plain_one() {
  namespace spans = sdk::billboard_span_detail;
  std::mt19937 random(3);
  const auto pick = [&random](float low, float high) { return low + (high - low) * float(random() >> 8) / 16777216.0f; };
  constexpr int width = 64, size = 32;
  std::vector<uint16_t> texels(size * size);
  std::vector<uint8_t> alpha(size * size);
  size_t drawn = 0;
  for(int i = 0; i < 20000; ++i) {
    for(auto &texel : texels) texel = uint16_t(random());
    for(auto &value : alpha) value = uint8_t(random() % 3 ? random() : 0);
    const int count = int(1 + random() % width), first = int(random() % unsigned(width - count + 1));
    Row row = random_row(random, width);
    spans::Surface surface{};
    const float q = pick(.1f, 3);
    surface.q_dx = i % 4 ? pick(-.5f, .5f) * q / width : 0;
    surface.u_dx = pick(-2, 2) * q;
    surface.v_dx = i % 3 ? pick(-2, 2) * q : 0;
    surface.depth_dx = pick(-4, 4);
    surface.pixels = texels.data();
    surface.alpha = i % 5 ? alpha.data() : nullptr;
    surface.shift = 5;
    surface.max_u = surface.max_v = size - 1;
    surface.red = uint8_t(random() % 2 ? 31 : random() & 31);
    surface.green = uint8_t(random() % 2 ? 63 : random() & 63);
    surface.blue = uint8_t(random() & 31);
    surface.opacity = uint8_t(random() % 2 ? 255 : random());
    surface.hide = uint8_t(random() % 3 == 0 ? 255 : random() % 2 ? 0 : random());
    surface.swapped = random() & 1;
    surface.wrap = random() & 1;
    surface.depth_offset = random() & 1;
    // A picture that repeats has no coordinate below zero.
    const float u = surface.wrap ? 200 * q : pick(-20, 50) * q, v = surface.wrap ? 200 * q : pick(-20, 50) * q;
    if(!spans::prepare(surface, true, q, u, v, width / 2, .5f) || surface.lowest_alpha > 255) continue;
    for(auto &depth : row.depth) depth = uint16_t(depth & 0x7ffe);
    auto fast = row.pixels, plain = row.pixels;
    auto depth = row.depth;
    spans::Span span{q, u, v, pick(0, 2000), first, count, depth.data() + first, fast.data() + first, width - first};
    if(!spans::regular_span(surface, span)) continue;
    spans::draw<true, false, true>(surface, span);
    span.frame = plain.data() + first;
    spans::draw_scalar<true, false, true>(surface, span);
    CHECK(fast == plain);
    CHECK(depth == row.depth);
    drawn += fast != row.pixels;
  }
  CHECK(drawn > 10000);
}

void images_have_no_edges() {
  Image soft, puff;
  build_soft(soft);
  build_puff(puff, 77);
  for(const Image *image : {&soft, &puff}) {
    for(int i = 0; i < image_size; ++i)
      for(const int at : {i, (image_size - 1) * image_size + i, i * image_size, i * image_size + image_size - 1}) CHECK(image->coverage[at] < 12);
    CHECK(image->coverage[image_size * image_size / 2 + image_size / 2] > 150);
    for(int y = 0; y < image_size; ++y)
      for(int x = 0; x < image_size; ++x) CHECK(!image->coverage[y * image_size + x] || (x >= image->first[y] && x <= image->last[y]));
  }
}
}

int main() {
  the_fast_loop_equals_the_plain_one();
  covering_particles_blend_like_alpha_billboards();
  the_fast_picture_loop_equals_the_plain_one();
  images_have_no_edges();
  std::puts("particle pixels passed");
}
