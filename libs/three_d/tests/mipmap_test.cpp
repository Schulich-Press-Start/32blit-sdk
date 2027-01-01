#include "three_d.hpp"
#include "graphics/surface.hpp"
#include "detail/texture_levels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

static size_t heap_allocations = 0;
void *operator new(size_t size) {
  ++heap_allocations;
  if(void *result = std::malloc(size ? size : 1)) return result;
  throw std::bad_alloc();
}
void *operator new(size_t size, const std::nothrow_t &) noexcept {
  ++heap_allocations;
  return std::malloc(size ? size : 1);
}
void operator delete(void *pointer) noexcept { std::free(pointer); }
void operator delete(void *pointer, size_t) noexcept { std::free(pointer); }

namespace {
namespace levels = sdk::texture_level_detail;
[[noreturn]] void fail(const char *expression, int line) {
  std::fprintf(stderr, "mipmap_test.cpp:%d: %s\n", line, expression);
  std::exit(EXIT_FAILURE);
}
#define CHECK(expression) do { if(!(expression)) fail(#expression, __LINE__); } while(false)
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)

// SDK RGB565: red in the low bits.
uint16_t pack(double r, double g, double b) {
  const auto level = [](double v, int maximum) { return unsigned(std::clamp(v, 0.0, 1.0) * maximum + .5); };
  return uint16_t(level(r, 31) | (level(g, 63) << 5) | (level(b, 31) << 11));
}
std::array<double, 3> unpack(uint16_t p) { return {(p & 31) / 31.0, ((p >> 5) & 63) / 63.0, (p >> 11) / 31.0}; }
double hash(int x, int y) {
  uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return double((h ^ (h >> 16)) & 0xffff) / 65535;
}

struct Image {
  int width = 0, height = 0;
  std::vector<uint16_t> pixels;
  // The light of each pixel, for averaging.
  std::vector<std::array<float, 3>> light;
  Image(int w, int h) : width(w), height(h) {}
  void add(uint16_t pixel) {
    const auto c = unpack(pixel);
    pixels.push_back(pixel);
    light.push_back({float(std::pow(c[0], 2.2)), float(std::pow(c[1], 2.2)), float(std::pow(c[2], 2.2))});
  }
};
// Gravel: every texel differs from its neighbours, the worst case for sparse sampling.
Image gravel(int size) {
  Image result(size, size);
  for(int y = 0; y < size; ++y) for(int x = 0; x < size; ++x) {
    const double stone = hash(x / 3, y / 3) * .55 + hash(x, y) * .45;
    result.add(pack(.18 + stone * .6, .16 + stone * .55, .12 + stone * .45));
  }
  return result;
}
// Bricks with thin dark mortar, which sparse sampling turns into moving bands.
Image bricks(int size) {
  Image result(size, size);
  for(int y = 0; y < size; ++y) for(int x = 0; x < size; ++x) {
    const int row = y / 16, column = (x + (row & 1) * 16) % size;
    const bool mortar = y % 16 < 2 || column % 32 < 2;
    const double tone = .75 + .25 * hash(column / 32, row), grain = .9 + .1 * hash(x, y);
    result.add(mortar ? pack(.15, .15, .17) : pack(.75 * tone * grain, .35 * tone * grain, .25 * tone * grain));
  }
  return result;
}

