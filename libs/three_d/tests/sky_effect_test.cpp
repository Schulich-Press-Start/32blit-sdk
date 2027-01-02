#include "detail/lens_flare.hpp"
#include "detail/sky.hpp"
#include "detail/sky_picture.hpp"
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
      const int32_t down = glow_row(glow, y);
      glow_pixels(&expected.pixel(0, y), &expected.deep(0, y), glow.left, glow.right, bayer[y & 7], down, glow);
      glow_pixels(&without_depth.pixel(0, y), nullptr, glow.left, glow.right, bayer[y & 7], down, glow);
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
    for(const float cover : {0.05f, 0.5f, 1.0f, 0.55f, 0.65f, 0.75f}) {
      value.clouds = cover;
      // Harder edges, other sizes and detail, and the author's own shape.
      value.cloud_softness = cover == 0.55f ? 0.0f : cover == 0.65f ? 0.4f : cover == 0.75f ? 0.8f : 1.0f;
      value.cloud_detail = cover == 0.55f ? 0.0f : 0.5f;
      value.cloud_size = cover == 0.65f ? 0.3f : 1.0f;
      const Prepared prepared(value, view);
      Frame drawn(width, 40);
      effects_test::scramble(drawn, 77);
      const Frame start = drawn;
      Frame expected = start;
      drawn.draw(3, [&](const Band &band) { draw_clouds(band, prepared.sky, tile); });
      for(int y = 0; y < 40; ++y) {
        FieldRow field;
        if(const uint32_t fade = set_cloud_row(prepared.sky, y, field))
          (prepared.sky.sharp ? cloud_pixels<true> : cloud_pixels<false>)(&expected.pixel(0, y), &expected.deep(0, y), 0, width, bayer[y & 7], tile,
                                                                          field, prepared.sky, fade);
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

void cloud_shapes_come_from_brightness() {
  NoiseTile shape;
  constexpr int size = NoiseTile::size;
  std::vector<uint16_t> pixels(size_t(size * size));
  for(int i = 0; i < size * size; ++i) pixels[size_t(i)] = i % size < size / 2 ? 0xffff : 0;
  build_cloud_shape(shape, pixels.data(), size, size);
  const auto at = [&](int x, int y) { return int(shape.value[y * NoiseTile::stride + x]); };
  CHECK(at(0, 0) == 255 && at(size / 2 - 1, 9) == 255 && at(size / 2, 9) == 0 && at(size, size) == 255);
  // Larger images are averaged, smaller ones smoothed across their repeating edges.
  const std::vector<uint16_t> large(256 * 128, 63 << 5);
  build_cloud_shape(shape, large.data(), 256, 128);
  CHECK(at(3, 3) == 150 && at(size, 7) == 150);
  const uint16_t two[2] = {0xffff, 0};
  build_cloud_shape(shape, two, 2, 1);
  CHECK(at(15, 0) > 240 && at(47, 5) < 15 && at(0, 0) > 100 && at(0, 0) < 155);

  // White is cloud everywhere and black nowhere, whatever the built-in tile holds.
  const View view = effects_test::view(effects_test::camera({}, 0, 50), 64, 48);
  Sky3DValue value = evening();
  value.clouds = 0.4f;
  value.cloud_detail = 0;
  for(const uint16_t fill : {uint16_t(0), uint16_t(0xffff)}) {
    build_cloud_shape(shape, &fill, 1, 1);
    Prepared prepared(value, view);
    prepared.sky.cloud_shape = &shape;
    Frame frame(64, 48);
    frame.fill([](int, int) { return 0; }, [](int, int) { return 0; });
    frame.draw(1, [&](const Band &band) { draw_clouds(band, prepared.sky, tile); });
    for(int y = 0; y < 48; ++y) for(int x = 0; x < 64; ++x) CHECK((frame.pixel(x, y) != 0) == (fill != 0));
  }
}

// A picture whose texels name their own column and row.
struct Painted {
  static constexpr int width = 256, height = 128;
  std::vector<uint16_t> pixels = std::vector<uint16_t>(size_t(width * height));
  SkyPicture picture;
  explicit Painted(const View &view, float turn = 0, bool smooth = false) {
    for(int i = 0; i < width * height; ++i) pixels[size_t(i)] = uint16_t((i / width) << 8 | i % width);
    picture.pixels = pixels.data();
    picture.shift = 8;
    picture.rows = height;
    picture.set(view, turn, smooth);
  }
};

void painted_sky_is_where_it_belongs() {
  constexpr double turn = 6.283185307179586;
  for(const int width : {163, 320})
    for(const float pitch : {0.0f, 35.0f, 62.0f, 89.0f, -50.0f, -90.0f})
      for(const float fov : {40.0f, 100.0f}) {
        constexpr int height = 120;
        Camera3DValue camera = effects_test::camera({40, 2, -7}, 33, pitch);
        camera.fov_degrees = fov;
        // Rolled, and never along the view.
        camera.up = {0.5f, 0.7f, 0.5f};
        const View view = effects_test::view(camera, width, height);
        const Painted sky(view, 0.3f);
        Frame frame(width, height);
        frame.fill([](int, int) { return 0; }, [](int, int) { return 0; });
        frame.draw(3, [&](const Band &band) { draw_sky_picture(band, sky.picture); });
        // No place may be off by more than a pixel, however steep the picture is there.
        const double pixel = 1.0 / double(view.focal_y);
        for(int y = 0; y < height; ++y)
          for(int x = 0; x < width; ++x) {
            const Vec3D to = view.ray(float(x), float(y));
            const int column = frame.pixel(x, y) & 255, row = frame.pixel(x, y) >> 8;
            const double around = ((column + 0.5) / Painted::width - 0.5 - double(0.3f)) * turn, up = (0.5 - (row + 0.5) / Painted::height) * turn / 2;
            const double flat = std::cos(up), dx = flat * std::sin(around), dy = std::sin(up), dz = -flat * std::cos(around);
            const double cosine = (dx * double(to.x) + dy * double(to.y) + dz * double(to.z)) / double(length(to));
            // Half the diagonal of a texel is how far its middle can be from a place inside it.
            CHECK(std::acos(std::min(cosine, 1.0)) < 0.71 * turn / Painted::width + 1.2 * pixel);
          }
      }
}

void painted_sky_fills_only_what_is_open() {
  for(const int width : effects_test::widths)
    for(const float pitch : {10.0f, 86.0f})
      for(const bool soft : {false, true}) {
        const View view = effects_test::view(effects_test::camera({}, 170, pitch), width, 64);
        const Painted sky(view, 0.02f, soft);
        Frame start(width, 64);
        effects_test::scramble(start, uint32_t(width) + 3);
        Frame whole = start;
        whole.draw(1, [&](const Band &band) { draw_sky_picture(band, sky.picture); });
        for(const int bands : {2, 5, 64}) {
          Frame split = start;
          split.draw(bands, [&](const Band &band) { draw_sky_picture(band, sky.picture); });
          CHECK(split == whole);
        }
        int painted = 0;
        for(int y = 0; y < 64; ++y)
          for(int x = 0; x < width; ++x) {
            CHECK(whole.deep(x, y) == start.deep(x, y));
            if(start.deep(x, y)) CHECK(whole.pixel(x, y) == start.pixel(x, y));
            else painted += whole.pixel(x, y) != start.pixel(x, y);
          }
        CHECK(painted > 0);
      }
}

void painted_runs_match_single_texels() {
  std::mt19937 random(11);
  Painted sky(effects_test::view(effects_test::camera({}, 0, 0), 160, 120));
  for(uint16_t &pixel : sky.pixels) pixel = uint16_t(random());
  for(int round = 0; round < 4000; ++round) {
    sky.picture.smooth = round & 1;
    const int count = round % 3 ? 16 : 1 + int(random() % 16), row = round & 7;
    SkyPlace at{uint32_t(random()), int32_t(random() % (126u << 16)) + 64};
    const SkyPlace step{uint32_t(int32_t(random() % (1u << 26)) - (1 << 25)), (int32_t(random() % (126u << 16)) + 64 - at.v) / 16};
    uint16_t drawn[16], expected[16], depth[16];
    for(int i = 0; i < 16; ++i) {
      drawn[i] = expected[i] = uint16_t(random());
      depth[i] = round % 4 < 2 || random() % 3 ? 0 : 77;
    }
    sky_picture_run(drawn, depth, 0, count, sky.picture, at, step, bayer[row]);
    for(int i = 0; i < count; ++i, at.u += step.u, at.v += step.v)
      if(!depth[i]) expected[i] = sky_texel(sky.picture, at, bayer[row][i & 7]);
    CHECK(std::equal(drawn, drawn + 16, expected));
  }
}

void upper_half_goes_on_below_the_horizon() {
  constexpr int width = 64, height = 16;
  const int rows = sky_picture_rows(width, height);
  CHECK(rows == 20 && sky_picture_rows(64, 32) == 32);
  std::vector<uint16_t> pixels(size_t(width * rows));
  for(int i = 0; i < width * height; ++i) pixels[size_t(i)] = i % width < width / 2 ? 0xffff : 0;
  continue_sky_picture(pixels.data(), width, height, rows);
  const auto green = [&](int x, int y) { return int(pixels[size_t(y * width + x)] >> 5 & 63); };
  // Left and right start apart and meet.
  int apart = 63;
  for(int y = height; y < rows; ++y) {
    CHECK(green(0, y) - green(40, y) < apart);
    apart = green(0, y) - green(40, y);
  }
  CHECK(green(0, height) > 45 && std::abs(apart) <= 1 && std::abs(green(0, rows - 1) - 31) <= 1);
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
  cloud_shapes_come_from_brightness();
  painted_sky_is_where_it_belongs();
  painted_sky_fills_only_what_is_open();
  painted_runs_match_single_texels();
  upper_half_goes_on_below_the_horizon();
  flare_sees_only_the_free_part_of_the_sun();
  std::puts("sky effect tests passed");
}
