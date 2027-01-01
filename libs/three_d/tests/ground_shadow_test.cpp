#include "detail/ground_shadow.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {
using namespace sdk::shadow_detail;

[[noreturn]] void fail(const char *expression, int line) {
  std::fprintf(stderr, "ground_shadow_test.cpp:%d: %s\n", line, expression);
  std::exit(1);
}
#define CHECK(x) do { if(!(x)) fail(#x, __LINE__); } while(false)

constexpr int width = 160, height = 120, bands = 4, rows = height / bands;
constexpr float unit = 1.0f / 1000;
using TestCaster = Caster<width, height, bands>;
using Image = std::vector<uint8_t>;
using Corner = std::array<int16_t, 3>;
using Vec = std::array<double, 3>;

struct Model {
  std::vector<Corner> vertices;
  std::vector<uint32_t> indices;

  // Faces do not share vertices, as where UVs or normals differ, so the geometry has to weld them.
  void quad(Corner a, Corner b, Corner c, Corner d) {
    const auto base = uint32_t(vertices.size());
    vertices.insert(vertices.end(), {a, b, c, d});
    indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
  }
  void box(Corner low, Corner high, bool bottom = true) {
    const auto at = [&](int x, int y, int z) {
      return Corner{x ? high[0] : low[0], y ? high[1] : low[1], z ? high[2] : low[2]};
    };
    quad(at(0, 1, 0), at(0, 1, 1), at(1, 1, 1), at(1, 1, 0));
    if(bottom) quad(at(0, 0, 0), at(1, 0, 0), at(1, 0, 1), at(0, 0, 1));
    quad(at(0, 0, 0), at(0, 1, 0), at(1, 1, 0), at(1, 0, 0));
    quad(at(0, 0, 1), at(1, 0, 1), at(1, 1, 1), at(0, 1, 1));
    quad(at(0, 0, 0), at(0, 0, 1), at(0, 1, 1), at(0, 1, 0));
    quad(at(1, 0, 0), at(1, 1, 0), at(1, 1, 1), at(1, 0, 1));
  }
  void reverse() {
    for(size_t i = 0; i < indices.size(); i += 3) std::swap(indices[i], indices[i + 1]);
  }
  Geometry geometry(bool posed = false) const {
    Geometry result;
    CHECK(result.build([&](uint32_t i) { return vertices[i]; }, uint32_t(vertices.size()), indices.data(), uint32_t(indices.size()), posed));
    return result;
  }
};

// A closed ring with a bumpy, concave outline.
Model ring() {
  Model model;
  constexpr int around = 14, across = 7;
  const auto at = [=](int i, int j) {
    const double u = (i % around) * 6.283185307 / around, v = (j % across) * 6.283185307 / across;
    const double big = 700 + 120 * std::sin(3 * u), small = 220 + 60 * std::cos(2 * u + v);
    return Corner{int16_t(std::lround((big + small * std::cos(v)) * std::cos(u))), int16_t(std::lround(600 + small * std::sin(v) + 90 * std::sin(u))),
                  int16_t(std::lround((big + small * std::cos(v)) * std::sin(u)))};
  };
  for(int i = 0; i < around; ++i)
    for(int j = 0; j < across; ++j) model.quad(at(i, j), at(i, j + 1), at(i + 1, j + 1), at(i + 1, j));
  return model;
}

struct Setup {
  float world[16];
  float view_projection[16];
  Vec eye, forward, right, up;
  float near_plane = 0.1f;
  double focal = 1.5;
  Light light;
  View view;

