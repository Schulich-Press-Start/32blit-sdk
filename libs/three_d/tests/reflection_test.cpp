// Shiny metal through the public renderer. Most checks compare frames with the exact mirror direction of
// each pixel, computed here from the ray and the surface, so they do not repeat the renderer's method.
//   blit_reflection_tests --pictures PREFIX   writes the built-in looks on three objects as PPM files
//   blit_reflection_tests --checksum          prints one number for frames; the same with any number of
//     lanes, and with NEON or BLIT3D_SCALAR_SPANS, but not with another compiler or processor
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "affine_3d.hpp"
#include "detail/effect_view.hpp"
#include "environment_3d.hpp"
#include "graphics/surface.hpp"
#include "reflection_shapes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)

using sdk::Color3D;
using sdk::Vec3D;
using reflection_shapes::Shape;
constexpr float radians = 3.14159265f / 180.0f;

struct Frame {
  std::vector<uint16_t> pixels, depth;
  bool operator==(const Frame &other) const { return pixels == other.pixels && depth == other.depth; }
};
// SDK RGB565: red in the low bits.
constexpr uint16_t pack(unsigned r, unsigned g, unsigned b) { return uint16_t(r >> 3 | (g >> 2) << 5 | (b >> 3) << 11); }
std::array<int, 3> channels(uint16_t pixel) { return {pixel & 31, pixel >> 5 & 63, pixel >> 11}; }
bool close(uint16_t a, std::array<double, 3> b, double steps) {
  const auto c = channels(a);
  for(int i = 0; i < 3; ++i) if(std::abs(c[size_t(i)] - b[size_t(i)]) > steps) return false;
  return true;
}

struct World {
  sdk::Error3D error{};
  std::unique_ptr<sdk::Renderer3D> renderer;
  const int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
  std::vector<uint16_t> storage = std::vector<uint16_t>(size_t(width) * size_t(height));
  blit::Surface surface{reinterpret_cast<uint8_t *>(storage.data()), blit::PixelFormat::RGB565, blit::Size(width, height)};
  sdk::Camera3DValue camera;

  explicit World(bool mipmaps = false) {
    sdk::Config3D config;
    config.resource_budget_bytes = 4 * 1024 * 1024;
    config.clear_color = {0, 0, 0};
    config.mipmaps = mipmaps;
    renderer = sdk::Renderer3D::create(config, error);
    OK(renderer);
    OK(renderer->set_depth_capture(true, error));
  }
  void look(const sdk::Camera3DValue &value) {
    camera = value;
    OK(renderer->set_camera(value, error));
  }
  sdk::Instance3D place(const Shape &shape, sdk::Texture3D texture = {}) {
    const auto mesh = renderer->create_mesh(shape.view(), error);
    OK(mesh);
    const auto instance = renderer->create_instance(mesh, texture, error);
    OK(instance);
    return instance;
  }
  void options(sdk::Instance3D instance, const sdk::MeshRenderOptions3D &value) { OK(renderer->set_render_options(instance, value, error)); }
  Frame draw() {
    OK(renderer->render(surface, error));
    const uint16_t *depth = renderer->depth_capture();
    return {storage, std::vector<uint16_t>(depth, depth + storage.size())};
  }
  sdk::Texture3D picture(sdk::ReflectionLook3D look) {
    const auto result = renderer->create_reflection(look, error);
    OK(result);
    return result;
  }
};
sdk::MeshRenderOptions3D unlit(sdk::Texture3D picture, float strength = 1) {
  sdk::MeshRenderOptions3D options;
  options.lighting = sdk::LightingMode3D::Unlit;
  options.reflection = {picture, strength, {}};
  return options;
}

#undef OK
#define OK(expression) do { CHECK(expression); CHECK(world.error == sdk::Error3D::None); } while(false)

