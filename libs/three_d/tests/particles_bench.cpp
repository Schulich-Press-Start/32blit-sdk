// Prices each 3D particle preset and each kind of see-through picture and mesh in a small scene, near and far,
// and draws the picture sheet.
//   blit_particles_bench [options]
//     --preset NAME     fire, smoke, sparks, steam, explosion; rings, bands, column, launch-pad, shockwave, circle,
//                       flash, puffs, streaks, shield; presets, pictures or all (default all)
//     --distance WHERE  near, far, both (default) or a number of metres. Presets: 1.5 m and 8 m. Pictures: the worst
//                       place to stand, inside the effect or right in front of it, and 4 m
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
constexpr const char *names[] = {"fire", "smoke", "sparks", "steam", "explosion", "rings", "bands", "column", "launch-pad",
                                 "shockwave", "circle", "flash", "puffs", "streaks", "shield"};
constexpr int preset_count = 5, name_count = 15;
enum Show { Rings = preset_count, Bands, Column, LaunchPad, Shockwave, Circle, Flash, Puffs, Streaks, Shield };
constexpr uint32_t step_ms = 10;
// A 30 or 60 frames per second game runs one to three steps per frame.
constexpr int steps_per_frame = 2;
constexpr float near_distance = 1.5f, far_distance = 8, far_pictures = 4;

struct Options {
  int first = 0, last = name_count, frames = 240, emitters = 1;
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
  void look(sdk::Vec3D from, sdk::Vec3D at) {
    sdk::Camera3DValue camera;
    camera.position = from;
    camera.target = at;
    camera.far_plane = 60;
    check(renderer->set_camera(camera, error));
  }
  void draw(const sdk::ParticleList3D &list) {
    check(renderer->set_particles(list, error));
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
  sdk::ParticleLimits3D room() const {
    sdk::ParticleLimits3D limits;
    limits.particles = uint16_t(particles.size());
    return limits;
  }
  void look(Scene &scene, float distance) const { scene.look(distance); }
  sdk::ParticleList3D write() {
    sdk::ParticleList3D list;
    list.particles = particles.data();
    for(const auto &effect : playing) list.particle_count += effect.write(particles.data() + list.particle_count, particles.size() - list.particle_count);
    return list;
  }
};

// Pictures made here, so that the program needs no files.
struct Art {
  int size;
  std::vector<uint16_t> pixels;
  std::vector<uint8_t> alpha;
  template<class Cover> Art(int size, Cover &&cover) : size(size), pixels(size_t(size * size), 0xffff), alpha(size_t(size * size)) {
    for(int y = 0; y < size; ++y)
      for(int x = 0; x < size; ++x)
        alpha[size_t(y * size + x)] = uint8_t(std::clamp(cover((float(x) + .5f) / float(size) * 2 - 1, (float(y) + .5f) / float(size) * 2 - 1), 0.0f, 1.0f) * 255 + .5f);
  }
  sdk::Texture3DView view() const { return {pixels.data(), uint16_t(size), uint16_t(size), alpha.data()}; }
};
struct Shape {
  std::vector<sdk::Vertex3D> vertices;
  std::vector<uint32_t> indices;
  // A tube around y with rows of `sides` squares; radius(height) for heights from 0 to 1.
  template<class Radius, class Height> Shape(uint32_t sides, uint32_t rows, Radius &&radius, Height &&height) {
    for(uint32_t row = 0; row <= rows; ++row)
      for(uint32_t side = 0; side <= sides; ++side) {
        const float up = float(row) / float(rows), turn = float(side) / float(sides) * 6.2831853f;
        vertices.push_back({{std::cos(turn) * radius(up), height(up), std::sin(turn) * radius(up)}, {0, 1, 0}, float(side), (1 - up) * float(rows > 1 ? 4 : 1)});
      }
    for(uint32_t row = 0; row < rows; ++row)
      for(uint32_t side = 0; side < sides; ++side) {
        const uint32_t a = row * (sides + 1) + side, b = a + sides + 1;
        for(const uint32_t corner : {a, b, a + 1, a + 1, b, b + 1}) indices.push_back(corner);
      }
  }
};

// Each kind of picture and mesh as an effect would use it, at its most expensive place.
struct Pictures {
  static float ring_cover(float x, float y) { return 1 - std::fabs(std::sqrt(x * x + y * y) - .8f) * 6; }
  Art ring{128, ring_cover};
  Art circle{128, [](float x, float y) {
    const float away = std::sqrt(x * x + y * y), turn = std::atan2(y, x);
    return std::max({1 - std::fabs(away - .92f) * 20, 1 - std::fabs(away - .7f) * 24, away < .7f ? 1 - std::fabs(std::sin(turn * 3)) * 8 * away : 0.0f});
  }};
  Art soft{64, [](float x, float y) { return 1 - (x * x + y * y); }};
  Art star{128, [](float x, float y) {
    const float away = std::sqrt(x * x + y * y);
    return (1.3f - away * (1.6f + .8f * std::sin(std::atan2(y, x) * 7))) * std::max(1 - away, 0.0f) * 2;
  }};
  // Brightest at its lower edge.
  Art band_art{16, [](float, float y) { return .15f + .8f * (y * .5f + .5f); }};
  // An open shaft: bright at the bottom and in the middle.
  Art beam{64, [](float x, float y) { return (1 - x * x) * (1 - x * x) * (y * .5f + .5f) * .8f; }};
  Art web{32, [](float x, float y) { return std::max(.18f, 1 - std::min(std::fabs(x), std::fabs(y)) * 9); }};
  Shape band{5, 1, [](float up) { return .45f + up * .06f; }, [](float up) { return up * .35f; }};
  Shape ball{16, 8, [](float up) { return std::sin(up * 3.14159265f) * 1.2f; }, [](float up) { return -std::cos(up * 3.14159265f) * 1.2f; }};
  int show;
  float eye_z = 1;
  uint32_t now = 0;
  std::vector<sdk::ParticleImage3DValue> images;
  std::vector<sdk::ParticleMesh3DValue> meshes;
  std::vector<sdk::Particle3DValue> dots;
  sdk::ParticleEffect3D sparks;

