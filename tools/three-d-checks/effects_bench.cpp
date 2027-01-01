// Prices each atmosphere kernel alone at 320x240, on one thread and without the renderer.
//   effects_bench [repeats]            one row per kernel: time, pixels changed and a checksum
// Each row has two times. `band` draws in a small buffer that is still in the cache, as the renderer does;
// `frame` draws straight into a whole picture, as the presenter does for the lens flare and warped rain.
//   effects_bench --run NAME TIMES     only runs one kernel, for instruction counters
// The checksum is of the whole picture and depth, so it must be equal on every machine.
#include "day_cycle_3d.hpp"
#include "detail/fog.hpp"
#include "detail/lens_flare.hpp"
#include "detail/light_beam.hpp"
#include "detail/water.hpp"
#include "detail/weather.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
using namespace sdk;
using namespace sdk::effects;

constexpr int width = 320, height = 240, pixel_count = width * height, band_count = 8;

using Clock = std::chrono::steady_clock;

struct Scene {
  std::vector<uint16_t> pixels, depth, start_pixels, start_depth;
  NoiseTile clouds, ripples;
  View view;
  DayState3D day;
  SkyRow rows[height];
  PreparedSky sky;
  Fog fog;
  Weather3DValue weather;
  PreparedWeather drops;
  Water3DValue pool;
  WaterSpan spans[height];
  PreparedWater water;
  PreparedFlare flare;
  FlareSun sun;
  // Volatile, or the compiler works out the whole pose beforehand.
  volatile float beam_length = 3;
  uint8_t beam[beam_image_width * beam_image_height];
  // Results of kernels that draw nothing, so they cannot be optimised away.
  float sum = 0;
  // One band of the renderer, and the time spent drawing in it.
  bool in_band = false;
  uint16_t band_pixels[pixel_count / band_count], band_depth[pixel_count / band_count];
  Clock::duration drawing{};
};
Scene scene;

// A floor with pillars in front of a colonnade: `open_sky` leaves only the horizon's lower half closed.
void look(float pitch, bool open_sky, float hours) {
  constexpr float radians = 3.14159265f / 180.0f;
  Camera3DValue camera;
  camera.position = {0, 2.2f, 5};
  camera.target = {0, 2.2f + std::sin(pitch * radians), 5 - std::cos(pitch * radians)};
  scene.view.set(camera, width, height);
  scene.day = day_state3d(hours, 0);
  set_clouds3d(scene.day, 0.45f);
  scene.day.sky.cloud_phase = 0.2f;
  prepare_sky(scene.day.sky, scene.view, RedBits::High, scene.rows, scene.sky);
  for(int y = 0; y < height; ++y)
    for(int x = 0; x < width; ++x) {
      const Vec3D ray = scene.view.ray(float(x), float(y));
      float distance = ray.y < 0 ? -2.2f / ray.y : 0;
      if(distance > 60) distance = 0;
      if(!open_sky) {
        const float wall = 11, across = ray.x * wall, up = 2.2f + ray.y * wall;
        const bool pillar = across - 2.2f * std::floor(across / 2.2f) < 0.45f && up < 2.6f, beam = up >= 2.6f && up < 3;
        if((pillar || beam || (up < 0.7f)) && up >= 0 && (distance == 0 || distance > wall)) distance = wall;
      }
      const size_t i = size_t(y * width + x);
      scene.start_depth[i] = distance > 0 ? uint16_t(depth_numerator * scene.view.near_plane / distance) : 0;
      scene.start_pixels[i] = distance > 0 ? uint16_t(0x8410 + (x / 9 ^ y / 5) * 33) : scene.rows[y].pixels[x & 7];
    }
}

template<class Draw>
void in_bands(Draw &&draw) {
  constexpr int rows = height / band_count;
  for(int i = 0; i < band_count; ++i) {
    uint16_t *pixels = scene.pixels.data() + i * rows * width, *depth = scene.depth.data() + i * rows * width;
    if(!scene.in_band) {
      draw(Band{pixels, width, depth, width, width, i * rows, rows});
      continue;
    }
    std::memcpy(scene.band_pixels, pixels, sizeof(scene.band_pixels));
    std::memcpy(scene.band_depth, depth, sizeof(scene.band_depth));
    const auto begin = Clock::now();
    draw(Band{scene.band_pixels, width, scene.band_depth, width, width, i * rows, rows});
    scene.drawing += Clock::now() - begin;
    std::memcpy(pixels, scene.band_pixels, sizeof(scene.band_pixels));
    std::memcpy(depth, scene.band_depth, sizeof(scene.band_depth));
  }
}

