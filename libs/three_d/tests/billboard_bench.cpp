// Billboard fill cost, before and after spans were specialized, without the rest of the renderer.
//   blit_billboard_bench [frames] [case] [old|new]
// Prints the median microseconds of a frame for one core. Both columns must have the same checksum.
#include "billboard_reference.hpp"

#include "Rendering/Pipeline/Rasterizer/Billboard.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace {
using billboard_reference::Corner;
using billboard_reference::Look;

constexpr int width = 320, height = 240;
static_assert(pip3D::SCREEN_WIDTH == width, "configure with -DBLIT3D_WIDTH=320 -DBLIT3D_HEIGHT=240");
constexpr int band_height = pip3D::SCREEN_BAND_HEIGHT;
constexpr float near_depth = 32766.0f * 0.1f;

struct Quad {
  Corner corners[4];
  Look look;
};
struct Texture {
  std::vector<uint16_t> pixels = std::vector<uint16_t>(32 * 32);
  std::vector<uint8_t> alpha = std::vector<uint8_t>(32 * 32);
};

// Mostly soft edges, like a scorch mark: about half of it clear and nothing solid.
Texture scorch() {
  Texture texture;
  std::mt19937 noise(7);
  for(int y = 0; y < 32; ++y)
    for(int x = 0; x < 32; ++x) {
      const float dx = float(x) - 15.5f, dy = float(y) - 15.5f, radius = std::sqrt(dx * dx + dy * dy);
      const float edge = 13.2f + float(noise() % 100) * 0.005f - 0.25f;
      texture.alpha[size_t(y * 32 + x)] = radius < edge ? uint8_t(std::min(20.0f + (edge - radius) * 20.0f, 235.0f)) : uint8_t(0);
      texture.pixels[size_t(y * 32 + x)] = uint16_t((noise() % 4) << 11 | (noise() % 7) << 5 | (noise() % 4));
    }
  return texture;
}
// A solid figure with a hard outline.
Texture figure() {
  Texture texture;
  std::mt19937 noise(11);
  for(int y = 0; y < 32; ++y)
    for(int x = 0; x < 32; ++x) {
      const int half = y < 10 ? 5 : y < 24 ? 9 : 6;
      texture.alpha[size_t(y * 32 + x)] = std::abs(2 * x - 31) < 2 * half ? 255 : 0;
      texture.pixels[size_t(y * 32 + x)] = uint16_t(noise());
    }
  return texture;
}
Look look(const Texture &texture, bool blend, bool pixel_art) {
  return {texture.pixels.data(), texture.alpha.data(), 5, 5, 0, 0, 32, 32, 1.0f, 1.0f, 1.0f, 255, 128, blend, pixel_art};
}

