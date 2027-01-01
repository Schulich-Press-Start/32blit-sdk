// What shiny metal costs: the same mesh with its normal material and with reflections, small and large
// on the screen. Every row draws the same triangles and pixels; only the material differs.
//   blit_reflection_bench [frames] [passes]
// Prints the median microseconds of a whole render() for each pass, so drift between passes is visible.
// "pixels" counts what the object covers; the empty background is part of every row.
#include "graphics/surface.hpp"
#include "reflection_shapes.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace {
using reflection_shapes::Shape;

[[noreturn]] void stop(const char *what, sdk::Error3D error) {
  std::fprintf(stderr, "%s: %s\n", what, sdk::error_text(error));
  std::exit(EXIT_FAILURE);
}

struct Material {
  const char *name;
  bool textured;
  float strength;
  sdk::LightingMode3D lighting;
};
constexpr Material materials[] = {
  {"colour, smooth light", false, 0, sdk::LightingMode3D::Gouraud},
  {"texture, smooth light", true, 0, sdk::LightingMode3D::Gouraud},
  {"gold, full", false, 1, sdk::LightingMode3D::Gouraud},
  {"gold over colour, half", false, 0.5f, sdk::LightingMode3D::Gouraud},
  {"gold over texture, half", true, 0.5f, sdk::LightingMode3D::Gouraud},
  {"texture, unlit", true, 0, sdk::LightingMode3D::Unlit},
  {"gold, full, unlit", false, 1, sdk::LightingMode3D::Unlit},
};

struct Bench {
  sdk::Error3D error{};
  std::unique_ptr<sdk::Renderer3D> renderer;
  std::vector<uint16_t> storage = std::vector<uint16_t>(size_t(sdk::Renderer3D::render_width()) * sdk::Renderer3D::render_height());
  blit::Surface surface{reinterpret_cast<uint8_t *>(storage.data()), blit::PixelFormat::RGB565,
                        blit::Size(sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height())};
  sdk::Texture3D texture, gold;

  Bench() {
    sdk::Config3D config;
    config.resource_budget_bytes = 2 * 1024 * 1024;
    renderer = sdk::Renderer3D::create(config, error);
    if(!renderer) stop("renderer", error);
    std::vector<uint16_t> checker(64 * 64);
    for(unsigned i = 0; i < checker.size(); ++i) checker[i] = (i / 8 + i / 512) & 1 ? 0xbdf7 : 0x632c;
    texture = renderer->create_texture({checker.data(), 64, 64}, error);
    if(!texture) stop("texture", error);
    gold = renderer->create_reflection(sdk::ReflectionLook3D::Gold, error);
    if(!gold) stop("reflection", error);
    if(!renderer->set_directional_light({-0.4f, -1, -0.5f}, {255, 250, 235}, 0.6f, error)) stop("light", error);
  }
  void run(const char *name, const Shape &shape, float distance, int frames, int passes) {
    const auto mesh = renderer->create_mesh(shape.view(), error);
    if(!mesh) stop("mesh", error);
    const auto instance = renderer->create_instance(mesh, {}, error);
    if(!instance) stop("instance", error);
    std::printf("\n%s: %u triangles, %.1f m away\n", name, unsigned(shape.indices.size() / 3), double(distance));
    for(const auto &material : materials) {
      sdk::MeshRenderOptions3D options;
      options.double_sided = false;
      options.lighting = material.lighting;
      if(material.strength > 0) options.reflection = {gold, material.strength, {}};
      if(!renderer->set_material(instance, material.textured ? texture : sdk::Texture3D{}, {230, 220, 200}, error) ||
         !renderer->set_render_options(instance, options, error)) stop("material", error);
      std::printf("  %-26s", material.name);
      for(int pass = 0; pass < passes; ++pass) std::printf(" %9.1f", time(distance, frames));
      uint64_t checksum = 14695981039346656037u;
      size_t pixels = 0;
      for(const auto pixel : storage) {
        checksum = (checksum ^ pixel) * 1099511628211u;
        pixels += pixel != storage[0];
      }
      std::printf(" us  %6u pixels  checksum %016llx\n", unsigned(pixels), static_cast<unsigned long long>(checksum));
    }
    if(!renderer->destroy(instance, error) || !renderer->destroy(mesh, error)) stop("clean up", error);
  }

private:
  // The camera circles the object, so every frame projects, lights and mirrors anew.
  double time(float distance, int frames) {
    using Clock = std::chrono::steady_clock;
    std::vector<double> times;
    for(int i = -4; i < frames; ++i) {
      if(!renderer->set_camera(reflection_shapes::orbit(float(i) * 360.0f / float(frames), 18, distance), error)) stop("camera", error);
      const auto begin = Clock::now();
      if(!renderer->render(surface, error)) stop("render", error);
      if(i >= 0) times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - begin).count());
    }
    std::nth_element(times.begin(), times.begin() + long(times.size() / 2), times.end());
    return times[times.size() / 2];
  }
};
}

int main(int count, char **arguments) {
  const int frames = count > 1 ? std::max(1, std::atoi(arguments[1])) : 120;
  const int passes = count > 2 ? std::max(1, std::atoi(arguments[2])) : 3;
  std::printf("%dx%d, %d frames, %d passes\n", sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height(), frames, passes);
  Bench bench;
  const Shape smooth = reflection_shapes::ball(24, 16), coarse = reflection_shapes::ball(8, 6), sword = reflection_shapes::sword();
  bench.run("Smooth ball, small on the screen", smooth, 11, frames, passes);
  bench.run("Smooth ball, large on the screen", smooth, 2.35f, frames, passes);
  bench.run("Coarse ball, large on the screen", coarse, 2.35f, frames, passes);
  bench.run("Sword, held close", sword, 2.2f, frames, passes);
}