  void place(float x, float y, float z, float yaw, float scale_x, float scale_y, float scale_z) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float m[16] = {c * scale_x, 0, -s * scale_x, 0, 0, scale_y, 0, 0, s * scale_z, 0, c * scale_z, 0, x, y, z, 1};
    std::copy(std::begin(m), std::end(m), world);
  }
  void look(Vec from, Vec to) {
    eye = from;
    forward = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    normalize(forward);
    right = cross(forward, Vec{0.01, 1, 0.02});
    normalize(right);
    up = cross(right, forward);
    const auto row = [&](int r, const Vec &axis, double scale) {
      for(int i = 0; i < 3; ++i) view_projection[i * 4 + r] = float(axis[i] * scale);
      view_projection[12 + r] = float(-(axis[0] * eye[0] + axis[1] * eye[1] + axis[2] * eye[2]) * scale);
    };
    row(0, right, focal * height / width);
    row(1, up, focal);
    row(2, forward, 1);
    row(3, forward, 1);
    CHECK(view.set(view_projection, light.plane_y, width, height, near_plane, 32766.0f * near_plane));
  }
  static Vec cross(const Vec &a, const Vec &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
  }
  static void normalize(Vec &v) {
    const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for(double &part : v) part /= length;
  }
};

struct Result {
  Image image = Image(width * height);
  uint32_t faces = 0;
};

Result draw(const Surface &surface, const Geometry &geometry, const Setup &setup) {
  TestCaster caster;
  CHECK(caster.reserve(geometry));
  caster.project(surface, setup.world, unit, setup.light);
  const uint32_t touched = caster.prepare(setup.view);
  Result result;
  result.faces = caster.face_count();
  for(int band = 0; band < bands; ++band) {
    TestCaster::BandMask mask;
    // Every face, not only those of the touched bands: a band that is left out must stay empty.
    caster.draw(mask, band, setup.view);
    for(int y = 0; y < rows; ++y)
      for(int x = 0; x < width; ++x)
        if(mask.covers(x, y)) {
          CHECK(touched >> band & 1u);
          result.image[size_t(band * rows + y) * width + x] = 1;
        }
  }
  return result;
}

Result draw_all_faces(const Geometry &geometry, const Setup &setup) {
  Surface surface = geometry.surface();
  std::vector<Part> parts(surface.parts, surface.parts + surface.part_count);
  for(Part &part : parts) part.whole = true;
  surface.parts = parts.data();
  return draw(surface, geometry, setup);
}

// A source triangle moved along the light to the plane, keeping its heights above the plane.
struct Flat {
  std::array<double, 2> at[3];
  double height[3];
};

// Whether a screen position sees ground that one of the triangles shades, in doubles.
bool reference(const std::vector<Flat> &triangles, const Setup &setup, double x, double y) {
  const double sx = (x / width * 2 - 1) * width / (setup.focal * height), sy = (1 - y / height * 2) / setup.focal;
  Vec ray;
  for(int i = 0; i < 3; ++i) ray[i] = setup.forward[i] + setup.right[i] * sx + setup.up[i] * sy;
  const double depth = (double(setup.light.plane_y) - setup.eye[1]) / ray[1];
  if(!(depth >= double(setup.near_plane))) return false;
  const double px = setup.eye[0] + ray[0] * depth, pz = setup.eye[2] + ray[2] * depth;
  for(const Flat &triangle : triangles) {
    double area[3], total = 0, hit = 0;
    for(int k = 0; k < 3; ++k) {
      const auto &a = triangle.at[(k + 1) % 3], &b = triangle.at[(k + 2) % 3];
      area[k] = (a[0] - px) * (b[1] - pz) - (a[1] - pz) * (b[0] - px);
      total += area[k];
    }
    if(total == 0 || area[0] * total < 0 || area[1] * total < 0 || area[2] * total < 0) continue;
    for(int k = 0; k < 3; ++k) hit += area[k] / total * triangle.height[k];
    if(hit >= 0) return true;
  }
  return false;
}

