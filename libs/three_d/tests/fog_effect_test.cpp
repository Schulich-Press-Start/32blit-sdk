#include "detail/fog.hpp"
#include "effects_test.hpp"

namespace {
using namespace sdk;
using namespace sdk::effects;
using effects_test::Frame;

constexpr float near_plane = 0.1f;

Fog fog_between(float start, float end, Color3D color = {150, 165, 180}) {
  Fog3DValue value;
  value.enabled = true;
  value.start = start;
  value.end = end;
  value.color = color;
  return make_fog(value, near_plane, RedBits::High);
}
uint16_t stored(float distance) { return uint16_t(std::min(depth_numerator * near_plane / distance, 32765.0f)); }

// The definition, one pixel at a time.
void reference(Frame &frame, const Fog &fog) {
  for(int y = 0; y < frame.height; ++y) fog_pixels(&frame.pixel(0, y), &frame.deep(0, y), 0, frame.width, bayer[y & 7], fog);
}

void every_depth_matches_scalar() {
  for(const Fog &fog : {fog_between(5, 22), fog_between(0.01f, 0.2f), fog_between(10, 10), fog_between(30, 31), fog_between(0.1f, 4000), fog_between(900, 4000)}) {
    Frame drawn(181, 182);
    std::mt19937 random(3);
    drawn.fill([&](int, int) { return random(); }, [](int x, int y) { return (y * 181 + x) % 32767; });
    Frame expected = drawn;
    drawn.draw(1, [&](const Band &band) { draw_fog(band, fog); });
    reference(expected, fog);
    CHECK(drawn == expected);
  }
}

void bands_and_widths() {
  const Fog fog = fog_between(3, 30);
  for(const int width : effects_test::widths) {
    Frame expected(width, 40);
    effects_test::scramble(expected, uint32_t(width));
    const Frame start = expected;
    reference(expected, fog);
    for(const int bands : {1, 2, 5, 40}) {
      Frame drawn = start;
      drawn.draw(bands, [&](const Band &band) { draw_fog(band, fog); });
      CHECK(drawn == expected);
    }
  }
}

void endpoints() {
  for(const auto &range : {std::pair<float, float>{5, 22}, {10, 40}, {0.5f, 90}, {2, 2.5f}}) {
    const Color3D color{44, 30, 200};
    const Fog fog = fog_between(range.first, range.second, color);
    Frame frame(64, 24);
    std::mt19937 random(9);
    // Rows 0-7 are nearer than the start, 8-15 beyond the end and 16-23 background.
    frame.fill([&](int, int) { return random(); }, [&](int x, int y) {
      const float part = float(x + 1) / 64;
      if(y < 8) return int(stored(range.first * part)) + 1;
      return y < 16 ? std::max(int(stored(range.second / part)), 1) : 0;
    });
    Frame before = frame;
    frame.draw(1, [&](const Band &band) { draw_fog(band, fog); });
    const uint16_t full = plain_color(channels(color, RedBits::High));
    for(int y = 0; y < 24; ++y)
      for(int x = 0; x < 64; ++x) CHECK(frame.pixel(x, y) == (y < 8 || y >= 16 ? before.pixel(x, y) : full));
    CHECK(frame.depth == before.depth);
  }
}

void amount_grows_with_distance() {
  const Fog fog = fog_between(5, 22);
  uint32_t last = 0;
  for(float distance = 0.2f; distance < 40; distance += 0.05f) {
    const uint32_t amount = fog_amount_at(fog, near_plane, distance);
    CHECK(amount >= last && amount <= 256);
    last = amount;
  }
  CHECK(last == 256);
  CHECK(fog_amount_at(fog, near_plane, 4.9f) == 0);
}

void red_moves_with_the_pixel_format() {
  Fog3DValue value;
  value.color = {255, 0, 0};
  CHECK(make_fog(value, near_plane, RedBits::High).high == 31 && make_fog(value, near_plane, RedBits::High).low == 0);
  CHECK(make_fog(value, near_plane, RedBits::Low).high == 0 && make_fog(value, near_plane, RedBits::Low).low == 31);
}
}

int main() {
  every_depth_matches_scalar();
  bands_and_widths();
  endpoints();
  amount_grows_with_distance();
  red_moves_with_the_pixel_format();
  std::puts("fog effect tests passed");
}
