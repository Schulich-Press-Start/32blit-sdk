// Prices a screen full of sky through the whole renderer, in empty scenes, with the lanes of this build.
//   blit_sky_bench [frames] [row]     one row, by its number from 0, for instruction counters
// The camera turns a little on every frame, so nothing is left over from the one before. `none` is a frame of
// the clear colour; subtract it. Checksums must be equal for any number of lanes.
#include "day_cycle_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace {
using namespace sdk;
using Clock = std::chrono::steady_clock;

void require(bool result, Error3D error) {
  if(result) return;
  std::fprintf(stderr, "sky_bench: %s\n", error_text(error));
  std::exit(1);
}

// Soft bands and blobs in many colours, as a painted sky has.
std::vector<uint16_t> panorama(int width, int height) {
  std::vector<uint16_t> pixels(size_t(width) * size_t(height));
  for(int y = 0; y < height; ++y)
    for(int x = 0; x < width; ++x) {
      const int blob = ((x * 5 & 1023) - 512) * ((x * 5 & 1023) - 512) / 4096 + ((y * 9 & 511) - 256) * ((y * 9 & 511) - 256) / 1024;
      const int red = std::clamp(31 - blob / 4, 0, 31), green = std::clamp(y * 63 / height, 0, 63), blue = (x ^ y) >> 4 & 31;
      pixels[size_t(y) * size_t(width) + size_t(x)] = uint16_t(red | green << 5 | blue << 11);
    }
  return pixels;
}

double median(std::vector<double> &times) {
  std::nth_element(times.begin(), times.begin() + ptrdiff_t(times.size() / 2), times.end());
  return times[times.size() / 2];
}
}

int main(int argc, char **argv) {
  const int frames = argc > 1 ? std::max(std::atoi(argv[1]), 1) : 300;
  const int only = argc > 2 ? std::atoi(argv[2]) : -1;
  const int width = Renderer3D::render_width(), height = Renderer3D::render_height();
  Error3D error;
  Config3D config;
  config.max_meshes = config.max_instances = config.max_textures = 4;
  config.resource_budget_bytes = 4 * 1024 * 1024;
  const auto renderer = Renderer3D::create(config, error);
  require(bool(renderer), error);
  require(renderer->prepare_environment(error), error);
  std::vector<uint16_t> storage(size_t(width) * size_t(height));
  blit::Surface screen(reinterpret_cast<uint8_t *>(storage.data()), blit::PixelFormat::RGB565, blit::Size(width, height));

  constexpr int picture_width = 1024, picture_height = 512;
  const auto pixels = panorama(picture_width, picture_height);
  Sky3DValue painted = day_state3d(12, 0).sky;
  const Texture3DView view{pixels.data(), picture_width, picture_height};
  require(bool(renderer->create_sky_picture(view, painted, error)), error);
  Sky3DValue soft = painted;
  soft.picture_smooth = true;
  Sky3DValue covered = painted;
  covered.clouds = .5f;
  const auto computed = [](float clouds, bool tinted) {
    DayState3D day = day_state3d(12, 0);
    if(tinted) tint_sky3d(day, {{0, 150, 140}, {255, 170, 90}, {255, 140, 60}, {255, 255, 255}, {40, 60, 70}});
    set_clouds3d(day, clouds);
    return day.sky;
  };
  Sky3DValue cartoon = computed(.5f, true);
  cartoon.cloud_softness = 0;
  const struct { const char *name; Sky3DValue sky; } rows[] = {
    {"none", {}}, {"computed", computed(0, false)}, {"computed, clouds", computed(.5f, false)}, {"tinted, clouds", computed(.5f, true)},
    {"cartoon clouds", cartoon},
    {"picture", painted}, {"picture, smooth", soft},
    {"picture, clouds", covered}};
  std::printf("%dx%d, %d lane(s), %d frames, median us\n", width, height, BLIT3D_RENDER_THREADS, frames);
  int number = 0;
  for(const float pitch : {20.0f, 80.0f})
    for(const auto &row : rows) {
      if(const int at = number++; only >= 0 && at != only) continue;
      Environment3DValue around;
      around.sky = row.sky;
      require(renderer->set_environment(around, error), error);
      std::vector<double> times;
      uint32_t hash = 2166136261u;
      for(int i = 0; i < frames; ++i) {
        constexpr float radians = 3.14159265f / 180.0f;
        const float yaw = float(i % 50) * 0.7f * radians, up = pitch * radians;
        Camera3DValue camera;
        camera.position = {0, 2, 0};
        camera.target = {-std::sin(yaw) * std::cos(up), 2 + std::sin(up), -std::cos(yaw) * std::cos(up)};
        const auto begin = Clock::now();
        require(renderer->set_camera(camera, error) && renderer->render(screen, error), error);
        times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - begin).count());
        if(i < 50) for(const uint16_t pixel : storage) hash = (hash ^ pixel) * 16777619u;
      }
      std::printf("looking up %2.0f  %-18s %8.1f us  checksum %08x\n", double(pitch), row.name, median(times), unsigned(hash));
      std::fflush(stdout);
    }

  if(only >= 0) return 0;

  // What shiny metal with the look Sky pays when the sky has changed enough.
  const auto metal = renderer->create_reflection(painted, error);
  require(bool(metal), error);
  for(const bool jumps : {true, false}) {
    std::vector<double> times;
    for(int i = 0; i < 200; ++i) {
      painted.picture_turn = jumps ? float(i % 20) * .05f : float(i) * .0045f;
      const auto begin = Clock::now();
      require(renderer->update_reflection(metal, painted, error), error);
      times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - begin).count());
    }
    const double slowest = *std::max_element(times.begin() + 1, times.end());
    std::printf("metal, %-13s %8.1f us  slowest %8.1f us\n", jumps ? "sky jumps" : "sky turns", median(times), slowest);
  }
}
