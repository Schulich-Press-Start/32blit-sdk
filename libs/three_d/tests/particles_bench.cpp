// Prices each 3D particle preset in a small scene, near and far, and draws the picture sheet.
//   blit_particles_bench [options]
//     --preset NAME     fire, smoke, sparks, steam, explosion or all (default all)
//     --distance WHERE  near (1.5 m), far (8 m), both (default) or a number of metres
//     --frames N        measured frames per row (default 240)
//     --amount A        0 to 4 (default 1)
//     --limit PIXELS    ParticleLimits3D::pixels (default 0, one picture)
//     --emitters N      copies of the effect side by side, 1 to 8 (default 1)
//     --sheet FILE      write every row's picture, moved half a second into the effect, to one PPM image
// Each row draws the same frames twice in turns: without particles and with them. `without` and `with` are
// whole render() calls; `added` is their difference in wall time, `cpu` the same in CPU time of all lanes.
// `update` is one 10 ms step of the simulation, `write` one frame's particle list. Times are medians of
// wall time in microseconds, CPU times are averages. The checksum covers every picture with particles.
#include "particles_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Times = std::vector<float>;
constexpr const char *names[] = {"fire", "smoke", "sparks", "steam", "explosion"};
constexpr uint32_t step_ms = 10;
// A 30 or 60 frames per second game runs one to three steps per frame.
constexpr int steps_per_frame = 2;
constexpr float near_distance = 1.5f, far_distance = 8;

struct Options {
  int preset = -1, frames = 240, emitters = 1;
  float distance = 0, amount = 1;
  uint32_t limit = 0;
  const char *sheet = nullptr;
};

[[noreturn]] void stop(const char *problem) {
  std::fprintf(stderr, "blit_particles_bench: %s\n", problem);
  std::exit(2);
}
double cpu_us() {
#if defined(__linux__)
  timespec now;
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &now);
  return double(now.tv_sec) * 1e6 + double(now.tv_nsec) * 1e-3;
#else
  return double(std::clock()) * 1e6 / CLOCKS_PER_SEC;
#endif
}
float since(Clock::time_point start) { return std::chrono::duration<float, std::micro>(Clock::now() - start).count(); }
float median(Times &times) {
  std::nth_element(times.begin(), times.begin() + std::ptrdiff_t(times.size() / 2), times.end());
  return times[times.size() / 2];
}

// An evening courtyard: a floor, a back wall and two pillars, so particles meet ground, walls and sky.
struct Scene {
  sdk::Error3D error{};
  std::unique_ptr<sdk::Renderer3D> renderer;
  int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
  std::vector<uint16_t> pixels = std::vector<uint16_t>(size_t(width) * size_t(height));
  blit::Surface surface{reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(width, height)};

  void check(bool ok) const {
    if(!ok || error != sdk::Error3D::None) stop(sdk::error_text(error));
  }
  Scene() {
    sdk::Config3D config;
    config.clear_color = {46, 54, 84};
    renderer = sdk::Renderer3D::create(config, error);
    check(bool(renderer));
    std::vector<uint16_t> stones(64 * 64);
    for(int y = 0; y < 64; ++y)
      for(int x = 0; x < 64; ++x) {
        const int row = y / 16, shifted = (x + row % 2 * 16) % 64;
        const bool gap = y % 16 == 0 || shifted % 32 == 0;
        const int tone = gap ? 8 : 15 + (x * 7 + y * 13 + x * y) % 5 - 2 + (row + shifted / 32) % 3;
        stones[size_t(y * 64 + x)] = uint16_t(tone | tone * 2 << 5 | (tone - 1) << 11);
      }
    const auto texture = renderer->create_texture({stones.data(), 64, 64}, error);
    check(bool(texture));
    check(renderer->set_directional_light({-.4f, -1, -.6f}, {255, 226, 196}, .55f, error));
    box(texture, {-7, -.5f, -9}, {7, 0, 9}, 1);
    box(texture, {-7, 0, -3.5f}, {7, 1.7f, -3}, 1);
    box(texture, {-1.9f, 0, -1.7f}, {-1.5f, 2.3f, -1.3f}, 1);
    box(texture, {1.5f, 0, -1.7f}, {1.9f, 2.3f, -1.3f}, 1);
  }
  void box(sdk::Texture3D texture, sdk::Vec3D low, sdk::Vec3D high, float repeat) {
    std::vector<sdk::Vertex3D> vertices;
    std::vector<uint32_t> indices;
    const float size[3] = {high.x - low.x, high.y - low.y, high.z - low.z}, from[3] = {low.x, low.y, low.z};
    for(int axis = 0; axis < 3; ++axis)
      for(int side = 0; side < 2; ++side) {
        const int a = (axis + 1) % 3, b = (axis + 2) % 3;
        const auto first = uint32_t(vertices.size());
        for(int corner = 0; corner < 4; ++corner) {
          const float s = float(corner == 1 || corner == 2), t = float(corner > 1);
          float at[3], normal[3] = {};
          at[axis] = from[axis] + float(side) * size[axis];
          at[a] = from[a] + s * size[a];
          at[b] = from[b] + t * size[b];
          normal[axis] = side ? 1.f : -1.f;
          const float u = (axis == 0 ? t * size[b] : s * size[a]) * repeat, v = (axis == 0 ? s * size[a] : t * size[b]) * repeat;
          vertices.push_back({{at[0], at[1], at[2]}, {normal[0], normal[1], normal[2]}, u, v});
        }
        for(const uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u}) indices.push_back(first + index);
      }
    const auto mesh = renderer->create_mesh({vertices.data(), vertices.size(), indices.data(), indices.size()}, error);
    check(bool(mesh));
    check(bool(renderer->create_instance(mesh, texture, error)));
  }
  void look(float distance) {
    sdk::Camera3DValue camera;
    camera.position = {0, .55f + distance * .14f, distance};
    camera.target = {0, .75f, 0};
    camera.fov_degrees = 52;
    camera.far_plane = 60;
    check(renderer->set_camera(camera, error));
  }
  void draw(const std::vector<sdk::Particle3DValue> &particles, size_t count) {
    check(renderer->set_particles(particles.data(), count, error));
    check(renderer->render(surface, error));
  }
};