// A panorama with one colour per quarter turn, above and below the horizon.
constexpr Color3D parts[8] = {{248, 0, 0}, {0, 252, 0}, {0, 0, 248}, {248, 252, 0}, {0, 252, 248}, {248, 0, 248}, {248, 252, 248}, {120, 120, 120}};
int part_of(Vec3D to) {
  const float turn = std::atan2(to.x, -to.z) / (90 * radians) + 2;
  return std::clamp(int(turn), 0, 3) + (to.y < 0 ? 4 : 0);
}
sdk::Texture3D parts_picture(World &world) {
  constexpr unsigned wide = 256, high = 128;
  std::vector<uint16_t> pixels(size_t(wide) * high);
  for(unsigned y = 0; y < high; ++y) for(unsigned x = 0; x < wide; ++x) {
    const auto color = parts[x * 4 / wide + (y * 2 >= high ? 4 : 0)];
    pixels[size_t(y) * wide + x] = pack(color.r, color.g, color.b);
  }
  const auto result = world.renderer->create_reflection(sdk::Texture3DView{pixels.data(), wide, high}, world.error);
  OK(result);
  return result;
}
// How far a direction is from every border between the parts, as the sine of the angle. Near the poles
// the picture fades to an average on purpose.
float border_distance(Vec3D to) {
  const float flat = std::sqrt(to.x * to.x + to.z * to.z);
  const float across = std::min(std::abs(to.x), std::abs(to.z));
  return std::abs(to.y) > 0.62f ? 0.0f : std::min(std::abs(to.y), flat > 0 ? across : 0.0f);
}

// The unit normal and position where a ray meets a surface.
struct Hit { Vec3D at{}, normal{}; };
using Surface = std::function<bool(Vec3D origin, Vec3D ray, Hit &hit)>;
Vec3D mirror(Vec3D ray, Vec3D normal) {
  sdk::vec3d_normalize(ray);
  const float twice = 2 * float(sdk::vec3d_dot(ray, normal));
  return {ray.x - twice * normal.x, ray.y - twice * normal.y, ray.z - twice * normal.z};
}
// Counts the pixels of a frame that show the part of the surroundings their surface really mirrors.
struct Score { int right = 0, wrong = 0; };
Score compare(const World &world, const Frame &frame, const Surface &surface, float margin) {
  sdk::effects::View view;
  CHECK(view.set(world.camera, world.width, world.height));
  Score score;
  for(int y = 0; y < world.height; ++y) for(int x = 0; x < world.width; ++x) {
    const size_t at = size_t(y) * size_t(world.width) + size_t(x);
    Hit hit;
    const Vec3D ray = view.ray(float(x), float(y));
    if(!frame.depth[at] || !surface(view.eye, ray, hit)) continue;
    const Vec3D to = mirror(ray, hit.normal);
    if(border_distance(to) < margin) continue;
    const Color3D expected = parts[part_of(to)];
    if(close(frame.pixels[at], {expected.r / 8.0, expected.g / 4.0, expected.b / 8.0}, 1.01)) ++score.right;
    else ++score.wrong;
  }
  return score;
}
void check_score(Score score, int least, double share) {
  if(!(score.right >= least && double(score.wrong) <= share * double(score.right)))
    std::fprintf(stderr, "%d right, %d wrong\n", score.right, score.wrong);
  CHECK(score.right >= least && double(score.wrong) <= share * double(score.right));
}

// An ellipsoid: the unit ball under any affine pose.
Surface ellipsoid(const sdk::Affine3D &pose) {
  sdk::Affine3D inverse;
  CHECK(sdk::affine3d_inverse(pose, inverse));
  return [inverse](Vec3D origin, Vec3D ray, Hit &hit) {
    const Vec3D o = sdk::affine3d_point(inverse, origin), d = sdk::affine3d_vector(inverse, ray);
    const double a = sdk::vec3d_dot(d, d), b = sdk::vec3d_dot(o, d), c = sdk::vec3d_dot(o, o) - 1;
    const double root = b * b - a * c;
    if(root < 0) return false;
    const float t = float((-b - std::sqrt(root)) / a);
    const Vec3D p{o.x + d.x * t, o.y + d.y * t, o.z + d.z * t};
    // The inverse transpose, as normals need under a scale that differs per axis.
    const auto &m = inverse.m;
    hit.normal = {m[0] * p.x + m[4] * p.y + m[8] * p.z, m[1] * p.x + m[5] * p.y + m[9] * p.z, m[2] * p.x + m[6] * p.y + m[10] * p.z};
    return t > 0 && sdk::vec3d_normalize(hit.normal);
  };
}
Surface plane(Vec3D point, Vec3D normal) {
  return [point, normal](Vec3D origin, Vec3D ray, Hit &hit) {
    const double facing = sdk::vec3d_dot(ray, normal);
    if(std::abs(facing) < 1e-6) return false;
    hit.normal = normal;
    return sdk::vec3d_dot(sdk::vec3d_subtract(point, origin), normal) / facing > 0;
  };
}
sdk::Transform3DValue turned(float yaw, float pitch, Vec3D scale) {
  sdk::Transform3DValue pose;
  const float a = yaw * radians / 2, b = pitch * radians / 2;
  pose.rotation_x = std::cos(a) * std::sin(b);
  pose.rotation_y = std::sin(a) * std::cos(b);
  pose.rotation_z = -std::sin(a) * std::sin(b);
  pose.rotation_w = std::cos(a) * std::cos(b);
  pose.scale = scale;
  return pose;
}