struct Camera { double x, y, z, yaw, pitch; };
constexpr double wall = 4, far_end = 48, repeat = 2, fov = 60;
struct Scene {
  Image ground = gravel(128), wall = bricks(128);
};
// The same view computed independently: rays against a floor, two long walls and an end wall.
struct Ray { std::array<double, 3> origin, direction; };
struct Basis { std::array<double, 3> forward, right, up; };
Basis basis(const Camera &c) {
  const double cy = std::cos(c.yaw), sy = std::sin(c.yaw), cp = std::cos(c.pitch), sp = std::sin(c.pitch);
  return {{sy * cp, sp, cy * cp}, {-cy, 0, sy}, {-sy * sp, cp, -cy * sp}};
}
struct Hit { int surface = 0; double u = 0, v = 0, distance = 0; std::array<double, 3> point{}; };
Hit trace(const Camera &c, const Basis &b, double px, double py, int width, int height) {
  const double scale = std::tan(fov * 3.14159265358979 / 360);
  const double sx = (px / width * 2 - 1) * scale * width / height, sy = (1 - py / height * 2) * scale;
  std::array<double, 3> d;
  for(int i = 0; i < 3; ++i) d[i] = b.forward[i] + b.right[i] * sx + b.up[i] * sy;
  Hit hit;
  double best = 1e9;
  const auto consider = [&](double t, int surface) {
    if(t <= .05 || t >= best) return;
    const double x = c.x + d[0] * t, y = c.y + d[1] * t, z = c.z + d[2] * t;
    if(std::abs(x) > wall + 1e-9 || y < -1e-9 || y > 3 + 1e-9 || z > far_end + 1e-9 || z < -8) return;
    best = t;
    hit = {surface, surface == 1 ? x / repeat : surface == 2 ? z / repeat : x / repeat, surface == 1 ? z / repeat : -y / repeat, t, {x, y, z}};
  };
  if(d[1] < 0) consider(-c.y / d[1], 1);
  if(d[0] != 0) { consider((wall - c.x) / d[0], 2); consider((-wall - c.x) / d[0], 2); }
  if(d[2] > 0) consider((far_end - c.z) / d[2], 3);
  return hit;
}
const std::array<float, 3> &texel(const Image &image, double u, double v) {
  const int x = int(std::floor(u * image.width)) & (image.width - 1), y = int(std::floor(v * image.height)) & (image.height - 1);
  return image.light[size_t(y) * image.width + x];
}
// Screen brightness of light averaged over the pixel, 0 to 255.
using Picture = std::vector<std::array<float, 3>>;
Picture reference(const Scene &scene, const Camera &camera, int width, int height) {
  const Basis b = basis(camera);
  Picture result(size_t(width) * height);
  constexpr int grid = 8;
  for(int y = 0; y < height; ++y) for(int x = 0; x < width; ++x) {
    std::array<double, 3> light{};
    for(int j = 0; j < grid; ++j) for(int i = 0; i < grid; ++i) {
      const Hit hit = trace(camera, b, x + (i + .5) / grid, y + (j + .5) / grid, width, height);
      if(!hit.surface) continue;
      const auto &color = texel(hit.surface == 1 ? scene.ground : scene.wall, hit.u, hit.v);
      for(int k = 0; k < 3; ++k) light[k] += color[k];
    }
    for(int k = 0; k < 3; ++k) result[size_t(y) * width + x][k] = float(255 * std::pow(light[k] / (grid * grid), 1 / 2.2));
  }
  return result;
}

