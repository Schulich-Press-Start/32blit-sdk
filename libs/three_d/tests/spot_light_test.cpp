// Spot lights: the pass against a plain double-precision description of a cone, and the real renderer.
// --pictures PREFIX writes the scenes as PPM files; --checksum prints one number without spot lights and one with
// them, which must not depend on the number of bands or lanes.
#include "three_d.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "affine_3d.hpp"
#include "detail/spot_light.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace spot = sdk::spot_detail;
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)

constexpr float pi = 3.14159265f;
using Pixels = std::vector<uint16_t>;

struct Random {
  uint32_t state;
  float between(float low, float high) {
    state = state * 1664525u + 1013904223u;
    return low + (high - low) * float(state >> 16) / 65535.0f;
  }
};
struct Wide {
  double x, y, z;
};
Wide wide(sdk::Vec3D v) { return {double(v.x), double(v.y), double(v.z)}; }
double dot(Wide a, Wide b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The brightness of a light at a point, straight from its description.
double described(const sdk::SpotLight3DValue &light, Wide point) {
  const Wide lamp = wide(light.position), axis = wide(light.direction);
  const Wide to{point.x - lamp.x, point.y - lamp.y, point.z - lamp.z};
  const double distance2 = dot(to, to), along = dot(to, axis) / std::sqrt(dot(axis, axis));
  if(along <= 0 || distance2 <= 0) return 0;
  const double half = double(light.angle) * 3.14159265358979 / 360;
  const double outer = std::cos(half), inner = std::cos(half * (1 - std::max(double(light.softness), .03)));
  const double edge = std::min(std::max((along * along / distance2 - outer * outer) / (inner * inner - outer * outer), 0.0), 1.0);
  const double fade = std::max(1 - distance2 / (double(light.range) * double(light.range)), 0.0);
  return edge * edge * (3 - 2 * edge) * fade * fade;
}

constexpr int small_width = 160, small_height = 120;
struct TestView {
  sdk::Vec3D forward{}, right{}, up{};
  sdk::Camera3DValue camera;
  float matrix[16]{};
  double slope_x = 0, slope_y = 0;
  explicit TestView(const sdk::Camera3DValue &value) : camera(value) {
    CHECK(sdk::camera_basis3d(camera, forward, right, up));
    const float scale = 1.0f / std::tan(camera.fov_degrees * pi / 360.0f), aspect = float(small_width) / float(small_height);
    const auto row = [&](int index, sdk::Vec3D axis, float size) {
      matrix[index] = axis.x * size;
      matrix[index + 4] = axis.y * size;
      matrix[index + 8] = axis.z * size;
      matrix[index + 12] = -float(sdk::vec3d_dot(axis, camera.position)) * size;
    };
    row(0, right, scale / aspect);
    row(1, up, scale);
    row(3, forward, 1);
    slope_x = double(aspect / scale) / (small_width / 2);
    slope_y = 1 / double(scale) / (small_height / 2);
  }
  Wide point(int x, int y, double depth) const {
    const double a = (x + .5 - small_width / 2) * slope_x * depth, b = (small_height / 2 - y - .5) * slope_y * depth;
    const Wide f = wide(forward), r = wide(right), u = wide(up), eye = wide(camera.position);
    return {eye.x + f.x * depth + r.x * a + u.x * b, eye.y + f.y * depth + r.y * a + u.y * b, eye.z + f.z * depth + r.z * a + u.z * b};
  }
};

using Small = spot::Lights<small_width, small_height>;
// The pass's own brightness of light 0 over a row, from 0 to 32767.
template<class V>
void row_levels(const Small &lights, const uint16_t *depth, int y, int16_t *levels) {
  spot::RowWork<small_width> work{};
  std::fill_n(levels, small_width, int16_t(0));
  spot::begin_row<V>(depth, y, lights, work);
  for(int cell = work.first; cell < work.last; ++cell)
    if(work.shining[cell]) V::store(levels + cell * spot::lanes, spot::level_at<V>(depth, lights, work, 0, cell));
}

// Lights and cameras in every relation to each other, including a lamp behind the eye and cones up to the widest, over
// flat walls, walls with a pole in front, and noise.
void the_pass_lights_exactly_the_described_cone() {
  const auto lights = std::make_unique<Small>();
  Random random{7};
  Pixels depth(small_width * small_height);
  std::vector<int16_t> levels(small_width), other(small_width);
  int lit_pixels = 0, lit_lights = 0;
  int far_off = 0;
  double total = 0;
  for(int round = 0; round < 240; ++round) {
    sdk::Camera3DValue camera;
    camera.position = {random.between(-5, 5), random.between(-5, 5), random.between(-5, 5)};
    camera.target = {random.between(-5, 5), random.between(-5, 5), random.between(6, 9)};
    camera.fov_degrees = random.between(30, 100);
    const TestView view(camera);
    sdk::SpotLight3DValue light;
    light.position = {camera.position.x + random.between(-4, 4), camera.position.y + random.between(-4, 4), camera.position.z + random.between(-4, 8)};
    if(round % 4 == 0) light.position = camera.position;
    light.direction = {random.between(-2, 2), random.between(-2, 2), random.between(-1, 3)};
    light.range = random.between(1, 12);
    light.angle = round % 5 ? random.between(10, 90) : sdk::max_spot_angle3d;
    light.softness = random.between(.1f, 1);
    // One over the depth changes evenly along a flat surface, as the renderer stores it.
    const float middle = random.between(300, 1500), across = random.between(-4, 4), down = random.between(-4, 4);
    const int pole = round % 3 == 1 ? int(random.between(0, small_width - 1)) : small_width;
    for(int y = 0; y < small_height; ++y) for(int x = 0; x < small_width; ++x) {
      float d = middle + across * float(x - small_width / 2) + down * float(y - small_height / 2);
      if(x >= pole && x < pole + 3) d *= 1.7f;
      if(round % 3 == 2) d = random.state % 7 ? 3276.6f / random.between(.2f, 14) : random.between(0, 2);
      depth[size_t(y * small_width + x)] = uint16_t(std::max(d, 0.0f));
    }
    lights->count = 0;
    const bool reaches = spot::prepare<small_width, small_height>(light, spot::View(view.matrix, camera.near_plane, small_width, small_height), 1, *lights);
    lit_lights += reaches;
    for(int y = 0; y < small_height; ++y) {
      const uint16_t *row = depth.data() + y * small_width;
      std::fill(levels.begin(), levels.end(), int16_t(0));
      if(reaches) {
        row_levels<spot::ScalarLanes>(*lights, row, y, levels.data());
#if BLIT3D_SPOT_NEON
        row_levels<spot::NeonLanes>(*lights, row, y, other.data());
        CHECK(levels == other);
#endif
      }
      for(int x = 0; x < small_width; ++x) {
        const double expected = row[x] ? described(light, view.point(x, y, 3276.6 / row[x])) : 0;
        const double error = std::fabs(levels[size_t(x)] / 32767.0 - expected);
        if(!row[x]) CHECK(levels[size_t(x)] == 0);
        far_off += error > .04;
        total += error;
        lit_pixels += expected > .01;
      }
    }
  }
  CHECK(lit_lights > 120 && lit_pixels > 200000);
  // A shade of green is .016. Sharp edges may sit a fraction of a pixel off, and nothing else may be far off.
  CHECK(total < .001 * lit_pixels && far_off * 2000 < lit_pixels);
}

void brightening_keeps_unlit_pixels_and_scales_lit_ones() {
  Random random{3};
  const auto bytes = [](const uint8_t *from) { spot::ScalarLanes::U8 v; std::memcpy(v.at, from, 8); return v; };
  for(int round = 0; round < 4000; ++round) {
    uint16_t pixels[8], lit[8];
    int16_t gain[3][8];
    for(int i = 0; i < 8; ++i) {
      pixels[i] = lit[i] = uint16_t(random.between(0, 65535));
      for(auto &channel : gain) channel[i] = i < 2 ? int16_t(0) : int16_t(random.between(0, round % 2 ? 32767 : 3000));
    }
    const uint8_t *round5 = spot::round5_pattern[round & 7], *round6 = spot::round6_pattern[round & 7];
    using S = spot::ScalarLanes;
    spot::brighten<S>(lit, S::load(gain[0]), S::load(gain[1]), S::load(gain[2]), bytes(round5), bytes(round6));
    for(int i = 0; i < 8; ++i) {
      const uint16_t p = pixels[i], q = lit[i];
      if(i < 2) CHECK(p == q);
      CHECK((q >> 11) >= (p >> 11) && (q >> 5 & 63) >= (p >> 5 & 63) && (q & 31) >= (p & 31));
    }
#if BLIT3D_SPOT_NEON
    using N = spot::NeonLanes;
    spot::brighten<N>(pixels, N::load(gain[0]), N::load(gain[1]), N::load(gain[2]), N::load(round5), N::load(round6));
    CHECK(!std::memcmp(pixels, lit, sizeof(lit)));
#endif
  }
  // A factor of 2 on top of the surface's own light makes three times its shade, without a tint from rounding.
  using S = spot::ScalarLanes;
  uint16_t pixels[8];
  std::fill_n(pixels, 8, uint16_t(5 << 11 | 10 << 5 | 5));
  const auto twice = S::all(int16_t(4096));
  spot::brighten<S>(pixels, twice, twice, twice, S::all_bytes(0), S::all_bytes(0));
  CHECK((pixels[0] >> 11) == (pixels[0] & 31) && std::abs((pixels[0] >> 11) - 15) <= 1 && std::abs((pixels[0] >> 5 & 63) - 31) <= 1);
}

// The middle of a wider frame, as a guard band renders it, gets the same light and the same rounding pattern.
void a_guard_band_does_not_change_the_light() {
  constexpr int guard = 16, wide_width = small_width + 2 * guard, wide_height = small_height + 3 * guard / 2;
  constexpr int left = guard, top = 3 * guard / 4;
  using Large = spot::Lights<wide_width, wide_height>;
  const auto small = std::make_unique<Small>();
  const auto large = std::make_unique<Large>();
  Random random{11};
  size_t different = 0, lit = 0;
  for(int round = 0; round < 24; ++round) {
    sdk::Camera3DValue camera;
    camera.target = {random.between(-1, 1), random.between(-1, 1), 3};
    const TestView view(camera);
    float matrix[16];
    std::copy(std::begin(view.matrix), std::end(view.matrix), matrix);
    for(int i = 0; i < 16; i += 4) {
      matrix[i] *= float(small_width) / float(wide_width);
      matrix[i + 1] *= float(small_height) / float(wide_height);
    }
    small->count = large->count = 0;
    for(int i = 0; i < 2; ++i) {
      sdk::SpotLight3DValue light;
      light.position = {random.between(-2, 2), random.between(-2, 2), random.between(-7, 0)};
      light.direction = {random.between(-.5f, .5f), random.between(-.5f, .5f), 1};
      light.angle = random.between(20, 100);
      const bool seen = spot::prepare<small_width, small_height>(light, spot::View(view.matrix, camera.near_plane, small_width, small_height), 2, *small);
      CHECK((spot::prepare<wide_width, wide_height>(light, spot::View(matrix, camera.near_plane, wide_width, wide_height), 2, *large)) || !seen);
    }
    Pixels pixels(small_width * small_height), depth(pixels.size()), wide_pixels(wide_width * wide_height), wide_depth(wide_pixels.size(), 600);
    for(auto &d : depth) d = uint16_t(3276.6f / random.between(3, 9));
    for(auto &p : pixels) p = uint16_t(random.between(0, 65535));
    const Pixels before = pixels;
    const auto place = [&](int x, int y) { return size_t((y + top) * wide_width + x + left); };
    for(int y = 0; y < small_height; ++y) for(int x = 0; x < small_width; ++x) {
      wide_pixels[place(x, y)] = pixels[size_t(y * small_width + x)];
      wide_depth[place(x, y)] = depth[size_t(y * small_width + x)];
    }
    // Any split into bands.
    for(int y = 0, rows = 1 + round % 7; y < small_height; y += rows) {
      rows = std::min(rows, small_height - y);
      spot::light_band<small_width, small_height>(pixels.data() + y * small_width, depth.data() + y * small_width, y, rows, *small);
    }
    spot::light_band<wide_width, wide_height>(wide_pixels.data(), wide_depth.data(), 0, wide_height, *large);
    for(int y = 0; y < small_height; ++y) for(int x = 0; x < small_width; ++x) {
      const uint16_t a = pixels[size_t(y * small_width + x)], b = wide_pixels[place(x, y)];
      // The two cameras round their field of view differently, which can move a brightness across one step.
      CHECK(std::abs((a >> 11) - (b >> 11)) <= 1 && std::abs((a >> 5 & 63) - (b >> 5 & 63)) <= 1 && std::abs((a & 31) - (b & 31)) <= 1);
      different += a != b;
      lit += a != before[size_t(y * small_width + x)];
    }
  }
  CHECK(lit > 20000 && different * 200 < lit);
}

// ---------------------------------------------------------------- the real renderer

Pixels bricks(int size) {
  Pixels result(size_t(size) * size_t(size));
  for(int y = 0; y < size; ++y) for(int x = 0; x < size; ++x) {
    const int row = y * 8 / size, shifted = (x + (row & 1) * size / 8) % size;
    const bool mortar = y % (size / 8) < 1 || shifted % (size / 4) < 1;
    const int tone = mortar ? 9 : 20 + (row * 7 + shifted * 4 / size * 5) % 7;
    result[size_t(y * size + x)] = uint16_t(tone | (tone * 3 / 2) << 5 | (tone * 5 / 8) << 11);
  }
  return result;
}

struct Stage {
  sdk::Error3D error{};
  std::unique_ptr<sdk::Renderer3D> renderer;
  int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
  Pixels storage = Pixels(size_t(width) * size_t(height));
  blit::Surface surface{reinterpret_cast<uint8_t *>(storage.data()), blit::PixelFormat::RGB565, blit::Size(width, height)};
  sdk::Texture3D brick, plain;
  std::vector<sdk::Instance3D> instances;
  std::vector<sdk::Billboard3D> billboards;
  sdk::Camera3DValue camera;

  Stage(float ambient = .65f, float sun = .5f) {
    sdk::Config3D config;
    config.mipmaps = true;
    config.clear_color = {0, 0, 24};
    renderer = sdk::Renderer3D::create(config, error);
    CHECK(renderer);
    OK(renderer->set_ambient(ambient, error));
    OK(renderer->set_directional_light({.3f, -.8f, .5f}, {255, 255, 255}, sun, error));
    const auto pixels = bricks(64);
    brick = renderer->create_texture({pixels.data(), 64, 64, nullptr}, error);
    CHECK(brick);
    const Pixels white(64, 0xffff);
    plain = renderer->create_texture({white.data(), 8, 8, nullptr}, error);
    CHECK(plain);
    look({0, 0, -4}, {0, 0, 0});
  }
  // The picture of the screen's camera; a build with a guard band shows it in the middle of a larger one.
  void look(sdk::Vec3D from, sdk::Vec3D at, float fov = 60) {
    camera.position = from;
    camera.target = at;
    camera.fov_degrees = fov;
    camera.far_plane = 60;
    const int scale = sdk::Renderer3D::output_scale();
    OK(renderer->set_camera(sdk::guard_band_camera3d(camera, sdk::Renderer3D::screen_width() / scale, sdk::Renderer3D::screen_height() / scale, width, height), error));
  }
  // A flat rectangle of `cells` x `cells` squares; the corner at `origin`, and the normal from edge_u x edge_v.
  void rectangle(sdk::Vec3D origin, sdk::Vec3D edge_u, sdk::Vec3D edge_v, int cells, sdk::Texture3D texture, float repeat = 1, sdk::Color3D tint = {}) {
    std::vector<sdk::Vertex3D> vertices;
    std::vector<uint32_t> indices;
    sdk::Vec3D normal = sdk::vec3d_cross(edge_u, edge_v);
    CHECK(sdk::vec3d_normalize(normal));
    for(int j = 0; j <= cells; ++j) for(int i = 0; i <= cells; ++i) {
      const float u = float(i) / float(cells), v = float(j) / float(cells);
      sdk::Vertex3D vertex;
      vertex.position = {origin.x + edge_u.x * u + edge_v.x * v, origin.y + edge_u.y * u + edge_v.y * v, origin.z + edge_u.z * u + edge_v.z * v};
      vertex.normal = normal;
      vertex.u = u * repeat;
      vertex.v = v * repeat;
      vertices.push_back(vertex);
    }
    const uint32_t stride = uint32_t(cells + 1);
    for(uint32_t j = 0; j < uint32_t(cells); ++j) for(uint32_t i = 0; i < uint32_t(cells); ++i) {
      const uint32_t a = j * stride + i;
      for(const uint32_t index : {a, a + 1, a + stride + 1, a, a + stride + 1, a + stride}) indices.push_back(index);
    }
    sdk::Mesh3DView view;
    view.vertices = vertices.data();
    view.vertex_count = vertices.size();
    view.indices = indices.data();
    view.index_count = indices.size();
    const auto mesh = renderer->create_mesh(view, error);
    CHECK(mesh);
    const auto instance = renderer->create_instance(mesh, texture, error);
    CHECK(instance);
    OK(renderer->set_material(instance, texture, tint, error));
    instances.push_back(instance);
  }
  void wall(int cells, sdk::Texture3D texture = {}, float repeat = 1) { rectangle({-6, -6, 0}, {0, 12, 0}, {12, 0, 0}, cells, texture, repeat); }
  void shine(const sdk::SpotLight3DValue &light, uint8_t slot = 0) { OK(renderer->set_spot_light(slot, light, error)); }
  void darken(uint8_t slot = 0) {
    sdk::SpotLight3DValue off;
    off.intensity = 0;
    shine(off, slot);
  }
  const Pixels &draw() {
    const auto before = test_support::allocations;
    OK(renderer->render_scene(surface, instances.data(), instances.size(), billboards.data(), billboards.size(), error));
    CHECK(test_support::allocations == before);
    return storage;
  }
  // The place on the wall z = 0 under a pixel, for a camera that looks straight at it.
  sdk::Vec3D on_wall(int x, int y) const {
    const int scale = sdk::Renderer3D::output_scale();
    const float slope = std::tan(camera.fov_degrees * pi / 360.0f) / (float(sdk::Renderer3D::screen_height() / scale) / 2);
    const float away = -camera.position.z;
    return {camera.position.x + (float(x) + .5f - float(width) / 2) * slope * away * right_sign(),
            camera.position.y + (float(height) / 2 - float(y) - .5f) * slope * away, 0};
  }
  float right_sign() const {
    sdk::Vec3D forward, right, up;
    CHECK(sdk::camera_basis3d(camera, forward, right, up));
    return right.x;
  }
};

sdk::SpotLight3DValue flashlight(sdk::Vec3D position = {0, 0, -3}, sdk::Vec3D direction = {0, 0, 1}) {
  sdk::SpotLight3DValue light;
  light.position = position;
  light.direction = direction;
  light.softness = .2f;
  return light;
}
int brightness(uint16_t p) { return (p & 31) * 2 + (p >> 5 & 63) + (p >> 11) * 2; }

void a_wall_of_two_triangles_shows_a_round_pool() {
  std::array<Pixels, 2> pictures;
  for(int detail = 0; detail < 2; ++detail) {
    Stage stage;
    stage.wall(detail ? 24 : 1);
    // Without shading both walls start from the same grey.
    auto &error = stage.error;
    OK(stage.renderer->set_render_options(stage.instances[0], {sdk::LightingMode3D::Unlit}, error));
    OK(stage.renderer->set_material(stage.instances[0], {}, {90, 90, 90}, error));
    const Pixels dark = stage.draw();
    const auto light = flashlight({.5f, -.25f, -3});
    stage.shine(light);
    const Pixels lit = stage.draw();
    // 40 degrees at 3 metres.
    const float radius = 3 * std::tan(20 * pi / 180);
    size_t inside = 0;
    for(int y = 0; y < stage.height; ++y) for(int x = 0; x < stage.width; ++x) {
      const size_t i = size_t(y * stage.width + x);
      const auto p = stage.on_wall(x, y);
      const float from_centre = std::hypot(p.x - light.position.x, p.y - light.position.y);
      if(from_centre > radius + .02f) CHECK(lit[i] == dark[i]);
      if(from_centre < radius * .9f) {
        CHECK(brightness(lit[i]) > brightness(dark[i]));
        ++inside;
      }
    }
    CHECK(inside > 1000);
    pictures[size_t(detail)] = lit;
  }
  // The pool does not depend on how finely the wall is divided, apart from rounding of its depth.
  size_t different = 0;
  for(size_t i = 0; i < pictures[0].size(); ++i) {
    CHECK(std::abs(brightness(pictures[0][i]) - brightness(pictures[1][i])) <= 6);
    different += pictures[0][i] != pictures[1][i];
  }
  CHECK(different * 50 < pictures[0].size());
}

void light_stops_at_its_range_and_never_shines_backward() {
  Stage stage;
  stage.wall(1, stage.brick, 4);
  const Pixels dark = stage.draw();
  auto light = flashlight();
  light.range = 2.95f;
  stage.shine(light);
  CHECK(stage.draw() == dark);
  light.range = 3.5f;
  stage.shine(light);
  CHECK(stage.draw() != dark);
  light.direction = {0, 0, -1};
  light.range = 50;
  stage.shine(light);
  CHECK(stage.draw() == dark);
  // Past the far side of the wall, shining away from the camera.
  stage.shine(flashlight({0, 0, 1}));
  CHECK(stage.draw() == dark);
  // Turned past the edge of the picture.
  stage.shine(flashlight({0, 0, -3}, {5, 0, .5f}));
  CHECK(stage.draw() == dark);
}

void a_scene_without_spot_lights_keeps_its_pixels() {
  Stage stage;
  stage.wall(3, stage.brick, 4);
  const Pixels untouched = stage.draw();
  for(uint8_t slot = 0; slot < sdk::max_spot_lights3d; ++slot) stage.darken(slot);
  CHECK(stage.draw() == untouched);
  stage.shine(flashlight(), 3);
  CHECK(stage.draw() != untouched);
  stage.darken(3);
  CHECK(stage.draw() == untouched);
}

void a_moving_light_moves_its_pool() {
  Stage stage;
  stage.wall(1);
  const Pixels dark = stage.draw();
  const auto centre = [&](const Pixels &lit) {
    double x_sum = 0, y_sum = 0, count = 0;
    for(int y = 0; y < stage.height; ++y) for(int x = 0; x < stage.width; ++x) {
      const size_t i = size_t(y * stage.width + x);
      const double more = brightness(lit[i]) - brightness(dark[i]);
      const auto p = stage.on_wall(x, y);
      x_sum += more * double(p.x);
      y_sum += more * double(p.y);
      count += more;
    }
    CHECK(count > 0);
    return std::array<double, 2>{x_sum / count, y_sum / count};
  };
  const auto before = test_support::allocations;
  for(const float x : {-1.0f, 0.0f, .7f}) {
    stage.shine(flashlight({x, x / 2, -3}));
    CHECK(test_support::allocations == before || x != -1.0f);
    const auto found = centre(stage.draw());
    CHECK(std::fabs(found[0] - double(x)) < .05 && std::fabs(found[1] - double(x / 2)) < .05);
  }
  // Turning the lamp moves the pool too: 1 across for 3 ahead. The far side of a slanted pool is longer.
  stage.shine(flashlight({-1, 0, -3}, {1, 0, 3}));
  const auto turned = centre(stage.draw());
  CHECK(turned[0] > 0 && turned[0] < .2 && std::fabs(turned[1]) < .05);
}

// The renderer draws in bands, on one or two lanes. Lighting its finished picture in one piece must match.
void bands_and_lanes_do_not_show() {
  constexpr int width = BLIT3D_TEST_WIDTH, height = BLIT3D_TEST_HEIGHT;
  Stage stage;
  auto &error = stage.error;
  OK(stage.renderer->set_depth_capture(true, error));
  stage.rectangle({-6, -1, -6}, {0, 0, 14}, {12, 0, 0}, 1, stage.brick, 6);
  stage.rectangle({-6, -1, 3}, {0, 6, 0}, {12, 0, 0}, 2, stage.brick, 6);
  stage.look({0, .4f, -4}, {0, -.2f, 0});
  Pixels whole = stage.draw();
  const auto lights = std::make_unique<spot::Lights<width, height>>();
  const TestView frame(stage.camera);
  sdk::SpotLight3DValue values[3] = {flashlight({0, .3f, -4}, {.1f, -.1f, 1}), flashlight({1, 2, 1}, {0, -1, .2f}), flashlight({-1, 2, 2}, {0, -1, .4f})};
  values[1].color = {255, 60, 20};
  values[1].angle = 80;
  values[2].color = {40, 90, 255};
  // The matrix of the camera the stage really used.
  const auto wide = sdk::guard_band_camera3d(stage.camera, sdk::Renderer3D::screen_width() / sdk::Renderer3D::output_scale(),
                                             sdk::Renderer3D::screen_height() / sdk::Renderer3D::output_scale(), width, height);
  sdk::Vec3D forward, right, up;
  CHECK(sdk::camera_basis3d(wide, forward, right, up));
  const float scale = 1 / std::tan(wide.fov_degrees * pi / 360), aspect = float(width) / float(height);
  float matrix[16]{};
  const auto row = [&](int index, sdk::Vec3D axis, float size) {
    matrix[index] = axis.x * size;
    matrix[index + 4] = axis.y * size;
    matrix[index + 8] = axis.z * size;
    matrix[index + 12] = -float(sdk::vec3d_dot(axis, wide.position)) * size;
  };
  row(0, right, scale / aspect);
  row(1, up, scale);
  row(3, forward, 1);
  for(uint8_t i = 0; i < 3; ++i) {
    stage.shine(values[i], i);
    CHECK((spot::prepare<width, height>(values[i], spot::View(matrix, wide.near_plane, width, height), spot::gain_for(.65f, .5f), *lights)));
  }
  const auto swap = [](uint16_t p) { return uint16_t(p << 11 | (p & 0x7e0) | p >> 11); };
  for(auto &p : whole) p = swap(p);
  spot::light_band<width, height>(whole.data(), stage.renderer->depth_capture(), 0, height, *lights);
  for(auto &p : whole) p = swap(p);
  const Pixels &drawn = stage.draw();
  size_t different = 0;
  for(size_t i = 0; i < drawn.size(); ++i) {
    // The renderer builds its matrix with faster arithmetic, which may round a few pixels the other way.
    CHECK(std::abs(brightness(drawn[i]) - brightness(whole[i])) <= 5);
    different += drawn[i] != whole[i];
  }
  CHECK(different * 200 < drawn.size());
}

void reused_bands_follow_the_light() {
  std::vector<Pixels> expected, pictures;
  const auto path = [](Stage &stage, std::vector<Pixels> &result) {
    stage.wall(1, stage.brick, 4);
    for(const float y : {0.f, 0.f, 0.f, 0.f, 1.2f, 1.2f, 1.2f, 1.2f, 9.f, 9.f, 9.f, 9.f}) {
      if(y < 9) stage.shine(flashlight({0, y, -2}));
      else stage.darken();
      result.push_back(stage.draw());
    }
  };
  // One renderer may exist at a time.
  {
    Stage fresh;
    path(fresh, expected);
  }
  Stage reusing;
  auto &error = reusing.error;
  OK(reusing.renderer->set_band_reuse(true, error));
  path(reusing, pictures);
  CHECK(pictures == expected);
  CHECK(reusing.renderer->stats().reused_bands > 0);
}

void see_through_billboards_take_the_light_at_their_centre() {
  Stage stage(.3f, .2f);
  const auto card = stage.renderer->create_billboard(stage.plain, stage.error);
  CHECK(card);
  sdk::Billboard3DValue value;
  value.mode = sdk::BillboardMode3D::Fixed;
  value.pivot_y = .5f;
  value.blend = sdk::BillboardBlend3D::Alpha;
  value.opacity = 128;
  stage.billboards = {card};
  for(const bool lit : {true, false}) {
    value.lit = lit;
    auto &error = stage.error;
    OK(stage.renderer->set_billboard(card, sdk::Affine3D{}, value, error));
    stage.darken();
    const Pixels dark = stage.draw();
    stage.shine(flashlight());
    CHECK((stage.draw() != dark) == lit);
  }
}

void bad_values_are_refused_and_change_nothing() {
  Stage stage;
  stage.wall(1);
  stage.shine(flashlight());
  const Pixels expected = stage.draw();
  const float nothing = std::nanf("");
  const auto refused = [&](uint8_t slot, auto change) {
    auto light = flashlight({1, 1, -2});
    change(light);
    CHECK(!stage.renderer->set_spot_light(slot, light, stage.error));
    CHECK(stage.error == sdk::Error3D::InvalidLight);
  };
  refused(sdk::max_spot_lights3d, [](auto &) {});
  refused(0, [](auto &light) { light.direction = {}; });
  refused(0, [&](auto &light) { light.position.x = nothing; });
  for(const float range : {0.f, -1.f, nothing}) refused(0, [&](auto &light) { light.range = range; });
  for(const float intensity : {-1.f, 1001.f, nothing}) refused(0, [&](auto &light) { light.intensity = intensity; });
  for(const float angle : {.5f, 161.f, nothing}) refused(0, [&](auto &light) { light.angle = angle; });
  for(const float softness : {-.1f, 1.1f, nothing}) refused(0, [&](auto &light) { light.softness = softness; });
  CHECK(stage.draw() == expected);
}

// ---------------------------------------------------------------- pictures

void save(const Stage &stage, const std::string &name) {
  if(FILE *out = std::fopen((name + ".ppm").c_str(), "wb")) {
    std::fprintf(out, "P6\n%d %d\n255\n", stage.width, stage.height);
    for(const uint16_t p : stage.storage) {
      const uint8_t rgb[3] = {uint8_t((p & 31) * 255 / 31), uint8_t((p >> 5 & 63) * 255 / 63), uint8_t((p >> 11) * 255 / 31)};
      std::fwrite(rgb, 1, 3, out);
    }
    std::fclose(out);
  }
}
template<class Build>
void picture(const std::string &name, float ambient, float sun, Build build) {
  Stage stage(ambient, sun);
  build(stage, false);
  stage.draw();
  save(stage, name + "-off");
  build(stage, true);
  stage.draw();
  save(stage, name);
}
void room(Stage &stage) {
  stage.rectangle({-4, 0, -8}, {0, 0, 20}, {8, 0, 0}, 1, stage.brick, 5, {170, 180, 200});
  stage.rectangle({-4, 0, 12}, {0, 4, 0}, {8, 0, 0}, 1, stage.brick, 4);
  stage.rectangle({-4, 0, -8}, {0, 4, 0}, {0, 0, 20}, 1, stage.brick, 6);
  stage.rectangle({4, 0, 12}, {0, 4, 0}, {0, 0, -20}, 1, stage.brick, 6);
  stage.rectangle({-1.9f, 0, 4}, {0, 1.2f, 0}, {1.2f, 0, 0}, 1, {}, 1, {190, 120, 60});
  stage.rectangle({-.7f, 0, 4}, {0, 1.2f, 0}, {0, 0, 1.2f}, 1, {}, 1, {190, 120, 60});
}
void pictures(const std::string &prefix) {
  const struct { const char *name; float ambient, sun; } moods[] = {{"day", .65f, .6f}, {"dusk", .65f, .25f}, {"night", .8f, .05f}, {"cave", 1.6f, 0}, {"black", .2f, 0}};
  for(const auto &mood : moods) {
    picture(prefix + "wall-" + mood.name, mood.ambient, mood.sun, [](Stage &stage, bool on) {
      if(!on) stage.wall(1, stage.brick, 5);
      else {
        auto light = flashlight({.3f, -.3f, -4});
        light.softness = .5f;
        light.intensity = 1;
        stage.shine(light);
      }
    });
    picture(prefix + "corridor-" + mood.name, mood.ambient, mood.sun, [](Stage &stage, bool on) {
      if(!on) {
        room(stage);
        stage.look({1, 1.6f, -5}, {.2f, 1.1f, 4});
      } else {
        auto light = flashlight({1.2f, 1.4f, -5}, {-.12f, -.07f, 1});
        light.range = 16;
        light.softness = .6f;
        light.color = {255, 244, 214};
        stage.shine(light);
      }
    });
    picture(prefix + "floor-" + mood.name, mood.ambient, mood.sun, [](Stage &stage, bool on) {
      if(!on) {
        room(stage);
        stage.look({0, 2.2f, -4}, {0, .4f, 3});
      } else {
        auto light = flashlight({.4f, 3.6f, 2}, {0, -1, 0});
        light.angle = 64;
        light.range = 7;
        light.softness = .5f;
        light.color = {255, 196, 110};
        stage.shine(light);
      }
    });
    picture(prefix + "grazing-" + mood.name, mood.ambient, mood.sun, [](Stage &stage, bool on) {
      if(!on) {
        stage.rectangle({-1, -3, -6}, {0, 6, 0}, {0, 0, 30}, 1, stage.brick, 8);
        stage.look({-.3f, 0, -6}, {-.6f, 0, 2});
      } else {
        auto light = flashlight({-.1f, .2f, -6}, {-.14f, 0, 1});
        light.range = 18;
        stage.shine(light);
      }
    });
  }
}

// The screen's part of a picture, as one number. Flat shading, because smooth shading itself changes with the number
// of bands.
void checksum() {
  Stage stage;
  auto &error = stage.error;
  room(stage);
  for(const auto instance : stage.instances) OK(stage.renderer->set_render_options(instance, {sdk::LightingMode3D::Flat}, error));
  stage.look({1, 1.6f, -5}, {.2f, 1.1f, 4});
  const int scale = sdk::Renderer3D::output_scale(), width = sdk::Renderer3D::screen_width() / scale, height = sdk::Renderer3D::screen_height() / scale;
  for(const bool lit : {false, true}) {
    if(lit) {
      stage.shine(flashlight({1.2f, 1.4f, -5}, {-.12f, -.07f, 1}));
      auto lamp = flashlight({.4f, 3.6f, 2}, {0, -1, 0});
      lamp.color = {255, 120, 60};
      lamp.angle = 90;
      stage.shine(lamp, 2);
    }
    const Pixels &drawn = stage.draw();
    uint64_t hash = UINT64_C(0xcbf29ce484222325);
    for(int y = 0; y < height; ++y) for(int x = 0; x < width; ++x) {
      hash ^= drawn[size_t((y + (stage.height - height) / 2) * stage.width + x + (stage.width - width) / 2)];
      hash *= UINT64_C(0x100000001b3);
    }
    std::printf("%s %016llx\n", lit ? "lit" : "unlit", static_cast<unsigned long long>(hash));
  }
}
}

int main(int argc, char **argv) {
  if(argc > 2 && !std::strcmp(argv[1], "--pictures")) {
    pictures(argv[2]);
    return 0;
  }
  if(argc > 1 && !std::strcmp(argv[1], "--checksum")) {
    checksum();
    return 0;
  }
  the_pass_lights_exactly_the_described_cone();
  brightening_keeps_unlit_pixels_and_scales_lit_ones();
  a_guard_band_does_not_change_the_light();
  a_wall_of_two_triangles_shows_a_round_pool();
  light_stops_at_its_range_and_never_shines_backward();
  a_scene_without_spot_lights_keeps_its_pixels();
  a_moving_light_moves_its_pool();
  bands_and_lanes_do_not_show();
  reused_bands_follow_the_light();
  see_through_billboards_take_the_light_at_their_centre();
  bad_values_are_refused_and_change_nothing();
}