// The camera goes around and the object turns; every pixel must still show what it really mirrors.
void follows_camera_and_object() {
  World world;
  const auto ball = world.place(reflection_shapes::ball(48, 32));
  world.options(ball, unlit(parts_picture(world)));
  for(const float yaw : {0.0f, 75.0f, 160.0f, 290.0f}) for(const float pitch : {-20.0f, 0.0f, 35.0f}) {
    world.look(reflection_shapes::orbit(yaw, pitch, 3.2f));
    for(const auto &pose : {turned(0, 0, {1, 1, 1}), turned(50, 30, {1.1f, 0.5f, 0.8f}), turned(-130, -60, {0.4f, 1.2f, 0.7f})}) {
      OK(world.renderer->set_transform(ball, pose, world.error));
      check_score(compare(world, world.draw(), ellipsoid(sdk::affine3d(pose)), 0.1f), world.width * world.height / 40, 0.02);
    }
  }
}

// A hard face is a flat mirror. Flat lighting must use the face's own direction, whatever normals the
// mesh has, and a face that reaches behind the camera must mirror the same as one that does not.
void mirrors_on_flat_faces() {
  for(const auto lighting : {sdk::LightingMode3D::Flat, sdk::LightingMode3D::Unlit}) {
    World world;
    Shape wall;
    wall.face({{-6, -6, 0}, {6, -6, 0}, {6, 6, 0}, {-6, 6, 0}});
    if(lighting == sdk::LightingMode3D::Flat) for(auto &vertex : wall.vertices) vertex.normal = {1, 0, 0};
    const auto instance = world.place(wall);
    // Enough light from the front for full brightness with Flat.
    OK(world.renderer->set_directional_light({-0.7f, -0.2f, -0.7f}, {255, 255, 255}, 50, world.error));
    auto options = unlit(parts_picture(world));
    options.lighting = lighting;
    world.options(instance, options);
    sdk::Camera3DValue camera;
    camera.fov_degrees = 70;
    for(const float yaw : {20.0f, 55.0f, 78.0f}) {
      camera.position = {0.3f, 0.2f, 1.5f};
      world.look(camera);
      const auto pose = turned(yaw, 12, {1, 1, 1});
      OK(world.renderer->set_transform(instance, pose, world.error));
      const auto normal = sdk::affine3d_vector(sdk::affine3d(pose), {0, 0, 1});
      // The corners of a screen-filling mirror are far apart, so more of it lies near a border.
      check_score(compare(world, world.draw(), plane({0, 0, 0}, normal), 0.2f), world.width * world.height / 30, 0.02);
    }
  }
}

// Turning a mirror turns what it shows twice as far.
void turns_twice_as_far() {
  World world;
  Shape tile;
  tile.face({{-0.1f, -0.1f, 0}, {0.1f, -0.1f, 0}, {0.1f, 0.1f, 0}, {-0.1f, 0.1f, 0}});
  const auto instance = world.place(tile);
  world.options(instance, unlit(parts_picture(world)));
  sdk::Camera3DValue camera;
  camera.position = {0, 0.5f, 5};
  camera.target = {0, 0, 0};
  world.look(camera);
  const size_t centre = size_t(world.height / 2) * size_t(world.width) + size_t(world.width / 2);
  const auto shown = [&](float yaw) {
    CHECK(world.renderer->set_transform(instance, turned(yaw, 0, {1, 1, 1}), world.error));
    return world.draw().pixels[centre];
  };
  const auto color = [](int part) { return pack(parts[part].r, parts[part].g, parts[part].b); };
  // The camera looks down a little, so the tile mirrors what is below the horizon behind the camera.
  for(const float yaw : {5.0f, 40.0f}) CHECK(shown(yaw) == color(7) || close(shown(yaw), {15, 30, 15}, 1.01));
  CHECK(shown(50) == color(6) && shown(-50) == color(5) && shown(-5) == color(4));
}