struct Session {
  std::unique_ptr<sdk::Renderer3D> renderer;
  std::vector<sdk::Instance3D> objects;
  std::vector<sdk::Texture3D> textures;
  std::vector<uint16_t> pixels;
  int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
  explicit Session(const Scene &scene, bool mipmaps, sdk::MeshRenderOptions3D options = {}) {
    sdk::Config3D config;
    config.max_meshes = 4; config.max_textures = 4; config.max_instances = 8; config.max_billboards = 0;
    config.resource_budget_bytes = 1 << 20; config.clear_color = {0, 0, 0}; config.mipmaps = mipmaps;
    sdk::Error3D error;
    renderer = sdk::Renderer3D::create(config, error);
    CHECK(renderer);
    pixels.resize(size_t(width) * height);
    options.lighting = sdk::LightingMode3D::Unlit;
    const auto ground = texture(scene.ground), side = texture(scene.wall);
    // Strips of 8 m, like a level built from modules.
    add(ground, options, [](double s, double t) { return std::array<double, 3>{(s * 2 - 1) * wall, 0, -8 + t * 56}; },
        [](const std::array<double, 3> &p) { return std::array<double, 2>{p[0] / repeat, p[2] / repeat}; }, 2, 14);
    for(double x : {wall, -wall})
      add(side, options, [x](double s, double t) { return std::array<double, 3>{x, s * 3, -8 + t * 56}; },
          [](const std::array<double, 3> &p) { return std::array<double, 2>{p[2] / repeat, -p[1] / repeat}; }, 1, 14);
    add(side, options, [](double s, double t) { return std::array<double, 3>{(s * 2 - 1) * wall, t * 3, far_end}; },
        [](const std::array<double, 3> &p) { return std::array<double, 2>{p[0] / repeat, -p[1] / repeat}; }, 2, 1);
  }
  sdk::Texture3D texture(const Image &image) {
    sdk::Error3D error;
    const auto result = renderer->create_texture({image.pixels.data(), uint16_t(image.width), uint16_t(image.height)}, error);
    OK(result);
    textures.push_back(result);
    return result;
  }
  template<class Place, class Map>
  void add(sdk::Texture3D texture, const sdk::MeshRenderOptions3D &options, Place place, Map map, int columns, int rows) {
    std::vector<sdk::Vertex3D> vertices;
    std::vector<uint32_t> indices;
    for(int r = 0; r <= rows; ++r) for(int c = 0; c <= columns; ++c) {
      const auto p = place(double(c) / columns, double(r) / rows);
      const auto uv = map(p);
      vertices.push_back({{float(p[0]), float(p[1]), float(p[2])}, {0, 1, 0}, float(uv[0]), float(uv[1])});
    }
    for(int r = 0; r < rows; ++r) for(int c = 0; c < columns; ++c) {
      const uint32_t a = uint32_t(r * (columns + 1) + c), b = a + 1, d = a + uint32_t(columns) + 1;
      for(uint32_t i : {a, d, b, b, d, d + 1}) indices.push_back(i);
    }
    sdk::Error3D error;
    const auto mesh = renderer->create_mesh({vertices.data(), vertices.size(), indices.data(), indices.size()}, error);
    OK(mesh);
    const auto object = renderer->create_instance(mesh, texture, error);
    OK(object);
    OK(renderer->set_render_options(object, options, error));
    objects.push_back(object);
  }
  const std::vector<uint16_t> &draw(const Camera &camera) {
    sdk::Error3D error;
    const Basis b = basis(camera);
    sdk::Camera3DValue view;
    view.position = {float(camera.x), float(camera.y), float(camera.z)};
    view.target = {float(camera.x + b.forward[0]), float(camera.y + b.forward[1]), float(camera.z + b.forward[2])};
    view.fov_degrees = float(fov); view.near_plane = .05f; view.far_plane = 100;
    OK(renderer->set_camera(view, error));
    blit::Surface surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(width, height));
    OK(renderer->render_instances(surface, objects.data(), objects.size(), error));
    return pixels;
  }
};
Picture screen(const std::vector<uint16_t> &pixels) {
  Picture result;
  for(uint16_t p : pixels) {
    const auto c = unpack(p);
    result.push_back({float(c[0] * 255), float(c[1] * 255), float(c[2] * 255)});
  }
  return result;
}