struct Effects {
  std::vector<sdk::ParticleEffect3D> playing;
  std::vector<sdk::Particle3DValue> particles;
  uint32_t now = 0;

  Effects(const Options &options, int preset) : playing(size_t(options.emitters)) {
    sdk::ParticleSettings3D settings;
    settings.preset = sdk::ParticlePreset3D(preset);
    settings.amount = options.amount;
    const auto recipe = sdk::particle_recipe3d(settings);
    size_t room = 0;
    for(size_t i = 0; i < playing.size(); ++i) {
      if(!playing[i].prepare(recipe)) stop("invalid effect");
      room += playing[i].capacity();
      sdk::Affine3D pose;
      pose.m[3] = (float(i) - float(playing.size() - 1) * .5f) * .9f;
      pose.m[7] = .05f;
      // A steady effect has reached its full size. Bursts start at once.
      playing[i].start(now, pose, uint32_t(i + 1), recipe.layers[0].burst_every_ms ? 0 : 3000);
    }
    particles.resize(room);
  }
  void step() {
    now += step_ms;
    for(auto &effect : playing) effect.update(now);
  }
  size_t write() {
    size_t count = 0;
    for(const auto &effect : playing) count += effect.write(particles.data() + count, particles.size() - count);
    return count;
  }
};

void measure(Scene &scene, const Options &options, int preset, float distance) {
  Effects effects(options, preset);
  scene.check(scene.renderer->prepare_particles({uint16_t(effects.particles.size()), options.limit}, scene.error));
  scene.look(distance);
  Times update, write, without, with, added;
  double cpu[2] = {};
  uint64_t particles = 0, pixels = 0, shrunk = 0;
  uint32_t most_pixels = 0, hash = 2166136261u;
  for(int frame = -8; frame < options.frames; ++frame) {
    for(int i = 0; i < steps_per_frame; ++i) {
      const auto start = Clock::now();
      effects.step();
      if(frame >= 0) update.push_back(since(start));
    }
    auto start = Clock::now();
    const size_t count = effects.write();
    if(frame >= 0) write.push_back(since(start));
    float wall[2];
    for(const int side : {0, 1}) {
      const double cpu_start = cpu_us();
      start = Clock::now();
      scene.draw(effects.particles, side ? count : 0);
      wall[side] = since(start);
      if(frame >= 0) cpu[side] += cpu_us() - cpu_start;
    }
    if(frame < 0) continue;
    without.push_back(wall[0]);
    with.push_back(wall[1]);
    added.push_back(wall[1] - wall[0]);
    const auto stats = scene.renderer->stats();
    particles += stats.particles;
    pixels += stats.particle_pixels;
    shrunk += stats.shrunk_particles;
    most_pixels = std::max(most_pixels, stats.particle_pixels);
    for(const uint16_t pixel : scene.pixels) hash = (hash ^ pixel) * 16777619u;
  }
  const auto frames = uint64_t(options.frames);
  const float worst = *std::max_element(added.begin(), added.end());
  std::printf("%-9s %4.1f m  update %6.1f  write %6.1f  without %7.0f  with %7.0f  added %6.0f (worst %6.0f)  cpu %+6.0f  particles %3u  pixels %6u (most %6u)  "
              "shrunk %3u  checksum %08x\n",
              names[preset], double(distance), double(median(update)), double(median(write)), double(median(without)), double(median(with)), double(median(added)),
              double(worst), (cpu[1] - cpu[0]) / double(frames), unsigned(particles / frames), unsigned(pixels / frames), unsigned(most_pixels), unsigned(shrunk / frames),
              unsigned(hash));
  std::fflush(stdout);
}