void compare_with_reference(const Model &model, const Setup &setup, const Image &image) {
  std::vector<Flat> triangles(model.indices.size() / 3);
  for(size_t i = 0; i < model.indices.size(); ++i) {
    Vec world{};
    for(int r = 0; r < 3; ++r) {
      world[r] = double(setup.world[12 + r]);
      for(int k = 0; k < 3; ++k) world[r] += double(setup.world[k * 4 + r]) * model.vertices[model.indices[i]][k] * double(unit);
    }
    const double above = world[1] - double(setup.light.plane_y);
    triangles[i / 3].height[i % 3] = above;
    triangles[i / 3].at[i % 3] = {world[0] - above * double(setup.light.slope_x), world[2] - above * double(setup.light.slope_z)};
  }
  for(int y = 0; y < height; ++y)
    for(int x = y % 3; x < width; x += 3) {
      // Skip centres within a fiftieth of a pixel of the outline, where rounding may decide.
      const bool expected = reference(triangles, setup, x + 0.5, y + 0.5);
      bool clear = true;
      for(const auto &offset : {std::array<double, 2>{0.02, 0.02}, {-0.02, 0.02}, {0.02, -0.02}, {-0.02, -0.02}})
        clear = clear && reference(triangles, setup, x + 0.5 + offset[0], y + 0.5 + offset[1]) == expected;
      if(clear) CHECK(bool(image[size_t(y) * width + x]) == expected);
    }
}

struct Random {
  std::mt19937 engine{20260101};
  float operator()(float low, float high) { return low + (high - low) * float(engine() >> 8) / float(1 << 24); }
};

struct Totals {
  size_t kept = 0, all = 0, pixels = 0;
};

// Half the faces must cover exactly what all of them cover, for any light, pose and camera.
Totals sweep(const Model &model, int cases, float low_y, float high_y, bool mirror, float eye_height, int referenced = 3) {
  const Geometry geometry = model.geometry();
  Random random;
  Totals totals;
  for(int i = 0; i < cases; ++i) {
    Setup setup;
    setup.light = {random(-2.5f, 2.5f), random(-2.5f, 2.5f), 0.25f};
    setup.place(random(-1, 1), 0.25f + random(low_y, high_y), random(-1, 1), random(0, 6.28f), random(0.4f, 1.6f) * (mirror ? -1.0f : 1.0f),
                random(0.4f, 1.6f), random(0.4f, 1.6f));
    setup.look({double(random(-3, 3)), 0.25 + double(random(0.2f, 1) * eye_height), double(random(-4, 4))},
               {double(random(-1, 1)), 0, double(random(-1, 1))});
    const Result half = draw(geometry.surface(), geometry, setup), all = draw_all_faces(geometry, setup);
    CHECK(half.image == all.image);
    if(i < referenced) compare_with_reference(model, setup, half.image);
    totals.kept += half.faces;
    totals.all += all.faces;
    for(uint8_t pixel : all.image) totals.pixels += pixel;
  }
  // An empty comparison would prove nothing.
  CHECK(totals.pixels > size_t(cases) * 100);
  return totals;
}

void closed_meshes_need_half_their_faces() {
  Model box, reversed, many;
  box.box({-500, 0, -400}, {500, 900, 400});
  reversed = box;
  reversed.reverse();
  for(int i = 0; i < 6; ++i) {
    const auto x = int16_t(-900 + i * 330);
    many.box({x, 0, -200}, {int16_t(x + 200), 90, 0});
    many.box({int16_t(x - 50), 90, -250}, {int16_t(x + 250), 800, 50});
  }
  for(const Model *model : {&box, &reversed, &many})
    for(bool mirror : {false, true}) {
      const Totals totals = sweep(*model, 120, 0, 1, mirror, 4);
      CHECK(totals.kept * 100 < totals.all * 60);
    }
  const Totals totals = sweep(ring(), 90, 0, 1, false, 4);
  CHECK(totals.kept * 100 < totals.all * 65);
  sweep(ring(), 90, 0, 1, true, 4);
}