// A plane that fills the screen, tilted by `across` and `down`; its texture covers the screen once.
Quad screen_quad(float distance, float across, float down, const Look &look) {
  Quad quad{{}, look};
  static constexpr float sides[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
  float low_u = 1e9f, high_u = -1e9f, low_v = 1e9f, high_v = -1e9f;
  for(int i = 0; i < 4; ++i) {
    auto &corner = quad.corners[i];
    corner.x = (sides[i][0] + 1) * width / 2, corner.y = (sides[i][1] + 1) * height / 2;
    corner.w = distance / (1.0f + across * sides[i][0] + down * sides[i][1]);
    corner.z = near_depth / corner.w;
    corner.u = sides[i][0] * corner.w, corner.v = sides[i][1] * corner.w;
    low_u = std::min(low_u, corner.u), high_u = std::max(high_u, corner.u);
    low_v = std::min(low_v, corner.v), high_v = std::max(high_v, corner.v);
  }
  for(auto &corner : quad.corners) {
    corner.u = (corner.u - low_u) / (high_u - low_u);
    corner.v = (corner.v - low_v) / (high_v - low_v);
  }
  return quad;
}

struct Case {
  const char *name;
  std::vector<Quad> quads;
  uint16_t stored_depth;
};

template<bool Old>
void draw(const Quad &quad, int band, uint16_t *frame, pip3D::ZBuffer &zbuffer) {
  const float top = float(band * band_height);
  for(int i = 1; i < 3; ++i) {
    Corner a = quad.corners[0], b = quad.corners[i], c = quad.corners[i + 1];
    if(std::max({a.y, b.y, c.y}) < top || std::min({a.y, b.y, c.y}) >= top + float(band_height)) continue;
    a.y -= top, b.y -= top, c.y -= top;
    const Look &look = quad.look;
    if constexpr(Old) {
      billboard_reference::draw_triangle(a, b, c, look, {frame, zbuffer.data(), width, band_height});
    } else {
      pip3D::Texture texture;
      texture.data = look.pixels;
      texture.shiftU = uint8_t(look.shift_u), texture.shiftV = uint8_t(look.shift_v);
      texture.explicitHeight = true;
      pip3D::Rasterizer::fillTriangleBillboard(a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z, a.u, a.v, b.u, b.v, c.u, c.v,
          a.w, b.w, c.w, look.red, look.green, look.blue, look.red, look.green, look.blue, look.red, look.green, look.blue,
          texture, look.blend ? pip3D::BB_BLEND_ALPHA : pip3D::BB_BLEND_CUTOUT, 0, look.opacity, false, frame, &zbuffer,
          pip3D::DisplayConfig(width, band_height), look.alpha, look.cutoff, uint16_t(look.source_x), uint16_t(look.source_y),
          uint16_t(look.source_width), uint16_t(look.source_height), look.pixel_art);
    }
  }
}

template<bool Old>
void run(const Case &test, int frames) {
  using Clock = std::chrono::steady_clock;
  static pip3D::ZBuffer zbuffer;
  static uint16_t frame[width * band_height];
  std::vector<double> times;
  uint64_t checksum = 0;
  for(int i = 0; i < frames; ++i) {
    Clock::duration spent{};
    checksum = 14695981039346656037u;
    for(int band = 0; band < height / band_height; ++band) {
      for(int p = 0; p < width * band_height; ++p) {
        frame[p] = uint16_t(p * 2654435761u >> 16);
        zbuffer.data()[p] = test.stored_depth;
      }
      const auto begin = Clock::now();
      for(const auto &quad : test.quads) draw<Old>(quad, band, frame, zbuffer);
      spent += Clock::now() - begin;
      for(int p = 0; p < width * band_height; ++p)
        checksum = (checksum ^ (uint32_t(frame[p]) << 16 | zbuffer.data()[p])) * 1099511628211u;
    }
    times.push_back(std::chrono::duration<double, std::micro>(spent).count());
  }
  if(times.empty()) return;
  std::nth_element(times.begin(), times.begin() + long(times.size() / 2), times.end());
  std::printf("%-28s %s %9.1f us  checksum %016llx\n", test.name, Old ? "old" : "new", times[times.size() / 2],
      static_cast<unsigned long long>(checksum));
}
}

int main(int count, char **arguments) {
  const int frames = count > 1 ? std::atoi(arguments[1]) : 60;
  const int only = count > 2 ? std::atoi(arguments[2]) : -1;
  const char *version = count > 3 ? arguments[3] : "";
  const Texture scorched = scorch(), figures = figure();
  std::vector<Case> cases;
  for(const bool pixel_art : {false, true}) {
    std::vector<Quad> decals, sprites;
    for(int i = 0; i < 6; ++i)
      decals.push_back(screen_quad(2.0f + 0.01f * float(6 - i), 0.5f - 0.13f * float(i), 0.1f * float(i) - 0.35f, look(scorched, true, pixel_art)));
    std::mt19937 place(3);
    for(int i = 0; i < 40; ++i) {
      const float size = 12.0f + float(place() % 29), x = float(place() % unsigned(width - int(size))) + 0.3f;
      const float y = float(place() % unsigned(height - int(size))) + 0.7f, eye = 120.0f / size;
      const float z = near_depth / eye;
      sprites.push_back({{{x, y, z, 0, 0, eye}, {x + size, y, z, 1, 0, eye}, {x + size, y + size, z, 1, 1, eye}, {x, y + size, z, 0, 1, eye}},
          look(figures, false, pixel_art)});
    }
    cases.push_back({pixel_art ? "6 angled decals, pixel art" : "6 angled decals", decals, 0});
    cases.push_back({pixel_art ? "1 facing sprite, pixel art" : "1 facing sprite", {screen_quad(2.0f, 0, 0, look(scorched, true, pixel_art))}, 0});
    cases.push_back({pixel_art ? "40 small cutouts, pixel art" : "40 small cutouts", sprites, 0});
    cases.push_back({pixel_art ? "6 hidden decals, pixel art" : "6 hidden decals", decals, 0x7000});
  }
  // What an instruction counter sees besides the billboards.
  cases.push_back({"nothing", {}, 0});
  for(size_t i = 0; i < cases.size(); ++i) {
    if(only >= 0 && size_t(only) != i) continue;
    if(std::strcmp(version, "new")) run<true>(cases[i], frames);
    if(std::strcmp(version, "old")) run<false>(cases[i], frames);
  }
}