void draw_sheet(Scene &scene, const Options &options, const std::vector<int> &presets, const std::vector<float> &distances) {
  const int width = scene.width, height = scene.height, columns = int(presets.size());
  std::vector<uint8_t> image(size_t(width * columns) * size_t(height) * distances.size() * 3);
  for(size_t row = 0; row < distances.size(); ++row)
    for(int column = 0; column < columns; ++column) {
      Effects effects(options, presets[size_t(column)]);
      scene.check(scene.renderer->prepare_particles({uint16_t(effects.particles.size()), options.limit}, scene.error));
      scene.look(distances[row]);
      for(int i = 0; i < (presets[size_t(column)] == 4 ? 28 : 50); ++i) effects.step();
      scene.draw(effects.particles, effects.write());
      for(int y = 0; y < height; ++y)
        for(int x = 0; x < width; ++x) {
          const unsigned pixel = scene.pixels[size_t(y * width + x)];
          uint8_t *out = &image[((row * size_t(height) + size_t(y)) * size_t(width * columns) + size_t(column * width + x)) * 3];
          out[0] = uint8_t((pixel & 31) * 255 / 31);
          out[1] = uint8_t((pixel >> 5 & 63) * 255 / 63);
          out[2] = uint8_t((pixel >> 11) * 255 / 31);
        }
    }
  std::FILE *file = std::fopen(options.sheet, "wb");
  if(!file) stop("cannot write the sheet");
  std::fprintf(file, "P6\n%d %d\n255\n", width * columns, height * int(distances.size()));
  const bool written = std::fwrite(image.data(), 1, image.size(), file) == image.size();
  if(std::fclose(file) || !written) stop("cannot write the sheet");
}

float number(const char *text, float low, float high) {
  char *end = nullptr;
  const float value = std::strtof(text, &end);
  if(end == text || *end || !(value >= low && value <= high)) stop("number out of range");
  return value;
}
}

int main(int argc, char **argv) {
  Options options;
  for(int i = 1; i < argc; i += 2) {
    if(i + 1 >= argc) stop("every option needs a value; see the top of particles_bench.cpp");
    const std::string name = argv[i];
    const char *value = argv[i + 1];
    if(name == "--preset") {
      options.preset = -2;
      if(!std::strcmp(value, "all")) options.preset = -1;
      for(int preset = 0; preset < 5; ++preset) if(!std::strcmp(value, names[preset])) options.preset = preset;
      if(options.preset == -2) stop("unknown preset");
    } else if(name == "--distance") {
      if(!std::strcmp(value, "near")) options.distance = near_distance;
      else if(!std::strcmp(value, "far")) options.distance = far_distance;
      else if(std::strcmp(value, "both")) options.distance = number(value, .2f, 50);
    } else if(name == "--frames") options.frames = int(number(value, 1, 100000));
    else if(name == "--amount") options.amount = number(value, 0, 4);
    else if(name == "--limit") options.limit = uint32_t(number(value, 0, 10000000));
    else if(name == "--emitters") options.emitters = int(number(value, 1, 8));
    else if(name == "--sheet") options.sheet = value;
    else stop("unknown option; see the top of particles_bench.cpp");
  }
  std::vector<int> presets;
  for(int preset = 0; preset < 5; ++preset) if(options.preset < 0 || options.preset == preset) presets.push_back(preset);
  const std::vector<float> distances = options.distance > 0 ? std::vector<float>{options.distance} : std::vector<float>{near_distance, far_distance};
  Scene scene;
  if(options.sheet) {
    draw_sheet(scene, options, presets, distances);
    return 0;
  }
  std::printf("%dx%d, %d frames a row, amount %.2f, %d emitter(s), limit %u pixels (0 is one picture)\n", scene.width, scene.height, options.frames,
              double(options.amount), options.emitters, unsigned(options.limit));
  for(const float distance : distances)
    for(const int preset : presets) measure(scene, options, preset, distance);
}
