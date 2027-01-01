#include "detail/water.hpp"
#include "effects_test.hpp"

namespace {
using namespace sdk;
using namespace sdk::effects;
using effects_test::Frame;

NoiseTile tile;

Sky3DValue noon() {
  Sky3DValue sky;
  sky.enabled = true;
  sky.sun = {-0.1f, 0.3f, -0.95f};
  return sky;
}
Water3DValue pool() {
  Water3DValue water;
  water.position = {0, 0.5f, -4};
  water.size_x = 5;
  water.size_z = 3;
  water.yaw = 0.4f;
  water.phase = 0.2f;
  return water;
}

struct Surface {
  std::vector<WaterSpan> spans;
  PreparedWater water;
  bool visible;
  Surface(const Water3DValue &value, const Sky3DValue &sky, const View &view) : spans(size_t(view.height)) {
    visible = prepare_water(value, sky, view, RedBits::High, spans.data(), water);
  }
  void draw(Frame &frame, int bands) const {
    if(visible) frame.draw(bands, [&](const Band &band) { draw_water(band, water, spans.data(), tile); });
  }
};

// Whether the ray through a pixel meets the surface, its view depth there, and how close it is to the
// outline in pixels.
struct Hit {
  bool inside;
  double depth, margin;
};
Hit trace(const Water3DValue &water, const View &view, int x, int y) {
  const Vec3D ray = view.ray(float(x), float(y));
  if(ray.y >= 0) return {false, 0, 1e9};
  const double depth = (double(water.position.y) - double(view.eye.y)) / double(ray.y);
  const double px = double(view.eye.x) + double(ray.x) * depth - double(water.position.x);
  const double pz = double(view.eye.z) + double(ray.z) * depth - double(water.position.z);
  const double c = std::cos(double(water.yaw)), s = std::sin(double(water.yaw));
  const double u = std::fabs(px * c - pz * s) / double(water.size_x) * 2, v = std::fabs(px * s + pz * c) / double(water.size_z) * 2;
  return {depth >= double(view.near_plane) && u <= 1 && v <= 1, depth, std::min(std::fabs(u - 1), std::fabs(v - 1))};
}

void covers_the_rectangle(const Water3DValue &water, const Camera3DValue &camera, bool seen) {
  constexpr int width = 163, height = 120;
  const View view = effects_test::view(camera, width, height);
  const Surface surface(water, noon(), view);
  CHECK(surface.visible == seen);
  Frame frame(width, height);
  frame.fill([](int, int) { return 0; }, [](int, int) { return 0; });
  surface.draw(frame, 4);
  int covered = 0;
  for(int y = 0; y < height; ++y)
    for(int x = 0; x < width; ++x) {
      const Hit hit = trace(water, view, x, y);
      const int stored = frame.deep(x, y), expected = hit.inside ? int(double(depth_numerator) * double(view.near_plane) / hit.depth) : 0;
      covered += stored != 0;
      // Too close to the outline to call, or too far away to have a depth.
      const bool near_cut = std::fabs(hit.depth - double(view.near_plane)) < 0.004;
      if(hit.margin < 0.02 || near_cut || (hit.inside && expected < 2)) continue;
      CHECK((stored != 0) == hit.inside);
      if(hit.inside) CHECK(std::abs(stored - expected) <= 1 + expected / 2000);
    }
  CHECK((covered > 100) == seen);
}

void outline_and_depth() {
  Water3DValue water = pool();
  covers_the_rectangle(water, effects_test::camera({0, 2, 0}, 0, -15), true);
  // Standing in the middle of it, so that its outline passes the near plane, and looking down at it.
  water.size_x = water.size_z = 30;
  for(const float yaw : {0.0f, 37.0f, 190.0f})
    for(const float pitch : {0.0f, -40.0f, -89.0f}) covers_the_rectangle(water, effects_test::camera({0.3f, 0.9f, -4}, yaw, pitch), true);
  // Almost in the surface.
  covers_the_rectangle(water, effects_test::camera({0.3f, 0.56f, -4}, 20, -5), true);
  // Shaking sideways.
  Camera3DValue tilted = effects_test::camera({0, 2, 0}, 0, -15);
  tilted.up = {0.12f, 1, 0};
  covers_the_rectangle(pool(), tilted, true);
  covers_the_rectangle(pool(), effects_test::camera({0, 2, 0}, 180, 0), false);
  covers_the_rectangle(pool(), effects_test::camera({0, 0.2f, 0}, 0, 0), false);
}

void bands_and_scalar_agree() {
  for(const int width : effects_test::widths)
    for(const bool round : {false, true})
      for(const float ripples : {0.0f, 0.5f, 1.0f}) {
        Water3DValue water = pool();
        water.round = round;
        water.ripples = ripples;
        Camera3DValue camera = effects_test::camera({0.4f, 1.4f, -1.5f}, 4, -14);
        camera.up = {ripples * 0.1f, 1, 0};
        const Surface surface(water, noon(), effects_test::view(camera, width, 90));
        Frame start(width, 90);
        effects_test::scramble(start, uint32_t(width) * 3);
        Frame whole = start, expected = start;
        surface.draw(whole, 1);
        for(const int bands : {2, 9, 90}) {
          Frame split = start;
          surface.draw(split, bands);
          CHECK(split == whole);
        }
        for(int y = surface.water.top; surface.visible && y < surface.water.bottom; ++y) {
          WaterRow row;
          if(set_water_row(surface.water, y, row))
            water_pixels(&expected.pixel(0, y), &expected.deep(0, y), surface.spans[size_t(y)].left, surface.spans[size_t(y)].right, bayer[y & 7], tile, row);
        }
        CHECK(whole == expected);
      }
}

void nearer_things_hide_it() {
  constexpr int width = 160, height = 120;
  const View view = effects_test::view(effects_test::camera({0, 2, 0}, 0, -15), width, height);
  const Surface surface(pool(), noon(), view);
  Frame start(width, height);
  const int wall = int(depth_numerator * view.near_plane / 1.5f);
  start.fill([](int x, int y) { return x * y; }, [&](int x, int) { return x < 80 ? wall : 1; });
  Frame frame = start;
  surface.draw(frame, 1);
  for(int y = 0; y < height; ++y)
    for(int x = 0; x < 80; ++x) CHECK(frame.pixel(x, y) == start.pixel(x, y) && frame.deep(x, y) == wall);
  CHECK(!(frame == start));
}

void still_mirror_shows_the_sky() {
  constexpr int width = 64, height = 120;
  const View view = effects_test::view(effects_test::camera({0, 2, 0}, 0, -20), width, height);
  Sky3DValue sky = noon();
  sky.sun_strength = 0;
  Water3DValue water = pool();
  water.size_x = water.size_z = 60;
  water.reflection = 1;
  water.ripples = 0;
  const Surface surface(water, sky, view);
  Frame frame(width, height);
  effects_test::scramble(frame, 4);
  frame.fill([](int, int) { return 0xf81f; }, [](int, int) { return 0; });
  surface.draw(frame, 1);
  int compared = 0;
  for(int y = 0; y < height; ++y) {
    if(!frame.deep(32, y)) continue;
    const Vec3D ray = view.ray(width / 2.0f - 0.5f, float(y));
    const SkyRow expected = dithered_row(sky_color(sky, -ray.y / length(ray), RedBits::High), y);
    for(int i = 0; i < 8; ++i) {
      const int a = frame.pixel(32 + i, y), b = expected.pixels[i];
      CHECK(std::abs((a >> 11) - (b >> 11)) <= 1 && std::abs((a >> 5 & 63) - (b >> 5 & 63)) <= 1 && std::abs((a & 31) - (b & 31)) <= 1);
      ++compared;
    }
  }
  CHECK(compared > 300);
}
}

int main() {
  build_noise_tile(tile, 2);
  outline_and_depth();
  bands_and_scalar_agree();
  nearer_things_hide_it();
  still_mirror_shows_the_sky();
  std::puts("water effect tests passed");
}