// Skinning moves vertices and normals; the reflection must follow the new ones.
void follows_a_changing_mesh() {
  World world;
  Shape shape = reflection_shapes::ball(16, 12), bent = shape;
  std::vector<Vec3D> positions, normals;
  for(auto &vertex : bent.vertices) {
    const float turn = vertex.position.y * 0.9f, c = std::cos(turn), s = std::sin(turn);
    const auto rotate = [&](Vec3D v) { return Vec3D{v.x * c - v.y * s, v.x * s + v.y * c, v.z}; };
    vertex.position = rotate(vertex.position);
    vertex.normal = rotate(vertex.normal);
    positions.push_back(vertex.position);
    normals.push_back(vertex.normal);
  }
  const auto mesh = world.renderer->create_dynamic_mesh(shape.view(), world.error);
  OK(mesh);
  const auto moving = world.renderer->create_instance(mesh, {}, world.error), still = world.place(bent);
  const auto picture = world.picture(sdk::ReflectionLook3D::Chrome);
  OK(moving);
  world.look(reflection_shapes::orbit(20, 15, 3.5f));
  const auto alone = [&](sdk::Instance3D instance) {
    world.options(instance, unlit(picture));
    CHECK(world.renderer->render_instances(world.surface, &instance, 1, world.error));
    return world.storage;
  };
  const auto before = alone(moving), expected = alone(still);
  OK(world.renderer->update_dynamic_mesh(mesh, positions.data(), normals.data(), positions.size(), world.error));
  const auto after = alone(moving);
  CHECK(after != before);
  // The two kinds of mesh round their vertices the same way, but group them differently.
  size_t different = 0;
  for(size_t i = 0; i < after.size(); ++i) different += after[i] != expected[i];
  CHECK(different * 200 < after.size());
}

std::vector<uint16_t> checker() {
  std::vector<uint16_t> pixels(32 * 32);
  for(unsigned i = 0; i < pixels.size(); ++i) pixels[i] = (i / 4 + i / 128) & 1 ? pack(224, 120, 40) : pack(40, 80, 160);
  return pixels;
}
std::vector<uint8_t> holes() {
  std::vector<uint8_t> alpha(32 * 32);
  for(unsigned i = 0; i < alpha.size(); ++i) alpha[i] = (i % 32 / 8 + i / 256) & 1 ? 255 : 0;
  return alpha;
}
struct Variant {
  sdk::LightingMode3D lighting = sdk::LightingMode3D::Gouraud;
  sdk::TextureMapping3D mapping = sdk::TextureMapping3D::Perspective;
  sdk::TextureFilter3D filter = sdk::TextureFilter3D::Nearest;
  // 0 untextured, 1 opaque, 2 with holes.
  int texture = 0;
  bool mipmaps = false;
};
template<class Visit> void each_variant(Visit &&visit) {
  using namespace sdk;
  for(const auto lighting : {LightingMode3D::Unlit, LightingMode3D::Flat, LightingMode3D::Gouraud})
    for(int texture = 0; texture < 3; ++texture)
      for(const auto mapping : {TextureMapping3D::Perspective, TextureMapping3D::Affine})
        for(const auto filter : {TextureFilter3D::Nearest, TextureFilter3D::PixelArt})
          for(const bool mipmaps : {false, true}) {
            if(!texture && (mapping != TextureMapping3D::Perspective || filter != TextureFilter3D::Nearest || mipmaps)) continue;
            visit(Variant{lighting, mapping, filter, texture, mipmaps});
          }
}
struct Stage {
  World world;
  sdk::Instance3D ball, floor, sword;
  explicit Stage(const Variant &variant) : world(variant.mipmaps) {
    sdk::Texture3D texture;
    const auto pixels = checker();
    const auto alpha = holes();
    if(variant.texture) {
      texture = world.renderer->create_texture({pixels.data(), 32, 32, variant.texture == 2 ? alpha.data() : nullptr}, world.error);
      OK(texture);
    }
    Shape ground;
    // Large enough to pass behind the camera and to span mipmap levels.
    ground.face({{-9, 0, 9}, {9, 0, 9}, {9, 0, -9}, {-9, 0, -9}});
    ball = world.place(reflection_shapes::ball(14, 10), texture);
    floor = world.place(ground, texture);
    sword = world.place(reflection_shapes::sword(), texture);
    sdk::Transform3DValue pose;
    pose.position = {0, -1.1f, 0};
    OK(world.renderer->set_transform(floor, pose, world.error));
    OK(world.renderer->set_transform(sword, turned(30, 20, {1, 1, 1}), world.error));
    OK(world.renderer->set_directional_light({-0.4f, -1, -0.5f}, {255, 240, 210}, 0.7f, world.error));
    OK(world.renderer->set_point_light(0, {1.5f, 1, 1.5f}, {90, 160, 255}, 5, 0.8f, world.error));
    OK(world.renderer->set_material(ball, texture, {250, 220, 180}, world.error));
    world.look(reflection_shapes::orbit(25, 14, 3));
  }
  void apply(const Variant &variant, sdk::Reflection3DValue reflection) {
    sdk::MeshRenderOptions3D options;
    options.lighting = variant.lighting;
    options.texture_mapping = variant.mapping;
    options.filter = variant.filter;
    options.reflection = reflection;
    for(const auto instance : {ball, floor, sword}) world.options(instance, options);
  }
};