enum Region { Near, Middle, Far, Walls, Regions };
constexpr const char *region_names[] = {"near ground", "middle ground", "far ground", "walls"};
struct Errors {
  // Distance from the reference, and how much that distance changes at one surface point per frame.
  double still[Regions] = {}, crawl[Regions] = {};
};
using Path = Camera (*)(int);
Errors measure(const std::vector<Picture> &references, Session &session, Path path) {
  const int width = session.width, height = session.height;
  double still[Regions] = {}, crawl[Regions] = {}, count[Regions] = {}, moved[Regions] = {};
  std::vector<std::array<float, 3>> previous;
  Camera before{};
  for(int frame = 0; frame < int(references.size()); ++frame) {
    const Camera camera = path(frame);
    const Basis b = basis(camera), old = basis(before);
    const Picture &wanted = references[size_t(frame)];
    const Picture drawn = screen(session.draw(camera));
    std::vector<std::array<float, 3>> error(wanted.size());
    for(size_t i = 0; i < error.size(); ++i) for(int k = 0; k < 3; ++k) error[i][k] = drawn[i][k] - wanted[i][k];
    const double scale = std::tan(fov * 3.14159265358979 / 360);
    for(int y = 0; y < height; ++y) for(int x = 0; x < width; ++x) {
      const Hit hit = trace(camera, b, x + .5, y + .5, width, height);
      if(!hit.surface) continue;
      const int region = hit.surface != 1 ? Walls : hit.distance < 3 ? Near : hit.distance < 10 ? Middle : Far;
      const auto &e = error[size_t(y) * width + x];
      for(float v : e) still[region] += double(v) * v;
      count[region] += 3;
      if(!frame) continue;
      std::array<double, 3> d{hit.point[0] - before.x, hit.point[1] - before.y, hit.point[2] - before.z};
      const auto dot = [&](const std::array<double, 3> &a) { return a[0] * d[0] + a[1] * d[1] + a[2] * d[2]; };
      const double depth = dot(old.forward);
      const int ox = int(std::floor((dot(old.right) / depth / scale * height / width + 1) * .5 * width));
      const int oy = int(std::floor((1 - dot(old.up) / depth / scale) * .5 * height));
      if(depth <= 0 || ox < 0 || oy < 0 || ox >= width || oy >= height) continue;
      const auto &o = previous[size_t(oy) * width + ox];
      for(int k = 0; k < 3; ++k) crawl[region] += double(e[k] - o[k]) * (e[k] - o[k]);
      moved[region] += 3;
    }
    previous = std::move(error);
    before = camera;
  }
  Errors result;
  for(int i = 0; i < Regions; ++i) {
    result.still[i] = std::sqrt(still[i] / std::max(count[i], 1.0));
    result.crawl[i] = std::sqrt(crawl[i] / std::max(moved[i], 1.0));
  }
  return result;
}
Camera yaw_pan(int f) { return {.3, 1.6, 0, .1 + f * .0021, -.12}; }
Camera pitch_pan(int f) { return {.3, 1.6, 0, .05, -.3 + f * .0017}; }
Camera walk(int f) { return {.3, 1.6, f * .023, .04, -.12}; }

void save(const std::string &name, const Picture &picture, int width, int height) {
  if(FILE *out = std::fopen((name + ".ppm").c_str(), "wb")) {
    std::fprintf(out, "P6\n%d %d\n255\n", width, height);
    for(const auto &p : picture) for(float v : p) std::fputc(int(std::clamp(v, 0.0f, 255.0f) + .5f), out);
    std::fclose(out);
  }
}

