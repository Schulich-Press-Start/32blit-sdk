// The 2x enlargement behind upscale3d(): exact doubling, what Edges may and may not change, and the
// NEON kernels against the scalar ones. Built on its own, it also runs under qemu-arm.
#include "../upscale_3d.hpp"
#include "../detail/upscale_kernels.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(value) do { if(!(value)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #value); std::exit(1); } } while(false)

namespace {
  constexpr uint16_t guard = 0xA5C3;

  uint16_t rgb(unsigned r, unsigned g, unsigned b) { return uint16_t(r | g << 5 | b << 11); }
  unsigned red(uint16_t pixel) { return pixel & 31; }

  struct Random {
    uint32_t state = 0x32b117;
    uint32_t next() {
      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      return state;
    }
  };

  // A picture inside a larger buffer whose other pixels differ, so a read outside it changes the result.
  struct Picture {
    int width, height;
    size_t stride;
    std::vector<uint16_t> pixels;
    Picture(int w, int h, size_t padding, uint16_t outside)
      : width(w), height(h), stride(size_t(w) + padding), pixels(stride * size_t(h + 2), outside) {}
    uint16_t *data() { return pixels.data() + stride + (stride - size_t(width)) / 2; }
    uint16_t &at(int x, int y) { return data()[size_t(y) * stride + size_t(x)]; }
  };

  // The enlarged picture with guard pixels around it.
  struct Output {
    int width, height;
    size_t stride;
    std::vector<uint16_t> pixels;
    explicit Output(const Picture &source)
      : width(source.width * 2), height(source.height * 2), stride(size_t(width) + 6), pixels(stride * size_t(height + 2), guard) {}
    uint16_t *data() { return pixels.data() + stride + 3; }
    uint16_t at(int x, int y) { return data()[size_t(y) * stride + size_t(x)]; }
    void check_guards() {
      for(int y = -1; y <= height; ++y)
        for(int x = -3; x < width + 3; ++x)
          if(y < 0 || y >= height || x < 0 || x >= width) CHECK(data()[ptrdiff_t(stride) * y + x] == guard);
    }
  };

  Output enlarge(Picture &source, sdk::UpscaleFilter3D filter) {
    Output output(source);
    sdk::upscale3d(source.data(), source.stride, source.width, source.height, output.data(), output.stride, filter);
    output.check_guards();
    return output;
  }

  void check_doubled(Picture &source, Output &output) {
    for(int y = 0; y < output.height; ++y)
      for(int x = 0; x < output.width; ++x) CHECK(output.at(x, y) == source.at(x / 2, y / 2));
  }

  void nearest_doubles_every_pixel() {
    Random random;
    for(const int width : {1, 2, 15, 16, 17, 31, 33, 320, 321}) {
      Picture picture(width, 5, 7, 0);
      for(auto &pixel : picture.pixels) pixel = uint16_t(random.next());
      auto output = enlarge(picture, sdk::UpscaleFilter3D::Nearest);
      check_doubled(picture, output);
    }
  }

  // Dark below and left of a diagonal, bright above and right of it.
  void edges_soften_the_steps_of_a_diagonal() {
    const uint16_t dark = rgb(2, 4, 2), bright = rgb(30, 60, 30);
    Picture picture(40, 40, 0, 0);
    for(int y = 0; y < 40; ++y)
      for(int x = 0; x < 40; ++x) picture.at(x, y) = x > y ? bright : dark;
    auto output = enlarge(picture, sdk::UpscaleFilter3D::Edges);
    for(int y = 0; y < 80; ++y)
      for(int x = 0; x < 80; ++x) {
        const int sx = x / 2, sy = y / 2;
        // The dark steps' upper right quarters and the bright steps' lower left ones, off the picture's border.
        const bool dark_corner = sx == sy && x % 2 == 1 && y % 2 == 0 && sy > 0 && sx < 39;
        const bool bright_corner = sx == sy + 1 && x % 2 == 0 && y % 2 == 1;
        if(dark_corner || bright_corner) CHECK(red(output.at(x, y)) == 16);
        else CHECK(output.at(x, y) == picture.at(sx, sy));
      }
  }