// Strength 0 is the normal material to the last bit, and no strength may move an edge, a hole or depth.
void keeps_the_normal_material() {
  each_variant([](const Variant &variant) {
    // Untextured metal comes from the textured rasterizer, whose edges differ a little from the smooth
    // untextured one's.
    Frame textured;
    if(!variant.texture) {
      Variant other = variant;
      other.texture = 1;
      Stage stage(other);
      stage.apply(other, {});
      textured = stage.world.draw();
    }
    Stage stage(variant);
    auto &world = stage.world;
    stage.apply(variant, {});
    const Frame plain = world.draw();
    const auto picture = world.picture(sdk::ReflectionLook3D::Chrome);
    stage.apply(variant, {picture, 0, {255, 0, 0}});
    CHECK(world.draw() == plain);
    for(const float strength : {0.4f, 1.0f}) {
      stage.apply(variant, {picture, strength, {}});
      const Frame shiny = world.draw();
      CHECK(shiny.pixels != plain.pixels);
      if(variant.texture) {
        size_t moved = 0;
        for(size_t i = 0; i < shiny.depth.size(); ++i) moved += shiny.depth[i] != plain.depth[i];
        // Gouraud and Unlit already disagree about a few hole edges of affine cutouts, where light that is
        // the same at every corner takes another path. Reflections can make it the same.
        const bool rounds = variant.texture == 2 && variant.mapping == sdk::TextureMapping3D::Affine && variant.lighting == sdk::LightingMode3D::Gouraud;
        CHECK(moved <= (rounds ? 5u : 0u));
      }
      else CHECK(shiny.depth == textured.depth);
    }
    stage.apply(variant, {});
    CHECK(world.draw() == plain);
  });
}

// In a room of one colour the result is a plain mix of the texture and that colour.
void mixes_by_strength() {
  World world;
  const auto pixels = checker();
  const auto texture = world.renderer->create_texture({pixels.data(), 32, 32}, world.error);
  OK(texture);
  const uint16_t room = pack(80, 200, 240);
  const auto picture = world.renderer->create_reflection(sdk::Texture3DView{&room, 1, 1}, world.error);
  OK(picture);
  const auto ball = world.place(reflection_shapes::ball(20, 14), texture);
  world.look(reflection_shapes::orbit(0, 20, 3));
  world.options(ball, unlit({}));
  const auto own = world.draw();
  for(const bool untextured : {false, true}) for(const float strength : {0.25f, 0.5f, 0.8f, 1.0f}) {
    auto options = unlit(picture, strength);
    options.reflection.tint = {255, 128, 255};
    OK(world.renderer->set_material(ball, untextured ? sdk::Texture3D{} : texture, untextured ? Color3D{200, 100, 50} : Color3D{}, world.error));
    world.options(ball, options);
    const auto mixed = world.draw();
    for(size_t i = 0; i < mixed.pixels.size(); ++i) {
      if(!mixed.depth[i]) continue;
      const auto below = untextured ? std::array<int, 3>{24, 25, 6} : channels(own.pixels[i]);
      CHECK(close(mixed.pixels[i], {below[0] * (1 - strength) + 9.7 * strength, below[1] * (1 - strength) + 49.4 * 0.5 * strength,
                                    below[2] * (1 - strength) + 29.2 * strength}, 2.1));
    }
  }
}