void set_weather(WeatherKind3D kind) {
  look(-12, false, 17.5f);
  scene.weather.enabled = true;
  scene.weather.kind = kind;
  scene.weather.amount = 1;
  scene.weather.wind_x = 1;
  scene.weather.time = 12.34;
}
void set_water(float pitch, float distance, float size) {
  look(pitch, false, 17.5f);
  scene.pool = {};
  scene.pool.round = true;
  scene.pool.size_x = scene.pool.size_z = size;
  scene.pool.position = {0, 0.553f, 5 - distance};
  for(uint16_t &depth : scene.start_depth) depth = std::min<uint16_t>(depth, 200);
  prepare_water(scene.pool, scene.day.sky, scene.view, RedBits::High, scene.spans, scene.water);
}
void set_sky_full() { look(20, true, 12); }
void set_courtyard() { look(-12, false, 17.5f); }
void set_rain() {
  set_weather(WeatherKind3D::Rain);
  prepare_weather(scene.weather, scene.view, RedBits::High, scene.drops);
}
void set_snow() {
  set_weather(WeatherKind3D::Snow);
  prepare_weather(scene.weather, scene.view, RedBits::High, scene.drops);
}
void set_far_water() { set_water(-12, 8.2f, 2.94f); }
void set_near_water() { set_water(-22, 3, 2.94f); }
void set_fog() {
  look(-12, false, 17.5f);
  Fog3DValue value;
  value.start = 5;
  value.end = 22;
  scene.fog = make_fog(value, scene.view.near_plane, RedBits::High);
}
void set_flare() {
  look(6, false, 17.0f);
  scene.sun = flare_sun(scene.view, scene.day.sky.sun, sun_radius(scene.view));
  scene.flare = prepare_flare(scene.sun, width, height, scene.day.sky.sun_color, 0.8f, RedBits::High);
}

void clear_frame() {
  std::fill(scene.pixels.begin(), scene.pixels.end(), uint16_t(0x1234));
}
void run_fill_sky() { in_bands([](const Band &band) { fill_sky(band, scene.rows); }); }
void run_clouds() { in_bands([](const Band &band) { draw_clouds(band, scene.sky, scene.clouds); }); }
void run_glows() {
  in_bands([](const Band &band) {
    draw_glow(band, scene.sky.halo);
    draw_glow(band, scene.sky.sun);
  });
}
void run_fog() { in_bands([](const Band &band) { draw_fog(band, scene.fog); }); }
void run_weather() { in_bands([](const Band &band) { draw_weather(band, scene.drops); }); }
void run_water() { in_bands([](const Band &band) { draw_water(band, scene.water, scene.spans, scene.ripples); }); }
void run_flare() { in_bands([](const Band &band) { draw_flare(band, scene.flare); }); }
void run_visibility() {
  in_bands([](const Band &band) { scene.sum += flare_visibility(flare_visible(band.depth, band.depth_stride, band.width, band.first_row, band.rows, scene.sun)); });
}
void run_prepare_sky() { prepare_sky(scene.day.sky, scene.view, RedBits::High, scene.rows, scene.sky); }
void run_prepare_weather() { prepare_weather(scene.weather, scene.view, RedBits::High, scene.drops); }
void run_prepare_water() { prepare_water(scene.pool, scene.day.sky, scene.view, RedBits::High, scene.spans, scene.water); }
void run_day() { scene.sum += day_state3d(17.5f, 24).light_strength; }
void run_beam() {
  const float length = scene.beam_length;
  Affine3D world;
  world.m[3] = length;
  const BeamPose beam = beam_pose(world, {length * 2, 1, 2}, length, 1);
  scene.sum += beam.opacity + beam.pose.m[0];
}
void run_beam_image() { build_beam_image(0.3f, 1, scene.beam); }

