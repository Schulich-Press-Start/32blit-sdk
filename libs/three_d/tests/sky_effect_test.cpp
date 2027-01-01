#include "detail/lens_flare.hpp"
#include "detail/sky.hpp"
#include "effects_test.hpp"

namespace {
using namespace sdk;
using namespace sdk::effects;
using effects_test::Frame;

NoiseTile tile;

Sky3DValue evening() {
  Sky3DValue sky;
  sky.enabled = true;
  sky.sun = {-0.2f, 0.2f, -0.96f};
  sky.moon = {0.3f, 0.3f, -0.9f};
  sky.moon_strength = 0.6f;
  sky.stars = 1;
  sky.clouds = 0.6f;
  sky.cloud_phase = 0.37f;
  return sky;
}

struct Prepared {
  std::vector<SkyRow> rows;
  PreparedSky sky;
  Prepared(const Sky3DValue &value, const View &view) : rows(size_t(view.height)) { prepare_sky(value, view, RedBits::High, rows.data(), sky); }
};

// The first row in the full horizon colour is where a level, very distant point is drawn.
void horizon_follows_the_camera() {
  Sky3DValue sky;
  sky.horizon = sky.ground = {255, 255, 255};
  sky.middle = sky.top = {0, 0, 0};
  for(const float pitch : {0.0f, -12.0f, 20.0f})
    for(const int guard : {0, 16}) {
      const Camera3DValue screen = effects_test::camera({3, 1.5f, 2}, 40, pitch);
      const int width = 320 + 2 * guard, height = 240 + guard * 3 / 2;
      const Camera3DValue rendered = guard_band_camera3d(screen, 320, 240, width, height);
      const Prepared prepared(sky, effects_test::view(rendered, width, height));
      int first = -1;
      for(int y = 0; y < height && first < 0; ++y) {
        int sum = 0;
        for(const uint16_t pixel : prepared.rows[size_t(y)].pixels) sum += pixel >> 5 & 63;
        if(sum == 63 * 8) first = y;
      }
      constexpr float angle = 40 * 3.14159265f / 180;
      ProjectPoint3D point;
      CHECK(project_point3d({3 - std::sin(angle) * 1e5f, 1.5f, 2 - std::cos(angle) * 1e5f}, rendered, width, height, point));
      CHECK(std::fabs(float(first) - point.y) <= 1.5f);
      CHECK(std::abs(prepared.sky.horizon - int(point.y)) <= 1);
    }
}

void fill_covers_exactly_the_band() {
  const Sky3DValue sky = evening();
  for(const int width : effects_test::widths) {
    const View view = effects_test::view(effects_test::camera({}, 0, 5), width, 48);
    const Prepared prepared(sky, view);
    Frame whole(width, 48);
    whole.draw(1, [&](const Band &band) { fill_sky(band, prepared.rows.data()); });
    for(int y = 0; y < 48; ++y)
      for(int x = 0; x < width; ++x) CHECK(whole.pixel(x, y) == prepared.rows[size_t(y)].pixels[x & 7]);
    Frame split(width, 48);
    split.draw(7, [&](const Band &band) { fill_sky(band, prepared.rows.data()); });
    CHECK(split == whole);
  }
}

void clouds_and_glows_match_scalar() {
  const Sky3DValue value = evening();
  for(const int width : effects_test::widths)
    for(const float pitch : {4.0f, 30.0f, 80.0f}) {
      const View view = effects_test::view(effects_test::camera({1, 2, 3}, 12, pitch), width, 64);
      const Prepared prepared(value, view);
      Frame start(width, 64);
      effects_test::scramble(start, uint32_t(width) + 1);
      Frame whole = start;
      whole.draw(1, [&](const Band &band) { draw_sky(band, prepared.sky, tile); });
      for(const int bands : {2, 5, 64}) {
        Frame split = start;
        split.draw(bands, [&](const Band &band) { draw_sky(band, prepared.sky, tile); });
        CHECK(split == whole);
      }
      for(int y = 0; y < 64; ++y)
        for(int x = 0; x < width; ++x) {
          CHECK(whole.deep(x, y) == start.deep(x, y));
          if(start.deep(x, y)) CHECK(whole.pixel(x, y) == start.pixel(x, y));
        }
    }
}

// The row kernels against the same rows drawn by the scalar code.
void glow_shapes_match_scalar() {
  std::mt19937 random(5);
  const auto between = [&](float low, float high) { return low + (high - low) * float(random() & 0xffff) / 65535.0f; };
  for(int round = 0; round < 400; ++round) {
    const int width = effects_test::widths[round % 7], height = 50;
    const auto shape = GlowShape(round & 3);
    const float radius = between(0.5f, round % 5 ? 30.0f : 300.0f);
    const Channels color{between(0, 255), between(0, 255), between(0, 255)};
    const RadialGlow glow = make_glow(shape, between(-40, float(width) + 40), between(-40, 90), radius, radius * between(0.5f, 2), color,
                                      between(0, 1.2f), width, height);
    Frame drawn(width, height);
    effects_test::scramble(drawn, uint32_t(round));
    Frame expected = drawn, without_depth = drawn;
    drawn.draw(1 + round % 9, [&](const Band &band) { draw_glow(band, glow); });
    for(int y = glow.top; y < glow.bottom; ++y) {
      const int32_t down = std::clamp(int32_t((int64_t(glow.y) + int64_t(y - glow.top) * glow.step_y) >> 16), -32767, 32767);
      glow_pixels(&expected.pixel(0, y), &expected.deep(0, y), glow.left, glow.right, bayer[y & 7], high_product(down, down), glow);
      glow_pixels(&without_depth.pixel(0, y), nullptr, glow.left, glow.right, bayer[y & 7], high_product(down, down), glow);
    }
    CHECK(drawn == expected);
    Frame bare = drawn;
    effects_test::scramble(bare, uint32_t(round));
    bare.draw(3, [&](const Band &band) {
      Band picture = band;
      picture.depth = nullptr;
      draw_glow(picture, glow);
    });
    CHECK(bare == without_depth);
  }
}

void cloud_rows_match_scalar() {
  for(const int width : effects_test::widths) {
    const View view = effects_test::view(effects_test::camera({1, 2, 3}, 200, 25), width, 40);
    Sky3DValue value = evening();
    for(const float cover : {0.05f, 0.5f, 1.0f}) {
      value.clouds = cover;
      const Prepared prepared(value, view);
      Frame drawn(width, 40);
      effects_test::scramble(drawn, 77);
      const Frame start = drawn;
      Frame expected = start;
      drawn.draw(3, [&](const Band &band) { draw_clouds(band, prepared.sky, tile); });
      for(int y = 0; y < 40; ++y) {
        FieldRow field;
        if(const uint32_t fade = set_cloud_row(prepared.sky, y, field))
          cloud_pixels(&expected.pixel(0, y), &expected.deep(0, y), 0, width, bayer[y & 7], tile, field, prepared.sky, fade);
      }
      CHECK(drawn == expected);
      if(cover == 1.0f && width >= 45) CHECK(!(drawn == start));
    }
  }
}

void no_haze_between_clouds() {
  PreparedSky sky{};
  sky.cloud_steps.set(32000, 32640);
  sky.view = effects_test::view(effects_test::camera({}, 0, 30), 45, 20);
  Frame frame(45, 20);
  frame.fill([](int x, int y) { return x * 977 + y * 31; }, [](int, int) { return 0; });
  const Frame start = frame;
  NoiseTile empty{};
  frame.draw(1, [&](const Band &band) { draw_clouds(band, sky, empty); });
  CHECK(frame == start);
}

void clouds_repeat_after_one_turn() {
  const View view = effects_test::view(effects_test::camera({}, 0, 30), 64, 48);
  Sky3DValue value = evening();
  const auto draw = [&](float phase) {
    value.cloud_phase = phase;
    const Prepared prepared(value, view);
    Frame frame(64, 48);
    frame.fill([](int, int) { return 0; }, [](int, int) { return 0; });
    frame.draw(1, [&](const Band &band) { draw_sky(band, prepared.sky, tile); });
    return frame;
  };
  CHECK(draw(0) == draw(1));
  CHECK(!(draw(0) == draw(0.3f)));
}

void flare_sees_only_the_free_part_of_the_sun() {
  constexpr int width = 160, height = 120;
  const View view = effects_test::view(effects_test::camera({}, 0, 0), width, height);
  const float radius = sun_radius(view);
  const FlareSun sun = flare_sun(view, {0.08f, 0.1f, -1}, radius);
  CHECK(sun.ahead && !flare_sun(view, {0, 0, 1}, radius).ahead);
  const auto visibility = [&](float wall, int bands, uint16_t offset) {
    Frame frame(width, height);
    frame.fill([](int, int) { return 0; }, [&](int x, int) { return (float(x) < wall ? 500 : 0) + offset; });
    uint16_t seen = 0;
    frame.draw(bands, [&](const Band &band) {
      const uint16_t part = flare_visible(band.depth, band.depth_stride, band.width, band.first_row, band.rows, sun, offset);
      CHECK(!(seen & part));
      seen = uint16_t(seen | part);
    });
    return flare_visibility(seen);
  };
  for(const int bands : {1, 2, 8, 120})
    for(const uint16_t offset : {uint16_t(0), uint16_t(1)}) {
      CHECK(visibility(0, bands, offset) == 1);
      CHECK(visibility(float(width), bands, offset) == 0);
      const float half = visibility(sun.x, bands, offset);
      CHECK(half > 0.2f && half < 0.8f && half == visibility(sun.x, 1, 0));
    }

  Frame start(width, height);
  effects_test::scramble(start, 8);
  const PreparedFlare flare = prepare_flare(sun, width, height, {255, 230, 200}, 0.8f, RedBits::Low);
  Frame whole = start, split = start, hidden = start;
  whole.draw(1, [&](const Band &band) { draw_flare(band, flare); });
  split.draw(8, [&](const Band &band) { draw_flare(band, flare); });
  CHECK(whole == split && !(whole == start));
  const PreparedFlare none = prepare_flare(sun, width, height, {255, 230, 200}, 0, RedBits::Low);
  hidden.draw(1, [&](const Band &band) { draw_flare(band, none); });
  CHECK(hidden == start);
}
}

int main() {
  build_noise_tile(tile, 4);
  horizon_follows_the_camera();
  fill_covers_exactly_the_band();
  clouds_and_glows_match_scalar();
  glow_shapes_match_scalar();
  cloud_rows_match_scalar();
  no_haze_between_clouds();
  clouds_repeat_after_one_turn();
  flare_sees_only_the_free_part_of_the_sun();
  std::puts("sky effect tests passed");
}