// Light falls on metal too: a dark room gives dark metal, and Unlit ignores it.
void follows_the_light() {
  World world;
  const auto ball = world.place(reflection_shapes::ball(16, 12));
  const auto picture = world.picture(sdk::ReflectionLook3D::Gold);
  OK(world.renderer->set_directional_light({0, -1, 0}, {}, 0, world.error));
  world.look(reflection_shapes::orbit(0, 10, 3));
  const auto brightness = [&](float ambient, sdk::LightingMode3D lighting) {
    auto options = unlit(picture);
    options.lighting = lighting;
    world.options(ball, options);
    CHECK(world.renderer->set_ambient(ambient, world.error));
    long sum = 0;
    for(const auto pixel : world.draw().pixels) sum += channels(pixel)[1];
    return sum;
  };
  for(const auto lighting : {sdk::LightingMode3D::Flat, sdk::LightingMode3D::Gouraud}) {
    CHECK(brightness(0, lighting) == 0);
    CHECK(brightness(0.3f, lighting) * 3 < brightness(1.5f, lighting) * 2);
  }
  CHECK(brightness(0, sdk::LightingMode3D::Unlit) == brightness(2, sdk::LightingMode3D::Unlit));
}

// The sky's picture changes with the sky and only then, and reused bands notice it.
void follows_the_sky() {
  World world;
  OK(world.renderer->set_band_reuse(true, world.error));
  sdk::Sky3DValue sky;
  const auto picture = world.renderer->create_reflection(sky, world.error);
  OK(picture);
  const auto ball = world.place(reflection_shapes::ball(24, 16));
  world.options(ball, unlit(picture));
  world.look(reflection_shapes::orbit(0, 0, 3));
  Frame noon;
  for(int i = 0; i < 4; ++i) noon = world.draw();
  CHECK(world.renderer->stats().reused_bands > 0);
  OK(world.renderer->update_reflection(picture, sky, world.error));
  CHECK(world.draw() == noon && world.renderer->stats().reused_bands > 0);
  sky.top = {20, 10, 60};
  sky.middle = {240, 110, 60};
  sky.horizon = {250, 120, 40};
  OK(world.renderer->update_reflection(picture, sky, world.error));
  const Frame evening = world.draw();
  CHECK(evening.pixels != noon.pixels);
  // The horizon behind the camera is what the middle of the ball mirrors.
  const size_t centre = size_t(world.height / 2 - world.height / 40) * size_t(world.width) + size_t(world.width / 2);
  CHECK(channels(evening.pixels[centre])[0] > 2 * channels(evening.pixels[centre])[2]);
}

// Metal follows a slowly turning picture over a few calls and then shows exactly what a new picture shows.
void follows_a_turning_picture() {
  World world;
  auto &renderer = *world.renderer;
  std::vector<uint16_t> pixels(128 * 64);
  for(size_t i = 0; i < pixels.size(); ++i) pixels[i] = uint16_t((i % 128) * 512 + i / 128);
  sdk::Sky3DValue sky;
  OK(renderer.create_sky_picture({pixels.data(), 128, 64}, sky, world.error));
  const auto picture = renderer.create_reflection(sky, world.error);
  OK(picture);
  const auto ball = world.place(reflection_shapes::ball(24, 16));
  world.look(reflection_shapes::orbit(0, 0, 3));
  const auto shown = [&](sdk::Texture3D texture) {
    world.options(ball, unlit(texture));
    return world.draw();
  };
  const auto fresh = [&] {
    const auto texture = renderer.create_reflection(sky, world.error);
    OK(texture);
    const Frame frame = shown(texture);
    world.options(ball, unlit({}));
    OK(renderer.destroy(texture, world.error));
    return frame;
  };
  const Frame start = shown(picture);
  // Less than a texel: not worth a repaint.
  sky.picture_turn = 0.003f;
  for(int i = 0; i < 20; ++i) OK(renderer.update_reflection(picture, sky, world.error));
  CHECK(shown(picture) == start);
  // Across the end of a turn.
  sky.picture_turn = 0.995f;
  for(int i = 0; i < 20; ++i) OK(renderer.update_reflection(picture, sky, world.error));
  CHECK(shown(picture) == fresh() && !(shown(picture) == start));
  // A jump shows at once, also in the middle of a repaint.
  sky.picture_turn = 0.986f;
  OK(renderer.update_reflection(picture, sky, world.error));
  sky.picture_turn = 0.4f;
  OK(renderer.update_reflection(picture, sky, world.error));
  CHECK(shown(picture) == fresh());
}