  void edges_keep_detail_gradients_and_straight_edges_exact() {
    static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    Picture dithered(64, 32, 0, 0), checker(64, 32, 0, 0), dots(64, 32, 0, 0), lines(64, 32, 0, 0), step(64, 32, 0, 0);
    for(int y = 0; y < 32; ++y)
      for(int x = 0; x < 64; ++x) {
        // A slow ramp in sixteenths of a step, rounded with an ordered dither as the renderer does.
        const int level = (x * 6 + y * 3 + bayer[y & 3][x & 3]) / 16;
        dithered.at(x, y) = rgb(unsigned(level) & 31, unsigned(level * 2 + (bayer[y & 3][x & 3] > 7)) & 63, 31u - (unsigned(level) & 31));
        checker.at(x, y) = (x ^ y) & 1 ? 0xFFFF : 0;
        dots.at(x, y) = x % 4 == 1 && y % 4 == 2 ? 0xFFFF : 0;
        lines.at(x, y) = x % 5 == 0 || y % 7 == 3 ? 0xFFFF : 0;
        step.at(x, y) = x < 31 ? 0 : 0xFFFF;
      }
    for(Picture *picture : {&dithered, &dots, &step}) {
      auto output = enlarge(*picture, sdk::UpscaleFilter3D::Edges);
      check_doubled(*picture, output);
    }
    // A corner pixel of the picture repeats past the border, where it can look like a step: check the inside.
    auto checks = enlarge(checker, sdk::UpscaleFilter3D::Edges);
    for(int y = 8; y < 56; ++y)
      for(int x = 8; x < 120; ++x) CHECK(checks.at(x, y) == checker.at(x / 2, y / 2));
    // The lines themselves stay whole; only the inner corners where they cross may be filled.
    auto output = enlarge(lines, sdk::UpscaleFilter3D::Edges);
    for(int y = 0; y < 64; ++y)
      for(int x = 0; x < 128; ++x)
        if(lines.at(x / 2, y / 2)) CHECK(output.at(x, y) == 0xFFFF);
  }

  void edges_ignore_everything_outside_the_picture() {
    Random random;
    for(const int width : {1, 2, 7, 16, 19, 33}) {
      Picture black(width, 9, 5, 0), white(width, 9, 5, 0xFFFF);
      for(int y = 0; y < 9; ++y)
        for(int x = 0; x < width; ++x) black.at(x, y) = white.at(x, y) = random.next() & 1 ? rgb(28, 50, 9) : rgb(3, 9, 20);
      auto a = enlarge(black, sdk::UpscaleFilter3D::Edges), b = enlarge(white, sdk::UpscaleFilter3D::Edges);
      CHECK(a.pixels == b.pixels);
    }
  }

  // The selected kernels against the scalar ones, over noise and over blocky shapes that have many edges.
  // Without NEON both are the scalar code.
  void simd_matches_scalar() {
    Random random;
    for(int width = 1; width <= 67; ++width)
      for(int kind = 0; kind < 4; ++kind) {
        Picture picture(width, 9, 3, uint16_t(random.next()));
        uint16_t colors[3];
        for(auto &color : colors) color = uint16_t(random.next());
        for(int y = 0; y < 9; ++y)
          for(int x = 0; x < width; ++x)
            picture.at(x, y) = kind == 0 ? uint16_t(random.next())
                             : kind == 1 ? colors[random.next() % 3]
                             : kind == 2 ? colors[(x * 2 + y * 3) / 7 % 3]
                                         // Near the threshold: small steps around one colour.
                                         : rgb(10 + random.next() % 6, 20 + random.next() % 12, 10 + random.next() % 6);
        Output scalar(picture);
        sdk::upscale_detail::edges<false>(picture.data(), picture.stride, width, 9, scalar.data(), scalar.stride);
        CHECK(enlarge(picture, sdk::UpscaleFilter3D::Edges).pixels == scalar.pixels);
        sdk::upscale_detail::nearest<false>(picture.data(), picture.stride, width, 9, scalar.data(), scalar.stride);
        CHECK(enlarge(picture, sdk::UpscaleFilter3D::Nearest).pixels == scalar.pixels);
      }
  }

  // Wider pictures are handled in strips, which must not show.
  void strips_join_without_a_seam() {
    Random random;
    constexpr int width = sdk::upscale_detail::strip_width + 40, overlap = 32;
    Picture wide(width, 6, 0, 0), right(width - sdk::upscale_detail::strip_width + overlap, 6, 0, 0);
    for(int y = 0; y < 6; ++y)
      for(int x = 0; x < width; ++x) {
        wide.at(x, y) = random.next() & 1 ? 0xFFFF : rgb(4, 9, 3);
        const int inner = x - (sdk::upscale_detail::strip_width - overlap);
        if(inner >= 0) right.at(inner, y) = wide.at(x, y);
      }
    auto whole = enlarge(wide, sdk::UpscaleFilter3D::Edges), part = enlarge(right, sdk::UpscaleFilter3D::Edges);
    for(int y = 0; y < 12; ++y)
      for(int x = 2; x < part.width; ++x) CHECK(part.at(x, y) == whole.at(x + whole.width - part.width, y));
  }
}

int main() {
  nearest_doubles_every_pixel();
  edges_soften_the_steps_of_a_diagonal();
  edges_keep_detail_gradients_and_straight_edges_exact();
  edges_ignore_everything_outside_the_picture();
  simd_matches_scalar();
  strips_join_without_a_seam();
  std::printf("upscale3d: %s kernels passed\n", sdk::upscale_detail::has_simd ? "NEON" : "scalar");
}