void open_meshes_keep_what_their_openings_need() {
  Model open;
  open.box({-500, 0, -400}, {500, 900, 400}, false);
  const Totals below = sweep(open, 120, 0, 1, false, 4);
  CHECK(below.kept * 100 < below.all * 75);
  sweep(open, 120, 0, 1, true, 4);

  // With a missing wall, the answer depends on the light, and some lights need every face.
  Model wall = open;
  wall.indices.resize(wall.indices.size() - 6);
  sweep(wall, 120, 0, 1, false, 4);

  // One-sided cards, facing the light and facing away.
  Model card;
  card.quad({-500, 700, -400}, {-500, 700, 400}, {500, 700, 400}, {500, 700, -400});
  sweep(card, 100, 0, 1, false, 4);
  card.reverse();
  sweep(card, 100, 0, 1, false, 4);

  // A strip that faces the light at one end and away from it at the other.
  Model curl;
  for(int i = 0; i < 12; ++i) {
    const auto at = [](int step, int16_t z) {
      const double angle = step * 0.4;
      return Corner{int16_t(std::lround(600 * std::cos(angle))), int16_t(std::lround(700 + 600 * std::sin(angle))), z};
    };
    curl.quad(at(i, -300), at(i, 300), at(i + 1, 300), at(i + 1, -300));
  }
  sweep(curl, 120, 0, 1, false, 4);

  // Inconsistent winding and an edge with three faces.
  Model broken = open;
  std::swap(broken.indices[0], broken.indices[1]);
  broken.quad({-500, 900, -400}, {500, 900, 400}, {800, 1500, 400}, {-800, 1500, -400});
  sweep(broken, 120, 0, 1, false, 4);
}

void clipped_meshes_lose_nothing() {
  Model box;
  box.box({-500, -450, -400}, {500, 450, 400});
  // Through the ground plane.
  sweep(box, 90, -0.3f, 0.3f, false, 4);
  sweep(ring(), 50, -0.8f, 0, false, 4);
  sweep(ring(), 50, -0.8f, 0, true, 4);
  // A camera just above the ground, inside the shadow or with the shadow running past it.
  sweep(box, 90, 0.5f, 1, false, 0.2f, 8);
  sweep(ring(), 90, -0.5f, 1, false, 0.2f, 8);
}

void skinning_that_splits_a_seam_draws_the_split_shape() {
  Model box;
  box.box({-500, 0, -400}, {500, 900, 400});
  Geometry geometry = box.geometry(true);
  CHECK(geometry.surface().vertex_count == 8);
  Setup setup;
  setup.light = {0.4f, 0.3f, 0};
  setup.place(0, 0, 0, 0.3f, 1, 1, 1);
  setup.look({1.5, 3, 2.5}, {0, 0, 0});

  // The whole box moves: still welded.
  for(Corner &vertex : box.vertices) vertex[1] = int16_t(vertex[1] + 200);
  geometry.repose(box.vertices[0].data());
  CHECK(geometry.surface().vertex_count == 8);
  const Result moved = draw(geometry.surface(), geometry, setup);
  CHECK(moved.faces < 12);
  compare_with_reference(box, setup, moved.image);

  // The lid lifts off, so the seams around it open.
  Model lifted = box;
  for(int i = 0; i < 4; ++i) lifted.vertices[i][0] = int16_t(lifted.vertices[i][0] + 700);
  geometry.repose(lifted.vertices[0].data());
  const Result split = draw(geometry.surface(), geometry, setup);
  CHECK(split.image != moved.image);
  compare_with_reference(lifted, setup, split.image);

  geometry.repose(box.vertices[0].data());
  CHECK(draw(geometry.surface(), geometry, setup).image == moved.image);
}