void refuses_wrong_values() {
  World world;
  auto &renderer = *world.renderer;
  auto &error = world.error;
  const auto ball = world.place(reflection_shapes::ball(8, 6));
  const auto pixels = checker();
  const auto texture = renderer.create_texture({pixels.data(), 32, 32}, error), gold = world.picture(sdk::ReflectionLook3D::Gold);
  for(const auto look : {sdk::ReflectionLook3D::Material, sdk::ReflectionLook3D::None, sdk::ReflectionLook3D::Sky, sdk::ReflectionLook3D::Picture})
    CHECK(!renderer.create_reflection(look, error) && error == sdk::Error3D::InvalidRenderOptions);
  CHECK(!renderer.create_reflection(sdk::Texture3DView{}, error) && error == sdk::Error3D::InvalidTexture);
  CHECK(!renderer.set_render_options(ball, unlit(texture), error) && error == sdk::Error3D::InvalidHandle);
  for(const float strength : {-0.1f, 1.1f, NAN})
    CHECK(!renderer.set_render_options(ball, unlit(gold, strength), error) && error == sdk::Error3D::InvalidRenderOptions);
  CHECK(!renderer.update_reflection(texture, {}, error) && error == sdk::Error3D::InvalidHandle);
  CHECK(!renderer.update_texture(gold, {pixels.data(), 128, 64}, error) && error == sdk::Error3D::InvalidTexture);
  world.options(ball, unlit(gold));
  CHECK(!renderer.destroy(gold, error) && error == sdk::Error3D::ResourceInUse);
  const auto bytes = renderer.stats().resource_bytes;
  world.options(ball, unlit({}));
  OK(renderer.destroy(gold, error));
  CHECK(renderer.stats().resource_bytes == bytes - 128 * 64 * 2);
  CHECK(!renderer.set_render_options(ball, unlit(gold), error) && error == sdk::Error3D::InvalidHandle);
  const auto copper = world.picture(sdk::ReflectionLook3D::Copper);
  world.options(ball, unlit(copper));
  OK(renderer.destroy(ball, error));
  OK(renderer.destroy(copper, error));
}

uint64_t hash(uint64_t value, const Frame &frame) {
  for(size_t i = 0; i < frame.pixels.size(); ++i) value = (value ^ (uint32_t(frame.pixels[i]) << 16 | frame.depth[i])) * 1099511628211u;
  return value;
}
// A frame of every kind, for comparing builds with one and two render lanes. Nothing may allocate.
uint64_t checksum() {
  uint64_t result = 14695981039346656037u;
  each_variant([&](const Variant &variant) {
    Stage stage(variant);
    auto &world = stage.world;
    sdk::Sky3DValue sky;
    const auto picture = world.renderer->create_reflection(sky, world.error);
    OK(picture);
    for(const float strength : {1.0f, 0.45f}) {
      const size_t before = test_support::allocations;
      stage.apply(variant, {picture, strength, {255, 230, 200}});
      sky.top.r = uint8_t(sky.top.r + 20);
      OK(world.renderer->update_reflection(picture, sky, world.error));
      OK(world.renderer->render(world.surface, world.error));
      CHECK(test_support::allocations == before);
      result = hash(result, world.draw());
    }
  });
  return result;
}