// Storage for every level of one texture, in the renderer's own channel order (red in the high bits).
struct Chain {
  std::vector<uint16_t> texels, extra;
  std::vector<uint8_t> coverage, extra_coverage;
  levels::Level level[levels::max_levels];
  int count;
  Chain(int width, int height, std::vector<uint16_t> pixels, std::vector<uint8_t> alpha = {})
      : texels(std::move(pixels)), coverage(std::move(alpha)), count(levels::level_count(width, height, !coverage.empty())) {
    extra.resize(levels::extra_texels(width, height, count));
    if(!coverage.empty()) extra_coverage.resize(extra.size());
    levels::describe(level, count, texels.data(), coverage.empty() ? nullptr : coverage.data(), extra.data(),
                     coverage.empty() ? nullptr : extra_coverage.data(), width, height);
    levels::Builder(level, count).build();
  }
  size_t size(int i) const { return size_t(level[i].mask_u + 1) * (level[i].mask_v + 1); }
};
void levels_average_light() {
  CHECK(levels::level_count(1, 1, false) == 1 && levels::level_count(2048, 2048, false) == 12);
  CHECK(levels::level_count(256, 4, false) == 3 && levels::level_count(256, 1, false) == 1 && levels::level_count(64, 64, true) == 4 && levels::level_count(8, 8, true) == 1);
  CHECK(levels::extra_texels(128, 128, 8) == 5461);
  for(const auto &[width, height] : {std::pair{64, 64}, {128, 8}, {4, 32}}) {
    std::vector<uint16_t> pixels;
    for(int i = 0; i < width * height; ++i) pixels.push_back(uint16_t(hash(i, 5) * 65535));
    const Chain chain(width, height, pixels);
    for(int i = 1; i < chain.count; ++i) {
      const int w = int(chain.level[i].mask_u) + 1, h = int(chain.level[i].mask_v) + 1;
      CHECK(w == std::max(width >> i, 1) && h == std::max(height >> i, 1) && (1 << chain.level[i].shift) == w);
      for(int y = 0; y < h; ++y) for(int x = 0; x < w; ++x) {
        // The root mean square of the whole block. Later levels start from rounded ones, which may
        // cost one step of a channel but must not add up.
        double sum[3] = {};
        const int bw = width / w, bh = height / h;
        for(int by = 0; by < bh; ++by) for(int bx = 0; bx < bw; ++bx) {
          const uint16_t p = pixels[size_t(y * bh + by) * width + x * bw + bx];
          const int c[3] = {p >> 11, (p >> 5) & 63, p & 31};
          for(int k = 0; k < 3; ++k) sum[k] += c[k] * c[k];
        }
        const uint16_t p = chain.level[i].texels[y * w + x];
        const int c[3] = {p >> 11, (p >> 5) & 63, p & 31};
        for(int k = 0; k < 3; ++k) CHECK(std::abs(c[k] - std::sqrt(sum[k] / (bw * bh))) <= (i == 1 ? .5001 : 1.0));
      }
    }
  }
}
void cutouts_keep_their_solid_share_and_colour() {
  // A fence: bars three texels wide every sixteen, over holes stored as black.
  constexpr int size = 64;
  std::vector<uint16_t> pixels;
  std::vector<uint8_t> alpha;
  for(int y = 0; y < size; ++y) for(int x = 0; x < size; ++x) {
    const bool bar = x % 16 < 3 || y % 32 < 3;
    pixels.push_back(bar ? uint16_t(20 << 11 | 50 << 5 | 9) : uint16_t(0));
    alpha.push_back(bar ? 255 : 0);
  }
  const Chain chain(size, size, pixels, alpha);
  CHECK(chain.count == 4);
  const auto solid = [&](int i) {
    return double(std::count_if(chain.level[i].coverage, chain.level[i].coverage + chain.size(i), [](uint8_t a) { return a >= 128; })) / double(chain.size(i));
  };
  for(int i = 1; i < chain.count; ++i) {
    CHECK(std::abs(solid(i) - solid(0)) <= .06);
    for(size_t at = 0; at < chain.size(i); ++at) if(chain.level[i].coverage[at] >= 128) {
      const uint16_t p = chain.level[i].texels[at];
      CHECK((p >> 11) >= 19 && ((p >> 5) & 63) >= 48 && (p & 31) >= 8);
    }
  }
}
void depth_alone_chooses_the_level() {
  // A square facing the camera: at depth value z it shows 4 * (1000 / z)^2 texels per pixel.
  const float area = 4.0f * 1000 * 1000 * 1000;
  const levels::Choice choice(area, 6, 0);
  double previous = -1;
  for(float z = 20000; z > 20; z *= .97f) {
    // Texels per pixel grow with the cube of distance on a plane seen at a fixed angle to its depth.
    const double exact = .5 * std::log2(double(area) / (double(z) * z * z));
    const int level = choice.at_bits(levels::bits_of(z));
    CHECK(level >= std::clamp(int(std::floor(exact - .13)), 0, 5) && level <= std::clamp(int(std::floor(exact + .13)), 0, 5));
    CHECK(level >= previous);
    previous = level;
  }
  CHECK(previous == 5 && levels::Choice(0, 6, .6f).at_bits(levels::bits_of(1)) == 0);
  // A surface at one depth gets the same level from its size alone.
  for(float size = .01f; size < 20000; size *= 1.07f) {
    const int32_t bits = levels::bits_of(size);
    const int whole = bits < levels::first_smaller ? 0 : levels::whole_level(bits, 6);
    CHECK(whole == levels::Choice(size, 6, levels::level_offset).at_bits(levels::bits_of(1)));
  }
}