void shading_visits_ground_pixels_once() {
  constexpr int mask_rows = 4;
  using SmallMask = Mask<32, mask_rows>;
  SmallMask mask;
  const auto vertex = [](double x, double y) { return ScreenVertex{int32_t(x * screen_one), int32_t(y * screen_one), 0}; };
  const ScreenVertex corners[4] = {vertex(3, 9), vertex(29, 9), vertex(29, 11), vertex(3, 11)};
  constexpr int top = 8;
  const GroundDepth plane{uint32_t(2000) << 15, uint32_t(3) << 15, uint32_t(0) - (uint32_t(50) << 15)};
  const auto ground = [](int x, int y) { return 2000 + 3 * x - 50 * y; };
  for(uint16_t color : {uint16_t(0), uint16_t(0xf81f), uint16_t(0xa35c)})
    for(uint16_t weight : {uint16_t(0), uint16_t(17), uint16_t(63)})
      for(int offset : {0, 1, -1, 5, -5, 8, -8, 9, -9, 10, -10, 11, -11, 120, -400, -5000, 0x8000}) {
        // Two triangles, then the same ones again as if from a second caster.
        for(int repeat = 0; repeat < 2; ++repeat) {
          mask.fill(&corners[0], &corners[1], &corners[2], top);
          mask.fill(&corners[0], &corners[2], &corners[3], top);
        }
        uint16_t depth[32 * mask_rows], pixels[32 * mask_rows], original[32 * mask_rows];
        uint32_t seed = 12345u + uint32_t(offset);
        for(int i = 0; i < 32 * mask_rows; ++i) {
          depth[i] = offset == -5000 ? uint16_t(0) : uint16_t(ground(i % 32, top + i / 32) + offset);
          seed = seed * 1664525u + 1013904223u;
          original[i] = pixels[i] = uint16_t(seed >> 16);
        }
        mask.shade(depth, pixels, top, plane, {color, weight});
        for(int i = 0; i < 32 * mask_rows; ++i) {
          const int x = i % 32, y = top + i / 32, at = ground(x, y), stored = depth[i];
          const bool covered = x >= 3 && x < 29 && y >= 9 && y < 11;
          const bool hit = covered && stored > 0 && stored < 0x8000 && std::abs(stored - at) <= at / 256 + 4;
          const auto mix = [&](int shift, int limit) {
            return uint16_t((((original[i] >> shift) & limit) * (64 - weight) + ((color >> shift) & limit) * weight) / 64 << shift);
          };
          CHECK(pixels[i] == (hit ? uint16_t(mix(11, 31) | mix(5, 63) | mix(0, 31)) : original[i]));
        }
        // The mask is empty again.
        for(int y = 0; y < mask_rows; ++y)
          for(int x = 0; x < 32; ++x) CHECK(!mask.covers(x, y));
      }
}

void ground_depth_matches_every_position() {
  Random random;
  for(int i = 0; i < 200; ++i) {
    Setup setup;
    setup.light.plane_y = random(-3, 3);
    setup.near_plane = random(0.02f, 1);
    const float above = random(0.1f, 6) * (i % 4 ? 1.0f : -1.0f);
    setup.look({double(random(-20, 20)), double(setup.light.plane_y + above), double(random(-20, 20))},
               {double(random(-20, 20)), double(setup.light.plane_y - above * random(0, 1)), double(random(-20, 20))});
    for(int y = 0; y < height; y += 7)
      for(int x = 0; x < width; x += 7) {
        const double sx = ((x + 0.5) / width * 2 - 1) * width / (setup.focal * height), sy = (1 - (y + 0.5) / height * 2) / setup.focal;
        const double down = setup.forward[1] + setup.right[1] * sx + setup.up[1] * sy;
        const double distance = (double(setup.light.plane_y) - setup.eye[1]) / down;
        if(!(distance >= double(setup.near_plane))) continue;
        const uint32_t fixed = setup.view.depth.origin + uint32_t(x) * setup.view.depth.dx + uint32_t(y) * setup.view.depth.dy;
        CHECK(std::fabs(double(int32_t(fixed)) / 32768 - 32766.0 * double(setup.near_plane) / distance) < 1);
      }
  }
}
}

int main() {
  closed_meshes_need_half_their_faces();
  open_meshes_keep_what_their_openings_need();
  clipped_meshes_lose_nothing();
  skinning_that_splits_a_seam_draws_the_split_shape();
  shading_visits_ground_pixels_once();
  ground_depth_matches_every_position();
  std::puts("PASS: fewer shadow faces, the same shadow");
}