struct Kernel {
  const char *name;
  void (*set)();
  void (*run)();
};
constexpr Kernel kernels[] = {
  {"clear", set_courtyard, clear_frame},
  {"fill-sky", set_courtyard, run_fill_sky},
  {"clouds-courtyard", set_courtyard, run_clouds},
  {"clouds-full-sky", set_sky_full, run_clouds},
  {"sun-and-halo", set_courtyard, run_glows},
  {"fog", set_fog, run_fog},
  {"rain", set_rain, run_weather},
  {"snow", set_snow, run_weather},
  {"water-far", set_far_water, run_water},
  {"water-3m", set_near_water, run_water},
  {"flare", set_flare, run_flare},
  {"flare-visibility", set_flare, run_visibility},
  {"prepare-sky", set_courtyard, run_prepare_sky},
  {"prepare-rain", set_rain, run_prepare_weather},
  {"prepare-snow", set_snow, run_prepare_weather},
  {"prepare-water", set_near_water, run_prepare_water},
  {"day-state", set_courtyard, run_day},
  {"beam-pose", set_courtyard, run_beam},
  {"beam-image", set_courtyard, run_beam_image},
};

void restore() {
  scene.pixels = scene.start_pixels;
  scene.depth = scene.start_depth;
}

uint32_t checksum() {
  uint32_t hash = 2166136261u;
  const auto add = [&hash](const std::vector<uint16_t> &values) {
    for(const uint16_t value : values) hash = (hash ^ value) * 16777619u;
  };
  add(scene.pixels);
  add(scene.depth);
  return hash;
}

void measure(const Kernel &kernel, int repeats) {
  kernel.set();
  std::vector<double> times;
  double medians[2];
  uint32_t sums[2];
  for(const bool in_band : {true, false}) {
    scene.in_band = in_band;
    times.clear();
    for(int i = 0; i < repeats; ++i) {
      restore();
      scene.drawing = {};
      const auto begin = Clock::now();
      kernel.run();
      const auto whole = Clock::now() - begin;
      // Kernels without bands have only the whole time.
      times.push_back(std::chrono::duration<double, std::micro>(scene.drawing.count() ? scene.drawing : whole).count());
    }
    std::nth_element(times.begin(), times.begin() + ptrdiff_t(times.size() / 2), times.end());
    medians[in_band] = times[times.size() / 2];
    sums[in_band] = checksum();
  }
  int changed = 0;
  for(int i = 0; i < pixel_count; ++i) changed += scene.pixels[size_t(i)] != scene.start_pixels[size_t(i)];
  std::printf("%-18s band %8.1f us  frame %8.1f us  changed %6d  checksum %08x%s\n", kernel.name, medians[1], medians[0], changed,
              unsigned(sums[0]), sums[0] == sums[1] ? "" : "  BANDS DIFFER");
  std::fflush(stdout);
}
}

int main(int argc, char **argv) {
  scene.pixels.resize(pixel_count);
  scene.depth.resize(pixel_count);
  scene.start_pixels.resize(pixel_count);
  scene.start_depth.resize(pixel_count);
  build_noise_tile(scene.clouds, 4);
  build_noise_tile(scene.ripples, 2);
  if(argc == 4 && !std::strcmp(argv[1], "--run")) {
    for(const Kernel &kernel : kernels) {
      if(std::strcmp(argv[2], kernel.name)) continue;
      kernel.set();
      restore();
      for(int i = std::atoi(argv[3]); i > 0; --i) kernel.run();
      return 0;
    }
    std::fprintf(stderr, "unknown kernel %s\n", argv[2]);
    return 2;
  }
  const int repeats = argc > 1 ? std::max(std::atoi(argv[1]), 1) : 300;
  std::printf("320x240, %d bands, one thread, %s, %d repeats\n", band_count, BLIT3D_EFFECTS_NEON ? "NEON" : "scalar", repeats);
  for(const Kernel &kernel : kernels) measure(kernel, repeats);
  // Keeps the results of kernels that draw nothing.
  std::printf("control %.3f %u\n", double(scene.sum), unsigned(scene.beam[beam_image_width * 10 + 16]));
}