std::vector<uint16_t> frame(const Scene &scene, bool mipmaps, sdk::MeshRenderOptions3D options, Camera camera) {
  Session session(scene, mipmaps, options);
  return session.draw(camera);
}
// A triangle that spans levels is drawn in parts. Together they must cover each row exactly once,
// or the surface shows holes or draws twice, and each pixel must get the level of its own depth.
void parts_share_rows_without_gaps() {
  const levels::Level chain[6]{};
  for(int i = 0; i < 4000; ++i) {
    const auto pick = [&](int salt, float low, float high) { return low + float(hash(i, salt)) * (high - low); };
    const levels::Choice choice(std::exp2(pick(11, -14, 6)), 6, levels::level_offset);
    const float slope = i % 5 == 0 ? 0 : i % 5 == 1 ? 1e-9f : pick(13, -.003f, .003f);
    const levels::DepthPlane plane{pick(14, -40, 360), pick(15, -40, 280), pick(16, .02f, 1), slope, pick(17, -.002f, .002f)};
    for(int y = 0; y < 8; ++y) {
      int covered = 0, next = 0;
      for(int pass = 0; pass < 6; ++pass) {
        const int index = slope > 0 ? 5 - pass : pass;
        int16_t first = 0, last = 319;
        levels::part_of(choice, chain, index, 0, 5, plane).clip(y, y, first, last);
        if(first > last) continue;
        CHECK(first == next);
        next = last + 1;
        covered += last - first + 1;
        // The limit itself may round to either side.
        for(int x = first + 1; x < last; ++x) {
          const float depth = plane.depth + (float(y) + .5f - plane.y) * plane.dy + (float(x) + .5f - plane.x) * plane.dx;
          if(depth > 1e-4f) CHECK(choice.at_bits(levels::bits_of(depth), levels::row_dither(y)) == index);
        }
      }
      CHECK(covered == 320);
    }
  }
}

void raw_and_magnified_textures_are_unchanged() {
  const Scene scene;
  sdk::MeshRenderOptions3D raw;
  raw.mipmaps = false;
  CHECK(frame(scene, true, raw, walk(0)) == frame(scene, false, {}, walk(0)));
  CHECK(frame(scene, true, {}, walk(0)) != frame(scene, false, {}, walk(0)));
  // Close to a wall, every texel covers more than a pixel.
  const Camera close{wall - .5, 1.6, 0, 1.5, 0};
  for(auto filter : {sdk::TextureFilter3D::Nearest, sdk::TextureFilter3D::PixelArt}) {
    sdk::MeshRenderOptions3D options;
    options.filter = filter;
    CHECK(frame(scene, true, options, close) == frame(scene, false, options, close));
  }
}
void updates_refresh_every_level_without_allocating() {
  Scene first, second;
  second.ground = bricks(128);
  const auto expected = frame(second, true, {}, walk(0));
  Session session(first, true);
  const auto before = session.draw(walk(0));
  const size_t allocations = heap_allocations;
  sdk::Error3D error;
  OK(session.renderer->update_texture(session.textures[0], {second.ground.pixels.data(), 128, 128}, error));
  CHECK(heap_allocations == allocations);
  CHECK(session.draw(walk(0)) == expected);
  CHECK(session.pixels != before);
}
void smaller_copies_only_use_spare_budget() {
  sdk::Error3D error;
  sdk::Config3D config;
  config.mipmaps = true;
  config.max_billboards = 0;
  const Image image = gravel(64);
  const sdk::Texture3DView view{image.pixels.data(), 64, 64};
  constexpr size_t own = 64 * 64 * 2, smaller = 1365 * 2;
  config.resource_budget_bytes = 2 * own + smaller;
  auto renderer = sdk::Renderer3D::create(config, error);
  CHECK(renderer);
  const auto first = renderer->create_texture(view, error);
  OK(first);
  CHECK(renderer->stats().resource_bytes == own + smaller);
  const auto second = renderer->create_texture(view, error);
  OK(second);
  CHECK(renderer->stats().resource_bytes == 2 * own + 0 + smaller);
  // A third texture never fits, and trying must not cost the first one its levels.
  CHECK(!renderer->create_texture(view, error));
  CHECK(error == sdk::Error3D::ResourceBudgetExceeded && renderer->stats().resource_bytes == 2 * own + smaller);
  // Anything that fits without the smaller copies still fits with them.
  const std::array<sdk::Vertex3D, 3> vertices{{{{0, 0, 0}, {0, 0, -1}, 0, 0}, {{0, 1, 0}, {0, 0, -1}, 0, 1}, {{1, 0, 0}, {0, 0, -1}, 1, 0}}};
  const std::array<uint32_t, 3> indices{{0, 1, 2}};
  OK(renderer->create_mesh({vertices.data(), 3, indices.data(), 3}, error));
  OK(renderer->destroy(first, error));
  OK(renderer->destroy(second, error));
  const size_t mesh = renderer->stats().resource_bytes;
  renderer->clear();
  renderer.reset();
  config.resource_budget_bytes = own + mesh;
  renderer = sdk::Renderer3D::create(config, error);
  CHECK(renderer);
  OK(renderer->create_mesh({vertices.data(), 3, indices.data(), 3}, error));
  OK(renderer->create_texture(view, error));
  CHECK(renderer->stats().resource_bytes == own + mesh);
  renderer.reset();
  config.resource_budget_bytes = own + smaller + mesh / 2;
  renderer = sdk::Renderer3D::create(config, error);
  CHECK(renderer);
  OK(renderer->create_texture(view, error));
  CHECK(renderer->stats().resource_bytes == own + smaller);
  OK(renderer->create_mesh({vertices.data(), 3, indices.data(), 3}, error));
  CHECK(renderer->stats().resource_bytes == own + mesh);
}
void every_mapping_and_filter_is_calmer() {
  const Scene scene;
  const std::vector<Picture> references{reference(scene, walk(0), sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height())};
  for(auto mapping : {sdk::TextureMapping3D::Perspective, sdk::TextureMapping3D::Affine})
    for(auto filter : {sdk::TextureFilter3D::Nearest, sdk::TextureFilter3D::PixelArt}) {
      sdk::MeshRenderOptions3D options;
      options.texture_mapping = mapping;
      options.filter = filter;
      Errors errors[2];
      for(bool mipmaps : {false, true}) {
        Session session(scene, mipmaps, options);
        errors[mipmaps] = measure(references, session, walk);
      }
      std::printf("mapping %d filter %d far ground %.1f to %.1f\n", int(mapping), int(filter), errors[0].still[Far], errors[1].still[Far]);
      CHECK(errors[1].still[Far] < errors[0].still[Far] * .6);
    }
}
}