void save(const std::string &name, const World &world) {
  std::FILE *file = std::fopen((name + ".ppm").c_str(), "wb");
  CHECK(file);
  std::fprintf(file, "P6\n%d %d\n255\n", world.width, world.height);
  for(const auto pixel : world.storage) {
    const auto c = channels(pixel);
    const uint8_t rgb[] = {uint8_t(c[0] * 255 / 31), uint8_t(c[1] * 255 / 63), uint8_t(c[2] * 255 / 31)};
    std::fwrite(rgb, 1, 3, file);
  }
  std::fclose(file);
}
void pictures(const std::string &prefix) {
  using sdk::ReflectionLook3D;
  World world;
  auto &renderer = *world.renderer;
  OK(renderer.prepare_environment(world.error));
  sdk::Environment3DValue environment;
  environment.sky.enabled = true;
  environment.sky.sun = {0.5f, 0.6f, 0.62f};
  OK(renderer.set_environment(environment, world.error));
  OK(renderer.set_directional_light({-0.5f, -0.6f, -0.62f}, {255, 250, 240}, 0.6f, world.error));
  const auto pixels = checker();
  const auto texture = renderer.create_texture({pixels.data(), 32, 32}, world.error);
  Shape ground;
  ground.face({{-9, 0, 9}, {9, 0, 9}, {9, 0, -9}, {-9, 0, -9}});
  const auto floor = world.place(ground, texture);
  OK(renderer.set_material(floor, texture, {170, 180, 190}, world.error));
  sdk::Transform3DValue below;
  below.position = {0, -1.2f, 0};
  OK(renderer.set_transform(floor, below, world.error));
  struct Object { const char *name; sdk::Instance3D instance; sdk::LightingMode3D lighting; };
  Object objects[] = {{"smooth", world.place(reflection_shapes::ball(24, 16)), sdk::LightingMode3D::Gouraud},
                      {"lowpoly", world.place(reflection_shapes::ball(8, 5)), sdk::LightingMode3D::Flat},
                      {"sword", world.place(reflection_shapes::sword()), sdk::LightingMode3D::Gouraud}};
  OK(renderer.set_transform(objects[2].instance, turned(8, 0, {1, 1, 1}), world.error));
  struct Look { const char *name; sdk::Texture3D picture; float strength; Color3D color; };
  const Look looks[] = {{"chrome", world.picture(ReflectionLook3D::Chrome), 1, {}}, {"gold", world.picture(ReflectionLook3D::Gold), 1, {}},
                        {"copper", world.picture(ReflectionLook3D::Copper), 1, {}}, {"darksteel", world.picture(ReflectionLook3D::DarkSteel), 1, {}},
                        {"sky", renderer.create_reflection(environment.sky, world.error), 1, {}},
                        {"redpaint", world.picture(ReflectionLook3D::Chrome), 0.35f, {200, 20, 24}}, {"plain", {}, 0, {200, 160, 60}}};
  for(const auto &object : objects) for(const auto &look : looks) for(const bool second : {false, true}) {
    sdk::MeshRenderOptions3D options;
    options.lighting = object.lighting;
    options.reflection = {look.picture, look.strength, {}};
    world.options(object.instance, options);
    OK(renderer.set_material(object.instance, {}, look.color, world.error));
    const float distance = object.lighting == sdk::LightingMode3D::Gouraud && object.name[1] == 'w' ? 2.5f : 3.1f;
    world.look(second ? reflection_shapes::orbit(75, 32, distance) : reflection_shapes::orbit(15, 8, distance));
    const sdk::Instance3D shown[] = {floor, object.instance};
    OK(renderer.render_instances(world.surface, shown, 2, world.error));
    save(prefix + object.name + "-" + look.name + (second ? "-b" : "-a"), world);
  }
}
}

int main(int argc, char **argv) {
  if(argc > 2 && !std::strcmp(argv[1], "--pictures")) { pictures(argv[2]); return 0; }
  const auto sum = checksum();
  if(argc > 1 && !std::strcmp(argv[1], "--checksum")) { std::printf("%016llx\n", static_cast<unsigned long long>(sum)); return 0; }
  follows_camera_and_object();
  mirrors_on_flat_faces();
  turns_twice_as_far();
  follows_a_changing_mesh();
  keeps_the_normal_material();
  mixes_by_strength();
  follows_the_light();
  follows_the_sky();
  follows_a_turning_picture();
  refuses_wrong_values();
  std::puts("reflection tests passed");
}