  Pictures(const Options &, int show) : show(show) {
    images.reserve(64);
    meshes.reserve(4);
    if(show != LaunchPad) return;
    sdk::ParticleRecipe3D recipe;
    auto &layer = recipe.layers[0];
    layer.shape = sdk::ParticleShape3D::Spark;
    layer.spawn = sdk::ParticleSpawn3D::Ring;
    layer.radius = .4f;
    layer.outward = true;
    layer.spread = 35;
    layer.burst = 24;
    layer.burst_every_ms = 1000;
    layer.life_ms = {350, 700};
    layer.speed = {1.5f, 3};
    layer.size = {.012f, .02f};
    layer.lift = -4;
    layer.glow = layer.end_glow = 1;
    layer.streak_ms = 30;
    if(!sparks.prepare(recipe)) stop("invalid effect");
    dots.resize(sparks.capacity());
    sparks.start(0, {});
  }
  sdk::ParticleLimits3D room() const {
    sdk::ParticleLimits3D limits;
    limits.particles = uint16_t(dots.size());
    limits.images = 64;
    limits.meshes = 4;
    limits.mesh_triangles = 512;
    return limits;
  }
  void look(Scene &scene, float distance) {
    eye_z = .45f;
    if(distance != near_distance) {
      eye_z = distance;
      scene.look({0, 1.6f, distance}, {0, .7f, 0});
      return;
    }
    // The eye is 1.5 m above the ground.
    switch(show) {
      case Shockwave: scene.look({0, 1.5f, 1.8f}, {0, .3f, 0}); break;
      case Circle: scene.look({0, 1.5f, .5f}, {0, 0, -.5f}); break;
      case Column: scene.look({0, 1.5f, eye_z}, {0, 1.2f, -1}); break;
      case Shield: scene.look({0, 1, 0}, {0, .8f, -1}); break;
      case Flash: case Puffs: case Streaks: scene.look({0, 1.5f, 0}, {0, 1.5f, -1}); break;
      // In the middle of the launch pad.
      default: eye_z = .1f; scene.look({0, 1.5f, .1f}, {0, .8f, -.9f}); break;
    }
  }
  void step() {
    now += step_ms;
    if(show == LaunchPad) sparks.update(now);
  }
  sdk::ParticleImage3DValue &image(const Art &art, sdk::Vec3D position, float half_size, sdk::Color3D color, float opacity, sdk::ParticleFacing3D facing) {
    sdk::ParticleImage3DValue value;
    value.picture = art.view();
    value.position = position;
    value.half_width = value.half_height = half_size;
    value.color = color;
    value.opacity = uint8_t(std::clamp(opacity, 0.0f, 1.0f) * 255);
    value.glow = 200;
    value.facing = facing;
    images.push_back(value);
    return images.back();
  }
  void flat_rings() {
    for(int i = 0; i < 4; ++i) {
      const float t = float((now + uint32_t(i) * 333) % 1332) / 1332;
      image(ring, {0, .02f + t, 0}, .45f + t * .5f, {120, 200, 255}, std::min(t * 6, 1 - t), sdk::ParticleFacing3D::Flat).turn = float(i) * 40;
    }
  }
  // They rise and grow in a third of a second, slow, fast and slow, the second one a frame behind.
  void rising_bands() {
    for(int i = 0; i < 2; ++i) {
      const float t = float((now + 333 - uint32_t(i) * 33) % 333) / 333, eased = t * t * (3 - 2 * t), size = 1 + eased * (i ? .8f : 2.7f);
      sdk::ParticleMesh3DValue mesh;
      mesh.vertices = band.vertices.data();
      mesh.vertex_count = band.vertices.size();
      mesh.indices = band.indices.data();
      mesh.index_count = band.indices.size();
      mesh.picture = band_art.view();
      mesh.pose.m = {size, 0, 0, 0, 0, size, 0, .02f + eased * 1.3f, 0, 0, size, 0};
      mesh.color = {120, 200, 255};
      mesh.opacity = uint8_t((1 - t * .6f) * 255);
      mesh.glow = 200;
      meshes.push_back(mesh);
    }
  }
  // Turned to the eye like a LightBeam3D, and never drawn smaller. Inside the launch pad it stands in front.
  void shaft() {
    auto &value = image(beam, {0, 1.1f, std::min(0.0f, eye_z - .4f)}, .6f, {90, 170, 255}, .5f, sdk::ParticleFacing3D::Flat);
    value.axis = {0, 0, 1};
    value.half_height = 1.1f;
  }
  sdk::ParticleList3D write() {
    images.clear();
    meshes.clear();
    sdk::ParticleList3D list;
    const float seconds = float(now) * .001f;
    switch(show) {
      case Rings: flat_rings(); break;
      case Bands: rising_bands(); break;
      case Column: shaft(); break;
      case LaunchPad:
        rising_bands();
        shaft();
        image(soft, {0, .03f, 0}, .9f, {70, 150, 255}, .6f, sdk::ParticleFacing3D::Flat);
        list.particles = dots.data();
        list.particle_count = sparks.write(dots.data(), dots.size());
        break;
      case Shockwave: {
        const float t = float(now % 600) / 600;
        image(ring, {0, .05f, 0}, .3f + 3.7f * (1 - (1 - t) * (1 - t)), {255, 220, 170}, 1 - t * .7f, sdk::ParticleFacing3D::Flat);
        break;
      }
      case Circle:
        image(circle, {0, .02f, 0}, 1.2f, {190, 120, 255}, .9f, sdk::ParticleFacing3D::Flat).turn = seconds * 40;
        image(circle, {0, .04f, 0}, .8f, {255, 160, 220}, .7f, sdk::ParticleFacing3D::Flat).turn = seconds * -70;
        break;
      case Flash:
        image(star, {0, 1.5f, -.5f}, .4f, {255, 230, 160}, 1, sdk::ParticleFacing3D::Camera).turn = float(now / 60 * 77 % 360);
        image(soft, {0, 1.5f, -.52f}, .45f, {255, 190, 90}, .8f, sdk::ParticleFacing3D::Camera);
        break;
      case Puffs:
        for(int i = 0; i < 24; ++i) {
          const float t = std::fmod(seconds * .5f + float(i) / 24, 1.0f), turn = float(i) * 2.4f;
          auto &value = image(soft, {std::cos(turn) * .25f, .9f + t * 1.2f, -.9f + std::sin(turn) * .25f}, .12f + t * .3f, {150, 150, 155}, .6f * (1 - t),
                              sdk::ParticleFacing3D::Camera);
          value.glow = 0;
          value.turn = turn * 57 + t * 90;
        }
        break;
      case Streaks:
        for(int i = 0; i < 40; ++i) {
          const float t = std::fmod(seconds * 2 + float(i) / 40, 1.0f), turn = float(i) * 2.4f, out = .1f + t * .9f;
          auto &value = image(soft, {std::cos(turn) * out, 1.5f + std::sin(turn) * out, -.8f}, .015f, {255, 220, 140}, 1 - t, sdk::ParticleFacing3D::Stretch);
          value.axis = {std::cos(turn) * .25f, std::sin(turn) * .25f, 0};
        }
        break;
      default: {
        sdk::ParticleMesh3DValue mesh;
        mesh.vertices = ball.vertices.data();
        mesh.vertex_count = ball.vertices.size();
        mesh.indices = ball.indices.data();
        mesh.index_count = ball.indices.size();
        mesh.picture = web.view();
        mesh.pose.m[7] = 1;
        mesh.color = {110, 210, 255};
        mesh.opacity = 180;
        mesh.glow = 220;
        mesh.scroll_v = seconds * .3f;
        meshes.push_back(mesh);
        break;
      }
    }
    list.images = images.data();
    list.image_count = images.size();
    list.meshes = meshes.data();
    list.mesh_count = meshes.size();
    return list;
  }
};

template<class Source> void make_room(Scene &scene, const Source &effects, const Options &options) {
  auto room = effects.room();
  room.pixels = options.limit;
  scene.check(scene.renderer->prepare_particles(room, scene.error));
}
template<class Source> void measure(Scene &scene, const Options &options, int preset, float distance) {
  Source effects(options, preset);
  make_room(scene, effects, options);
  effects.look(scene, distance);
  Times update, write, without, with, added;
  double cpu[2] = {};
  uint64_t particles = 0, images = 0, pixels = 0, shrunk = 0;
  uint32_t most_pixels = 0, hash = 2166136261u;
  for(int frame = -8; frame < options.frames; ++frame) {
    for(int i = 0; i < steps_per_frame; ++i) {
      const auto start = Clock::now();
      effects.step();
      if(frame >= 0) update.push_back(since(start));
    }
    auto start = Clock::now();
    const sdk::ParticleList3D list = effects.write();
    if(frame >= 0) write.push_back(since(start));
    float wall[2];
    for(const int side : {0, 1}) {
      const double cpu_start = cpu_us();
      start = Clock::now();
      scene.draw(side ? list : sdk::ParticleList3D{});
      wall[side] = since(start);
      if(frame >= 0) cpu[side] += cpu_us() - cpu_start;
    }
    if(frame < 0) continue;
    without.push_back(wall[0]);
    with.push_back(wall[1]);
    added.push_back(wall[1] - wall[0]);
    const auto stats = scene.renderer->stats();
    particles += stats.particles;
    images += stats.particle_images;
    pixels += stats.particle_pixels;
    shrunk += stats.shrunk_particles;
    most_pixels = std::max(most_pixels, stats.particle_pixels);
    for(const uint16_t pixel : scene.pixels) hash = (hash ^ pixel) * 16777619u;
  }
  const auto frames = uint64_t(options.frames);
  const float worst = *std::max_element(added.begin(), added.end());
  std::printf("%-10s %-4s %4.1f m  update %6.1f  write %6.1f  without %7.0f  with %7.0f  added %6.0f (worst %6.0f)  cpu %+6.0f  particles %3u  images %2u  pixels %6u (most %6u)  "
              "shrunk %3u  checksum %08x\n",
              names[preset], distance == near_distance ? "near" : "far", double(distance), double(median(update)), double(median(write)), double(median(without)), double(median(with)), double(median(added)),
              double(worst), (cpu[1] - cpu[0]) / double(frames), unsigned(particles / frames), unsigned(images / frames), unsigned(pixels / frames), unsigned(most_pixels), unsigned(shrunk / frames),
              unsigned(hash));
  std::fflush(stdout);
}

template<class Source> void draw_moment(Scene &scene, const Options &options, int preset, float distance, int steps) {
  Source effects(options, preset);
  make_room(scene, effects, options);
  effects.look(scene, distance);
  for(int i = 0; i < steps; ++i) effects.step();
  scene.draw(effects.write());
}
float place_of(int preset, float distance) { return preset >= preset_count && distance == far_distance ? far_pictures : distance; }

void draw_sheet(Scene &scene, const Options &options, const std::vector<int> &presets, const std::vector<float> &distances) {
  const int width = scene.width, height = scene.height, columns = int(presets.size());
  std::vector<uint8_t> image(size_t(width * columns) * size_t(height) * distances.size() * 3);
  for(size_t row = 0; row < distances.size(); ++row)
    for(int column = 0; column < columns; ++column) {
      const int preset = presets[size_t(column)];
      const float distance = place_of(preset, distances[row]);
      if(preset < preset_count) draw_moment<Effects>(scene, options, preset, distance, preset == 4 ? 28 : 50);
      else draw_moment<Pictures>(scene, options, preset, distance, 145);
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
      options.first = options.last = 0;
      if(!std::strcmp(value, "all")) options.last = name_count;
      else if(!std::strcmp(value, "presets")) options.last = preset_count;
      else if(!std::strcmp(value, "pictures")) {
        options.first = preset_count;
        options.last = name_count;
      }
      for(int preset = 0; preset < name_count; ++preset)
        if(!std::strcmp(value, names[preset])) {
          options.first = preset;
          options.last = preset + 1;
        }
      if(!options.last) stop("unknown preset");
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
  for(int preset = options.first; preset < options.last; ++preset) presets.push_back(preset);
  const std::vector<float> distances = options.distance > 0 ? std::vector<float>{options.distance} : std::vector<float>{near_distance, far_distance};
  Scene scene;
  if(options.sheet) {
    draw_sheet(scene, options, presets, distances);
    return 0;
  }
  std::printf("%dx%d, %d frames a row, amount %.2f, %d emitter(s), limit %u pixels (0 is one picture)\n", scene.width, scene.height, options.frames,
              double(options.amount), options.emitters, unsigned(options.limit));
  for(const float distance : distances)
    for(const int preset : presets) {
      if(preset < preset_count) measure<Effects>(scene, options, preset, distance);
      else measure<Pictures>(scene, options, preset, place_of(preset, distance));
    }
}