int main(int argc, char **argv) {
  levels_average_light();
  cutouts_keep_their_solid_share_and_colour();
  depth_alone_chooses_the_level();
  parts_share_rows_without_gaps();
  raw_and_magnified_textures_are_unchanged();
  updates_refresh_every_level_without_allocating();
  smaller_copies_only_use_spare_budget();
  every_mapping_and_filter_is_calmer();
  const Scene scene;
  const std::string pictures = argc > 2 && !std::strcmp(argv[1], "--pictures") ? argv[2] : "";
  const int frames = pictures.empty() ? 3 : 8;
  const int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
  for(const auto &[name, path] : {std::pair<const char *, Path>{"yaw", yaw_pan}, {"pitch", pitch_pan}, {"walk", walk}}) {
    std::vector<Picture> references;
    for(int i = 0; i < frames; ++i) references.push_back(reference(scene, path(i), width, height));
    Errors errors[2];
    for(bool mipmaps : {false, true}) {
      Session session(scene, mipmaps);
      errors[mipmaps] = measure(references, session, path);
      std::printf("%-5s %-6s", name, mipmaps ? "levels" : "raw");
      for(int i = 0; i < Regions; ++i) std::printf(" | %s %5.1f crawl %5.1f", region_names[i], errors[mipmaps].still[i], errors[mipmaps].crawl[i]);
      std::printf("\n");
      if(!pictures.empty()) save(pictures + name + (mipmaps ? "-levels" : "-raw"), screen(session.draw(path(2))), width, height);
    }
    if(!pictures.empty()) save(pictures + name + "-reference", references[2], width, height);
    CHECK(errors[1].crawl[Far] < errors[0].crawl[Far] * .4);
    CHECK(errors[1].crawl[Middle] < errors[0].crawl[Middle] * .75);
    CHECK(errors[1].crawl[Near] < errors[0].crawl[Near] * 1.15);
  }
  std::puts("Mipmaps: averaging, cutouts, updates, budget, switches and crawl passed");
}
