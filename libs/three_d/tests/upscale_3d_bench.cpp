// Times upscale3d() from 320x240 to 640x480 on one core. Usage: blit_upscale_3d_bench [picture.ppm]
// The picture must be a 320x240 binary PPM, such as scene_3d_capture writes; without one a generated
// picture with dithered gradients, texture noise and diagonal edges is used.
#include "../upscale_3d.hpp"
#include "../detail/upscale_kernels.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
  constexpr int width = 320, height = 240;

  void generate(std::vector<uint16_t> &picture) {
    for(int y = 0; y < height; ++y)
      for(int x = 0; x < width; ++x) {
        const int dither = (x * 5 + y * 3) & 7;
        unsigned r = unsigned(x * 2 + dither) / 24, g = unsigned(y * 4 + dither) / 24, b = 9;
        // Diagonal shapes, then a band of noisy texture.
        if((x + y * 2) / 60 % 3 == 0) { r = 28; g = 44; b = 6; }
        if(y > 170 && y < 215) { r = unsigned(x * 7 ^ y * 13) % 24; g = r * 2; }
        picture[size_t(y) * width + size_t(x)] = uint16_t(r | g << 5 | b << 11);
      }
  }

  bool read_picture(const char *path, std::vector<uint16_t> &picture) {
    std::FILE *file = std::fopen(path, "rb");
    int w = 0, h = 0, top = 0;
    bool ok = file && std::fscanf(file, "P6 %d %d %d", &w, &h, &top) == 3 && w == width && h == height && top == 255 &&
              std::fgetc(file) != EOF;
    for(size_t i = 0; ok && i < picture.size(); ++i) {
      unsigned char rgb[3];
      ok = std::fread(rgb, 1, 3, file) == 3;
      if(ok) picture[i] = uint16_t(rgb[0] >> 3 | rgb[1] >> 2 << 5 | rgb[2] >> 3 << 11);
    }
    if(file) std::fclose(file);
    return ok;
  }

  double microseconds() {
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }

  void measure(const char *name, const std::vector<uint16_t> &source, std::vector<uint16_t> &target, int frames,
               void (*kernel)(const uint16_t *, size_t, int, int, uint16_t *, size_t) noexcept) {
    std::vector<double> samples(static_cast<size_t>(frames));
    for(auto &sample : samples) {
      const double begin = microseconds();
      kernel(source.data(), width, width, height, target.data(), width * 2);
      sample = microseconds() - begin;
    }
    std::sort(samples.begin(), samples.end());
    uint32_t checksum = 2166136261u;
    for(const uint16_t pixel : target) checksum = (checksum ^ pixel) * 16777619u;
    std::printf("%-15s p50_us=%.1f p95_us=%.1f checksum=%08x\n", name, samples[samples.size() / 2],
                samples[samples.size() * 95 / 100], unsigned(checksum));
  }
}

int main(int argc, char **argv) {
  std::vector<uint16_t> source(size_t(width) * height), target(source.size() * 4);
  if(argc > 2 || (argc == 2 && !read_picture(argv[1], source))) {
    std::fprintf(stderr, "usage: blit_upscale_3d_bench [320x240 binary PPM]\n");
    return 1;
  }
  if(argc == 1) generate(source);
  // Scalar and vector checksums of a filter must agree.
  constexpr int frames = 300;
  namespace kernels = sdk::upscale_detail;
  std::printf("320x240 to 640x480 RGB565, %d frames, simd=%s\n", frames, kernels::has_simd ? "neon" : "none");
  measure("nearest", source, target, frames, kernels::nearest<true>);
  measure("nearest scalar", source, target, frames, kernels::nearest<false>);
  measure("edges", source, target, frames, kernels::edges<true>);
  measure("edges scalar", source, target, frames, kernels::edges<false>);
}
