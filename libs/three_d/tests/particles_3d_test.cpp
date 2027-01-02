// The particle module on its own: the simulation, and how Renderer3D and ParticlePainter3D draw it.
// Counts every allocation, so it stays a program of its own.
#include "particles_3d.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "vec3d_math.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace {
using sdk::ParticlePreset3D;
constexpr ParticlePreset3D presets[] = {ParticlePreset3D::Fire, ParticlePreset3D::Smoke, ParticlePreset3D::Sparks, ParticlePreset3D::Steam,
                                        ParticlePreset3D::Explosion};
constexpr uint32_t step_ms = 10;

sdk::ParticleSettings3D settings_of(ParticlePreset3D preset, bool loop = true) {
  sdk::ParticleSettings3D settings;
  settings.preset = preset;
  settings.loop = loop;
  return settings;
}
using Particles = std::vector<sdk::Particle3DValue>;
Particles drawn(const sdk::ParticleEffect3D &effect) {
  Particles result(effect.active_count());
  CHECK(effect.write(result.data(), result.size()) == result.size());
  return result;
}
bool same(const Particles &a, const Particles &b) {
  if(a.size() != b.size()) return false;
  for(size_t i = 0; i < a.size(); ++i) {
    const auto &p = a[i], &q = b[i];
    if(p.position.x != q.position.x || p.position.y != q.position.y || p.position.z != q.position.z || p.radius != q.radius ||
       p.streak.x != q.streak.x || p.streak.y != q.streak.y || p.color.r != q.color.r || p.color.g != q.color.g || p.opacity != q.opacity ||
       p.glow != q.glow || p.shape != q.shape || p.variant != q.variant) return false;
  }
  return true;
}
// Plays `seconds` of an effect in the engine's fixed steps.
void play(sdk::ParticleEffect3D &effect, uint32_t &now, float seconds) {
  for(int i = 0; i < int(seconds * 100 + .5f); ++i) effect.update(now += step_ms);
}

void a_seed_repeats_every_particle() {
  for(const auto preset : presets) {
    sdk::ParticleEffect3D first, second, other;
    for(auto *effect : {&first, &second, &other}) CHECK(effect->prepare(sdk::particle_recipe3d(settings_of(preset))));
    // The clock may start anywhere, also just before it wraps.
    uint32_t a = 0, b = UINT32_MAX - 500, c = 0;
    first.start(a, {}, 7);
    second.start(b, {}, 7);
    other.start(c, {}, 8);
    for(int i = 0; i < 4; ++i) {
      play(first, a, .4f);
      play(second, b, .4f);
      play(other, c, .4f);
      CHECK(first.active_count() > 0);
      CHECK(same(drawn(first), drawn(second)));
      CHECK(!same(drawn(first), drawn(other)));
    }
    const auto before = drawn(first);
    first.start(a, {}, 7);
    play(first, a, 1.6f);
    CHECK(same(before, drawn(first)));
  }
}

void the_reserved_pool_is_enough_and_never_exceeded() {
  for(const auto preset : presets)
    for(const bool loop : {true, false})
      for(const float amount : {1.0f, 2.5f}) {
        auto settings = settings_of(preset, loop);
        settings.amount = amount;
        sdk::ParticleEffect3D effect;
        CHECK(effect.prepare(sdk::particle_recipe3d(settings)));
        CHECK(effect.capacity() == sdk::particle_capacity3d(sdk::particle_recipe3d(settings)));
        uint32_t now = 0;
        effect.start(now, {});
        size_t most = 0;
        for(int i = 0; i < 1000; ++i) {
          effect.update(now += step_ms);
          most = std::max(most, effect.active_count());
        }
        CHECK(effect.dropped() == 0 && most <= effect.capacity());
        // Nothing much is reserved that is never used.
        if(loop) CHECK(most * 3 > effect.capacity());
      }
}

void a_full_pool_drops_births_and_counts_them() {
  sdk::ParticleEffect3D effect;
  CHECK(effect.prepare(sdk::particle_recipe3d(settings_of(ParticlePreset3D::Explosion, false)), 20));
  uint32_t now = 0;
  effect.start(now, {});
  CHECK(effect.active_count() == 20);
  CHECK(effect.dropped() == 32);
  const auto before = drawn(effect);
  effect.burst();
  CHECK(effect.active_count() == 20 && effect.dropped() == 84);
  CHECK(same(before, drawn(effect)));

  // A steady stream fills each place as it becomes free.
  sdk::ParticleRecipe3D steady;
  steady.layers[0].rate = 100;
  steady.layers[0].life_ms = {1000, 1000};
  CHECK(effect.prepare(steady, 10));
  effect.start(now = 0, {});
  play(effect, now, 10);
  // 999 births are due by then; ten fit each second.
  CHECK(effect.active_count() == 10);
  CHECK(effect.dropped() >= 999 - 110 && effect.dropped() <= 999 - 90);
}

void one_play_ends_and_a_burst_plays_it_again() {
  for(const auto preset : presets) {
    sdk::ParticleEffect3D effect;
    CHECK(effect.prepare(sdk::particle_recipe3d(settings_of(preset, false))));
    uint32_t now = 100;
    effect.start(now, {});
    play(effect, now, .05f);
    CHECK(effect.playing());
    play(effect, now, 8);
    CHECK(!effect.emitting() && effect.active_count() == 0 && !effect.playing());
    effect.burst();
    CHECK(effect.active_count() > 0);
    const size_t once = effect.active_count();
    // A second one joins the first.
    effect.burst();
    CHECK(effect.active_count() == once * 2 && effect.dropped() == 0);
    play(effect, now, 8);
    CHECK(!effect.playing());
  }
}

void a_loop_goes_on_until_it_is_stopped() {
  for(const auto preset : presets) {
    sdk::ParticleEffect3D effect;
    CHECK(effect.prepare(sdk::particle_recipe3d(settings_of(preset))));
    uint32_t now = 0;
    effect.start(now, {});
    for(int i = 0; i < 6; ++i) {
      play(effect, now, 2.7f);
      CHECK(effect.emitting() && effect.active_count() > 0);
    }
    effect.stop();
    CHECK(effect.playing() && !effect.emitting());
    play(effect, now, 4);
    CHECK(!effect.playing());
    effect.burst();
    effect.stop(true);
    CHECK(effect.active_count() == 0);
  }
  // Starting warm shows what the same effect shows later.
  sdk::ParticleEffect3D cold, warm;
  for(auto *effect : {&cold, &warm}) CHECK(effect->prepare(sdk::particle_recipe3d(settings_of(ParticlePreset3D::Smoke))));
  uint32_t now = 0;
  cold.start(now, {});
  warm.start(now, {}, 1, 3600);
  CHECK(cold.active_count() < 10 && warm.active_count() > 20);
}

void particles_follow_the_pose_they_were_born_with() {
  sdk::ParticleRecipe3D recipe;
  recipe.layers[0].burst = 10;
  recipe.layers[0].spread = 0;
  recipe.layers[0].speed = {2, 2};
  recipe.layers[0].life_ms = {1000, 1000};
  sdk::ParticleEffect3D effect;
  CHECK(effect.prepare(recipe));
  // y points along +x, and the scale of 3 is ignored.
  sdk::Affine3D pose;
  pose.m = {0, 3, 0, 5, -3, 0, 0, 6, 0, 0, 3, 7};
  uint32_t now = 0;
  effect.start(now, pose);
  effect.set_pose({});
  play(effect, now, .5f);
  for(const auto &particle : drawn(effect)) {
    CHECK(std::fabs(particle.position.x - 6) < .001f);
    CHECK(std::fabs(particle.position.y - 6) < .001f && std::fabs(particle.position.z - 7) < .001f);
  }
  effect.burst();
  const auto both = drawn(effect);
  CHECK(both.size() == 20 && both.back().position.x == 0);
}

float length(sdk::Vec3D v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
// Born all at once, one second of life, no spread.
sdk::ParticleRecipe3D crowd(uint32_t count = 200) {
  sdk::ParticleRecipe3D recipe;
  recipe.loop = false;
  recipe.duration_ms = 1;
  auto &layer = recipe.layers[0];
  layer.burst = count;
  layer.spread = 0;
  layer.speed = {1, 1};
  layer.life_ms = {1000, 1000};
  return recipe;
}

void particles_start_in_their_shape_and_fly_their_way() {
  using sdk::ParticleSpawn3D;
  for(const auto spawn : {ParticleSpawn3D::Disc, ParticleSpawn3D::Ring, ParticleSpawn3D::Box, ParticleSpawn3D::Sphere}) {
    auto recipe = crowd();
    auto &layer = recipe.layers[0];
    layer.spawn = spawn;
    layer.radius = 2;
    layer.box = {1, .5f, 3};
    layer.outward = true;
    sdk::ParticleEffect3D effect;
    CHECK(effect.prepare(recipe));
    uint32_t now = 0;
    effect.start(now, {});
    const auto born = drawn(effect);
    play(effect, now, .5f);
    const auto later = drawn(effect);
    float widest = 0, narrowest = 100, highest = 0;
    for(size_t i = 0; i < born.size(); ++i) {
      const auto at = born[i].position;
      const float reach = length(at);
      widest = std::max(widest, reach);
      narrowest = std::min(narrowest, reach);
      highest = std::max(highest, std::fabs(at.y));
      if(spawn == ParticleSpawn3D::Box) CHECK(std::fabs(at.x) <= 1 && std::fabs(at.y) <= .5f && std::fabs(at.z) <= 3);
      else CHECK(reach <= 2.001f);
      // Half a unit further from the middle, along the same line.
      CHECK(std::fabs(length(later[i].position) - reach - .5f) < .001f);
    }
    if(spawn == ParticleSpawn3D::Ring) CHECK(narrowest > 1.999f);
    else CHECK(narrowest < 1.2f && widest > 1.6f);
    CHECK((highest > .3f) == (spawn == ParticleSpawn3D::Box || spawn == ParticleSpawn3D::Sphere));
  }
  // Any direction keeps its spread.
  for(const auto way : {sdk::Vec3D{0, 0, -2}, sdk::Vec3D{0, -1, 0}, sdk::Vec3D{1, 5, -1}, sdk::Vec3D{-3, 1, 2}}) {
    auto recipe = crowd();
    recipe.layers[0].direction = way;
    recipe.layers[0].spread = 30;
    sdk::ParticleEffect3D effect;
    CHECK(effect.prepare(recipe));
    effect.start(0, {});
    float least = 1;
    for(size_t i = 0; i < effect.active_count(); ++i) {
      const auto fly = effect.particle(i).velocity;
      CHECK(std::fabs(length(fly) - 1) < .001f);
      least = std::min(least, (fly.x * way.x + fly.y * way.y + fly.z * way.z) / length(way));
    }
    CHECK(least > .8659f && least < .89f);
  }
}

void particles_land_follow_turn_and_grow_as_asked() {
  for(const float drag : {0.0f, .8f}) {
    auto recipe = crowd();
    auto &layer = recipe.layers[0];
    layer.life_ms = {3000, 3000};
    layer.speed = {1, 6};
    layer.spread = 70;
    layer.lift = -9;
    layer.drag = drag;
    layer.spin = {-360, 360};
    layer.land = true;
    sdk::Affine3D pose;
    pose.m[7] = 2;
    sdk::ParticleEffect3D effect;
    CHECK(effect.prepare(recipe));
    uint32_t now = 0;
    effect.start(now, pose);
    for(int i = 0; i < 20; ++i) {
      play(effect, now, .1f);
      for(const auto &particle : drawn(effect)) CHECK(particle.position.y > 1.99f);
    }
    std::vector<float> turns;
    for(size_t i = 0; i < effect.active_count(); ++i) turns.push_back(effect.particle(i).turn);
    const auto resting = drawn(effect);
    play(effect, now, .5f);
    const auto later = drawn(effect);
    for(size_t i = 0; i < resting.size(); ++i) {
      CHECK(std::fabs(resting[i].position.y - 2) < .01f);
      CHECK(later[i].position.x == resting[i].position.x && later[i].position.y == resting[i].position.y);
      CHECK(effect.particle(i).turn == turns[i] && length(effect.particle(i).velocity) == 0);
      CHECK(std::fabs(length(effect.particle(i).tumble) - 1) < .001f);
    }
  }
  auto recipe = crowd(1);
  auto &layer = recipe.layers[0];
  layer.follow = true;
  layer.middle_size = 3;
  layer.end_size = .5f;
  layer.size = {1, 1};
  sdk::ParticleEffect3D effect;
  CHECK(effect.prepare(recipe));
  uint32_t now = 0;
  effect.start(now, {});
  play(effect, now, .5f);
  CHECK(std::fabs(drawn(effect)[0].radius - 3) < .001f);
  // The emitter turns its y axis to +x and moves.
  sdk::Affine3D pose;
  pose.m = {0, 1, 0, 5, -1, 0, 0, 6, 0, 0, 1, 7};
  effect.set_pose(pose);
  const auto at = drawn(effect)[0].position;
  CHECK(std::fabs(at.x - 5.5f) < .001f && std::fabs(at.y - 6) < .001f && std::fabs(at.z - 7) < .001f);
  play(effect, now, .25f);
  CHECK(std::fabs(drawn(effect)[0].radius - 1.75f) < .001f);

  // Twice the size at the same moment: everything is twice as far from the emitter.
  const auto half = effect.particle(0).value;
  effect.set_scale(2);
  const auto whole = effect.particle(0).value;
  CHECK(std::fabs(whole.position.x - 5 - 2 * (half.position.x - 5)) < .001f && std::fabs(whole.radius - 2 * half.radius) < .001f);
  effect.set_scale(1);

  // A swinging leaf stays within twice its swing of the straight way down.
  recipe = crowd();
  recipe.layers[0].sway = .25f;
  recipe.layers[0].direction = {0, -1, 0};
  CHECK(effect.prepare(recipe));
  effect.start(now = 0, {});
  float furthest = 0;
  for(int i = 0; i < 9; ++i) {
    for(const auto &particle : drawn(effect)) furthest = std::max(furthest, std::hypot(particle.position.x, particle.position.z));
    play(effect, now, .1f);
  }
  CHECK(furthest > .3f && furthest <= .501f);

  for(int wrong = 0; wrong < 5; ++wrong) {
    recipe = crowd();
    auto &broken = recipe.layers[0];
    if(wrong == 0) broken.direction = {};
    if(wrong == 1) broken.land = broken.follow = true;
    if(wrong == 2) broken.box.x = -1;
    if(wrong == 3) broken.sway_ms = 0;
    if(wrong == 4) broken.middle_size = std::nanf("");
    CHECK(!sdk::valid_particle_recipe3d(recipe));
  }
}

void settings_shape_the_effect() {
  auto settings = settings_of(ParticlePreset3D::Fire);
  settings.own_colors = true;
  settings.start_color = {0, 0, 255};
  settings.end_color = {0, 255, 0};
  settings.size = 2;
  const auto plain = sdk::particle_recipe3d(settings_of(ParticlePreset3D::Fire)), changed = sdk::particle_recipe3d(settings);
  CHECK(changed.layers[0].color.b == 255 && changed.layers[0].end_color.g == 255 && changed.layers[0].stops[1].color.g == 128);
  CHECK(changed.layers[0].stops[0].color.a == plain.layers[0].stops[0].color.a);
  CHECK(changed.layers[0].size.max == plain.layers[0].size.max * 2 && changed.layers[0].speed.max == plain.layers[0].speed.max * 2);
  for(const auto preset : presets) {
    CHECK(sdk::valid_particle_recipe3d(sdk::particle_recipe3d(settings_of(preset))));
    auto extreme = settings_of(preset);
    extreme.amount = 4;
    extreme.life = 10;
    CHECK(!sdk::validate_particle_settings3d(extreme));
    CHECK(sdk::particle_capacity3d(sdk::particle_recipe3d(extreme)) <= sdk::max_particles3d);
  }
  settings.amount = std::nanf("");
  CHECK(sdk::validate_particle_settings3d(settings));
  CHECK(sdk::valid_particle_recipe3d(sdk::particle_recipe3d(settings)));
  sdk::ParticleRecipe3D broken;
  broken.layers[0].life_ms = {500, 100};
  sdk::ParticleEffect3D effect;
  CHECK(!effect.prepare(broken) && !effect.set_recipe(sdk::ParticleRecipe3D{}));
}

void a_playing_effect_can_change() {
  sdk::ParticleEffect3D effect;
  auto settings = settings_of(ParticlePreset3D::Fire);
  CHECK(effect.prepare(sdk::particle_recipe3d(settings)));
  uint32_t now = 0;
  effect.start(now, {});
  play(effect, now, 1);
  const size_t normal = effect.active_count();
  settings.amount = .25f;
  CHECK(effect.set_recipe(sdk::particle_recipe3d(settings)));
  CHECK(effect.active_count() == normal);
  play(effect, now, 2);
  CHECK(effect.active_count() > 0 && effect.active_count() < normal / 2);
  settings.amount = 0;
  CHECK(effect.set_recipe(sdk::particle_recipe3d(settings)));
  play(effect, now, 2);
  CHECK(effect.active_count() == 0);
  settings.amount = 1;
  CHECK(effect.set_recipe(sdk::particle_recipe3d(settings)));
  play(effect, now, 2);
  CHECK(effect.active_count() > normal / 2);
  // A strength that changes in every step still lets particles be born.
  for(int i = 0; i < 200; ++i) {
    settings.amount = .5f + .002f * float(i);
    CHECK(effect.set_recipe(sdk::particle_recipe3d(settings)));
    effect.update(now += step_ms);
  }
  CHECK(effect.active_count() > normal / 2);
  // Smoke has one layer, so the embers go.
  CHECK(effect.set_recipe(sdk::particle_recipe3d(settings_of(ParticlePreset3D::Smoke))));
  for(const auto &particle : drawn(effect)) CHECK(particle.shape == sdk::ParticleShape3D::Puff);
}

// ------------------------------------------------------------------------------------------------ drawing

using Pixels = std::vector<uint16_t>;
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)

// A floor and a wall with a gap above it, so particles meet near surfaces, far surfaces and the background.
struct View {
  sdk::Error3D error{};
  std::unique_ptr<sdk::Renderer3D> renderer;
  int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
  Pixels pixels = Pixels(size_t(width) * size_t(height));
  blit::Surface surface{reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(width, height)};
  sdk::Camera3DValue camera{};
  std::vector<sdk::Instance3D> scenery;
  std::vector<sdk::Billboard3D> glass;

  explicit View(bool reuse = false) {
    sdk::Config3D config;
    config.clear_color = {24, 32, 56};
    renderer = sdk::Renderer3D::create(config, error);
    CHECK(renderer);
    OK(renderer->set_depth_capture(true, error));
    if(reuse) OK(renderer->set_band_reuse(true, error));
    const std::array<sdk::Vertex3D, 4> corners{{{{-1, 0, -1}, {0, 1, 0}, 0, 0}, {{-1, 0, 1}, {0, 1, 0}, 0, 1}, {{1, 0, 1}, {0, 1, 0}, 1, 1}, {{1, 0, -1}, {0, 1, 0}, 1, 0}}};
    const std::array<uint32_t, 6> indices{{0, 1, 2, 0, 2, 3}};
    const auto mesh = renderer->create_mesh({corners.data(), 4, indices.data(), 6}, error);
    CHECK(mesh);
    sdk::Transform3DValue floor, wall;
    floor.position = {0, -.1f, 0};
    floor.scale = {4, 1, 4};
    wall.position = {0, .3f, -1};
    wall.rotation_x = wall.rotation_w = .70710678f;
    wall.scale = {1.2f, 1, .5f};
    for(const auto &pose : {floor, wall}) {
      const auto instance = renderer->create_instance(mesh, {}, error);
      CHECK(instance);
      OK(renderer->set_transform(instance, pose, error));
      OK(renderer->set_material(instance, {}, scenery.empty() ? sdk::Color3D{90, 110, 80} : sdk::Color3D{150, 90, 70}, error));
      scenery.push_back(instance);
    }
    look({0, .9f, 3.2f});
  }
  void look(sdk::Vec3D from) {
    camera.position = from;
    camera.target = {0, .5f, 0};
    camera.far_plane = 50;
    OK(renderer->set_camera(camera, error));
  }
  void draw() { OK(renderer->render_scene(surface, scenery.data(), scenery.size(), glass.data(), glass.size(), error)); }
  Pixels picture() {
    draw();
    return pixels;
  }
  Pixels depth() const { return Pixels(renderer->depth_capture(), renderer->depth_capture() + pixels.size()); }
  sdk::ParticlePicture3D target() {
    sdk::ParticlePicture3D result;
    result.pixels = pixels.data();
    result.stride = result.depth_stride = size_t(width);
    result.depth = renderer->depth_capture();
    result.width = width;
    result.height = height;
    result.shown_width = sdk::Renderer3D::screen_width() / sdk::Renderer3D::output_scale();
    result.shown_height = sdk::Renderer3D::screen_height() / sdk::Renderer3D::output_scale();
    return result;
  }
};
size_t differing(const Pixels &a, const Pixels &b) {
  CHECK(a.size() == b.size());
  size_t count = 0;
  for(size_t i = 0; i < a.size(); ++i) count += a[i] != b[i];
  return count;
}
Particles burning(ParticlePreset3D preset, float seconds) {
  sdk::ParticleEffect3D effect;
  CHECK(effect.prepare(sdk::particle_recipe3d(settings_of(preset))));
  uint32_t now = 0;
  effect.start(now, {});
  play(effect, now, seconds);
  return drawn(effect);
}
sdk::Particle3DValue dot(sdk::Vec3D position, float radius) {
  sdk::Particle3DValue particle;
  particle.position = position;
  particle.radius = radius;
  return particle;
}

// A 32x32 picture: a soft ring with a red and a blue half.
struct Ring {
  std::vector<uint16_t> pixels = std::vector<uint16_t>(32 * 32);
  std::vector<uint8_t> alpha = std::vector<uint8_t>(32 * 32);
  Ring() {
    for(int y = 0; y < 32; ++y)
      for(int x = 0; x < 32; ++x) {
        const float away = std::fabs(std::hypot(float(x) - 15.5f, float(y) - 15.5f) - 11);
        pixels[size_t(y * 32 + x)] = x < 16 ? 31 | 12 << 5 : 31 << 11 | 40 << 5;
        alpha[size_t(y * 32 + x)] = uint8_t(255 * std::max(0.0f, 1 - away / 5));
      }
  }
  sdk::Texture3DView view() const { return {pixels.data(), 32, 32, alpha.data()}; }
};
// A band of five sides, open at both ends and wider at the top.
struct Band {
  std::vector<sdk::Vertex3D> vertices;
  std::vector<uint32_t> indices;
  Band() {
    for(uint32_t i = 0; i <= 5; ++i) {
      const float turn = float(i) * 6.2831853f / 5;
      for(const float high : {0.0f, 1.0f}) {
        const float radius = .5f + high * .1f;
        vertices.push_back({{std::cos(turn) * radius, high * .4f, std::sin(turn) * radius}, {0, 1, 0}, float(i), 1 - high});
      }
      if(i < 5) for(const uint32_t corner : {0u, 1u, 2u, 2u, 1u, 3u}) indices.push_back(i * 2 + corner);
    }
  }
};
// One of every kind: facing, upright, flat and stretched pictures, a part of a picture, and two meshes.
struct Show {
  Ring ring;
  Band band;
  Particles dots = burning(ParticlePreset3D::Fire, .6f);
  std::vector<sdk::ParticleImage3DValue> images;
  std::vector<sdk::ParticleMesh3DValue> meshes;
  explicit Show(float scroll = 0) {
    for(int i = 0; i < 6; ++i) {
      sdk::ParticleImage3DValue image;
      image.picture = ring.view();
      image.position = {float(i) * .35f - 1, .35f, .1f * float(i)};
      image.half_width = .3f;
      image.half_height = .2f + .05f * float(i);
      image.facing = sdk::ParticleFacing3D(i % 4);
      image.turn = 25.0f * float(i);
      image.opacity = uint8_t(255 - i * 20);
      image.glow = uint8_t(i * 50);
      image.color = {255, uint8_t(255 - i * 30), 200};
      if(i == 3) image.axis = {.3f, .2f, .5f};
      if(i == 4) {
        image.source_x = 8;
        image.source_width = 16;
        image.source_height = 24;
      }
      images.push_back(image);
    }
    // Large, flat and under the camera.
    images[2].half_width = images[2].half_height = 3;
    images[2].position = {0, .02f, 1};
    images[2].scroll_u = scroll;
    for(int i = 0; i < 2; ++i) {
      sdk::ParticleMesh3DValue mesh;
      mesh.vertices = band.vertices.data();
      mesh.vertex_count = band.vertices.size();
      mesh.indices = band.indices.data();
      mesh.index_count = band.indices.size();
      if(!i) mesh.picture = ring.view();
      mesh.pose.m = {1.5f, 0, 0, float(i) * .5f, 0, 1, 0, .1f, 0, 0, 1.5f, 0};
      mesh.opacity = 150;
      mesh.glow = uint8_t(i * 255);
      mesh.scroll_v = scroll;
      meshes.push_back(mesh);
    }
  }
  sdk::ParticleList3D list() const { return {dots.data(), dots.size(), images.data(), images.size(), meshes.data(), meshes.size()}; }
  static sdk::ParticleLimits3D room() {
    sdk::ParticleLimits3D limits;
    limits.images = 8;
    limits.meshes = 2;
    limits.mesh_triangles = 20;
    return limits;
  }
};

void nothing_changes_without_particles() {
  Pixels plain;
  {
    View view;
    plain = view.picture();
    CHECK(view.renderer->stats().particles == 0);
  }
  View view;
  sdk::Particle3DValue one = dot({0, .5f, 0}, .2f);
  CHECK(!view.renderer->set_particles(&one, 1, view.error) && view.error == sdk::Error3D::CapacityExceeded);
  CHECK(view.renderer->prepare_particles({4}, view.error));
  CHECK(view.picture() == plain);
  CHECK(view.renderer->set_particles(&one, 1, view.error));
  CHECK(differing(view.picture(), plain) > 100);
  CHECK(view.renderer->set_particles(nullptr, 0, view.error));
  CHECK(view.picture() == plain);
  one.position.y = std::nanf("");
  CHECK(!view.renderer->set_particles(&one, 1, view.error) && view.error == sdk::Error3D::InvalidTransform);
  CHECK(!view.renderer->prepare_particles({5000}, view.error) && view.error == sdk::Error3D::InvalidConfig);
  CHECK(view.picture() == plain);
}

// Renderer3D draws in bands, on two lanes when the build has them; ParticlePainter3D draws the whole picture
// on one thread. Equal pictures mean that neither bands nor lanes change a pixel.
void bands_and_lanes_draw_the_same_as_one_pass() {
  View view;
  sdk::ParticlePainter3D painter;
  CHECK(view.renderer->prepare_particles({256}, view.error));
  CHECK(painter.prepare({256}));
  for(const auto from : {sdk::Vec3D{0, .9f, 3.2f}, sdk::Vec3D{.6f, .7f, .8f}, sdk::Vec3D{-3, 4, 9}}) {
    view.look(from);
    for(const auto preset : presets) {
      const auto particles = burning(preset, .7f);
      CHECK(view.renderer->set_particles(nullptr, 0, view.error));
      const auto plain = view.picture();
      const auto depth = view.depth();
      painter.draw(view.target(), view.camera, particles.data(), particles.size());
      const auto painted = view.pixels;
      CHECK(view.renderer->set_particles(particles.data(), particles.size(), view.error));
      const auto rendered = view.picture();
      CHECK(rendered == painted);
      CHECK(differing(rendered, plain) > 20);
      // Particles hide nothing that is drawn later.
      CHECK(view.depth() == depth);
      // A copy of the depth with 1 added is what a warp leaves.
      auto keys = depth;
      for(auto &key : keys) ++key;
      view.pixels = plain;
      auto target = view.target();
      target.depth = keys.data();
      target.depth_offset = 1;
      painter.draw(target, view.camera, particles.data(), particles.size());
      CHECK(view.pixels == rendered);
    }
  }
}

void scenery_hides_particles_and_near_surfaces_fade_them() {
  View view;
  CHECK(view.renderer->prepare_particles({4}, view.error));
  const auto plain = view.picture();
  // The wall stands at z = -1 from x -1.2 to 1.2 and reaches y 0.8.
  auto hidden = dot({0, .4f, -1.6f}, .2f);
  CHECK(view.renderer->set_particles(&hidden, 1, view.error));
  CHECK(view.picture() == plain);
  const auto brightness_at = [&](float z) {
    auto particle = dot({0, .4f, z}, .2f);
    particle.glow = 255;
    CHECK(view.renderer->set_particles(&particle, 1, view.error));
    const auto picture = view.picture();
    long long sum = 0;
    for(size_t i = 0; i < picture.size(); ++i) sum += ((picture[i] >> 5) & 63) - ((plain[i] >> 5) & 63);
    return sum;
  };
  // Free, half a radius in front of the wall, and just in front of it.
  const auto free = brightness_at(-.5f), close = brightness_at(-.9f), touching = brightness_at(-.99f);
  CHECK(free > close && close > touching && touching > 0);
}

// Fog takes strength from a particle by its distance and hides it past the end, however it is drawn.
void particles_fade_into_fog() {
  View view;
  sdk::ParticlePainter3D painter;
  CHECK(view.renderer->prepare_particles({4}, view.error));
  CHECK(view.renderer->prepare_environment(view.error));
  CHECK(painter.prepare({4}));
  // The particle is about 3.2 units away.
  auto particle = dot({0, .5f, 0}, .2f);
  particle.glow = 255;
  const auto added = [&](float start, float end) {
    sdk::Environment3DValue around;
    around.fog.enabled = end > 0;
    around.fog.start = start;
    around.fog.end = end;
    around.fog.color = {40, 50, 70};
    CHECK(view.renderer->set_environment(around, view.error));
    CHECK(view.renderer->set_particles(nullptr, 0, view.error));
    const auto plain = view.picture();
    auto target = view.target();
    target.fog = around.fog;
    painter.draw(target, view.camera, &particle, 1);
    const auto painted = view.pixels;
    CHECK(view.renderer->set_particles(&particle, 1, view.error));
    const auto rendered = view.picture();
    CHECK(rendered == painted);
    long long sum = 0;
    for(size_t i = 0; i < rendered.size(); ++i) sum += (rendered[i] >> 5 & 63) - (plain[i] >> 5 & 63);
    return sum;
  };
  const auto clear = added(0, 0), before = added(4, 8), thin = added(2, 8), thick = added(1, 4), past = added(1, 3);
  CHECK(clear > 0 && before > clear * 9 / 10 && before < clear * 11 / 10);
  CHECK(thin < before && thick < thin && thick > 0);
  CHECK(past == 0);
}

void particles_and_alpha_billboards_are_sorted_together() {
  View view;
  CHECK(view.renderer->prepare_particles({4}, view.error));
  const uint16_t blue = 31u << 11;
  const std::vector<uint16_t> texels(64, blue);
  const std::vector<uint8_t> alpha(64, 255);
  const auto texture = view.renderer->create_texture({texels.data(), 8, 8, alpha.data()}, view.error);
  CHECK(texture);
  const auto pane = view.renderer->create_billboard(texture, view.error);
  CHECK(pane);
  sdk::Billboard3DValue value;
  value.blend = sdk::BillboardBlend3D::Alpha;
  value.mode = sdk::BillboardMode3D::Camera;
  value.pivot_y = .5f;
  sdk::Transform3DValue pose;
  pose.position = {0, .5f, 0};
  CHECK(view.renderer->set_billboard(pane, sdk::affine3d(pose), value, view.error));
  view.glass.push_back(pane);
  const auto glass = view.picture();
  // An opaque pane in front hides the particle completely; behind the particle it does not.
  auto particle = dot({0, .5f, -.5f}, .1f);
  CHECK(view.renderer->set_particles(&particle, 1, view.error));
  CHECK(view.picture() == glass);
  particle.position.z = .5f;
  CHECK(view.renderer->set_particles(&particle, 1, view.error));
  // Its disc is about 1/400 of the picture, at any render size.
  CHECK(differing(view.picture(), glass) > size_t(view.width) * size_t(view.height) / 1000);
}

void a_close_effect_keeps_within_its_pixels() {
  View view;
  // A third of the picture.
  const uint32_t limit = uint32_t(view.width * view.height / 3);
  CHECK(view.renderer->prepare_particles({256, limit}, view.error));
  const auto particles = burning(ParticlePreset3D::Explosion, .25f);
  CHECK(view.renderer->set_particles(particles.data(), particles.size(), view.error));
  view.look({0, .9f, 12});
  view.draw();
  auto stats = view.renderer->stats();
  CHECK(stats.particles == particles.size() && stats.shrunk_particles == 0 && stats.particle_pixels < limit);
  const auto before = stats.particle_pixels;
  CHECK(before > 0);
  uint32_t largest = 0;
  for(float z = 6; z > 0; z -= .1f) {
    view.look({0, .9f, z});
    view.draw();
    stats = view.renderer->stats();
    CHECK(stats.particle_pixels <= limit);
    largest = std::max(largest, stats.particle_pixels);
    if(stats.shrunk_particles) CHECK(stats.particle_pixels > limit * 9 / 10);
  }
  // The limit was reached on the way.
  CHECK(largest > limit * 9 / 10);
}

void reused_bands_show_the_right_particles() {
  // Only one renderer can exist at a time.
  std::vector<Pixels> pictures[2];
  uint32_t reused = 0;
  for(const bool reuse : {false, true}) {
    View view(reuse);
    Show show;
    CHECK(view.renderer->prepare_particles(Show::room(), view.error));
    sdk::ParticleEffect3D sparks;
    CHECK(sparks.prepare(sdk::particle_recipe3d(settings_of(ParticlePreset3D::Sparks))));
    uint32_t now = 0;
    sparks.start(now, {});
    Particles particles(sparks.capacity());
    for(int i = 0; i < 40; ++i) {
      // The effect stands still on every other frame.
      if(i % 4 < 2) sparks.update(now += step_ms);
      const size_t count = sparks.write(particles.data(), particles.size());
      auto list = show.list();
      list.particles = particles.data();
      list.particle_count = count;
      // The picture on the ground changes now and then too.
      show.images[2].turn = float(i / 8);
      CHECK(view.renderer->set_particles(list, view.error));
      pictures[reuse].push_back(view.picture());
      reused += view.renderer->stats().reused_bands;
    }
  }
  CHECK(pictures[0] == pictures[1]);
  CHECK(reused > 0);
}

// A guard band widens the frame around the same view, so its middle must look the same.
void a_wider_frame_shows_the_same_particles() {
  constexpr int width = 320, height = 240, guard = 16, wide = width + 2 * guard, tall = height + 3 * guard / 2;
  sdk::ParticlePainter3D painter;
  CHECK(painter.prepare({256, 40000}));
  sdk::Camera3DValue camera;
  camera.target = {0, .5f, 0};
  size_t wrong = 0, drawn_pixels = 0;
  for(const float distance : {1.0f, 2.5f, 7.0f}) {
    camera.position = {.3f, .8f, distance};
    for(const auto preset : presets) {
      const auto particles = burning(preset, .5f);
      Pixels small(size_t(width) * height), large(size_t(wide) * tall), depth(size_t(wide) * tall);
      painter.draw({small.data(), width, depth.data(), width, 0, width, height, width, height}, camera, particles.data(), particles.size());
      const auto wider = sdk::guard_band_camera3d(camera, width, height, wide, tall);
      painter.draw({large.data(), wide, depth.data(), wide, 0, wide, tall, width, height}, wider, particles.data(), particles.size());
      for(int y = 0; y < height; ++y)
        for(int x = 0; x < width; ++x) {
          const uint16_t a = small[size_t(y * width + x)], b = large[size_t((y + (tall - height) / 2) * wide + x + guard)];
          wrong += a != b;
          drawn_pixels += a != 0;
        }
    }
  }
  // Rounding in the wider camera moves an edge now and then.
  CHECK(wrong * 500 < drawn_pixels);
}

void pictures_and_meshes_draw_the_same_in_bands_and_in_one_pass() {
  const Show show(.3f);
  View view;
  sdk::ParticlePainter3D painter;
  CHECK(view.renderer->prepare_particles(Show::room(), view.error));
  CHECK(painter.prepare(Show::room()));
  // From afar, close by, and from inside the bands.
  for(const auto from : {sdk::Vec3D{0, .9f, 3.2f}, sdk::Vec3D{.9f, .6f, 1.2f}, sdk::Vec3D{.1f, .3f, .2f}, sdk::Vec3D{-3, 4, 9}}) {
    view.look(from);
    CHECK(view.renderer->set_particles(sdk::ParticleList3D{}, view.error));
    const auto plain = view.picture();
    const auto depth = view.depth();
    painter.draw(view.target(), view.camera, show.list());
    const auto painted = view.pixels;
    CHECK(view.renderer->set_particles(show.list(), view.error));
    const auto rendered = view.picture();
    CHECK(rendered == painted);
    CHECK(view.renderer->stats().particle_images >= 2);
    CHECK(differing(rendered, plain) > 200);
    CHECK(view.depth() == depth);
    auto keys = depth;
    for(auto &key : keys) ++key;
    view.pixels = plain;
    auto target = view.target();
    target.depth = keys.data();
    target.depth_offset = 1;
    painter.draw(target, view.camera, show.list());
    CHECK(view.pixels == rendered);
  }
}

// A flat picture against the billboard with the same four corners.
void a_flat_picture_lies_where_a_billboard_does() {
  const Ring ring;
  View view;
  CHECK(view.renderer->prepare_particles(Show::room(), view.error));
  const auto plain = view.picture();
  sdk::ParticleImage3DValue image;
  image.picture = ring.view();
  image.position = {0, .3f, .5f};
  image.half_width = .8f;
  image.half_height = .5f;
  image.facing = sdk::ParticleFacing3D::Flat;
  image.axis = {0, 0, 1};
  sdk::ParticleList3D list;
  list.images = &image;
  list.image_count = 1;
  CHECK(view.renderer->set_particles(list, view.error));
  const auto pictured = view.picture();
  CHECK(view.renderer->set_particles(sdk::ParticleList3D{}, view.error));
  const auto texture = view.renderer->create_texture(ring.view(), view.error);
  const auto pane = view.renderer->create_billboard(texture, view.error);
  sdk::Billboard3DValue value;
  value.blend = sdk::BillboardBlend3D::Alpha;
  value.mode = sdk::BillboardMode3D::Fixed;
  value.width = 1.6f;
  value.height = 1;
  value.pivot_y = .5f;
  sdk::Transform3DValue pose;
  pose.position = image.position;
  CHECK(view.renderer->set_billboard(pane, sdk::affine3d(pose), value, view.error));
  view.glass.push_back(pane);
  const auto billboard = view.picture();
  const size_t shown = differing(billboard, plain);
  // Rounding moves a texel now and then.
  CHECK(shown > 500 && differing(billboard, pictured) * 20 < shown);
}

void triangles_of_a_mesh_leave_no_gap_and_never_overlap() {
  View view;
  CHECK(view.renderer->prepare_particles(Show::room(), view.error));
  const auto plain = view.picture();
  sdk::ParticleImage3DValue image;
  const uint16_t white = 0xffff;
  image.picture = {&white, 1, 1, nullptr};
  image.facing = sdk::ParticleFacing3D::Flat;
  image.axis = {.2f, .9f, .3f};
  image.right = {1, 0, .2f};
  image.half_width = image.half_height = 2;
  image.position = {0, .6f, 1};
  image.opacity = 90;
  sdk::ParticleList3D list;
  list.images = &image;
  list.image_count = 1;
  CHECK(view.renderer->set_particles(list, view.error));
  const auto whole = view.picture();
  CHECK(differing(whole, plain) > 1000);
  // The same square as eight triangles around its middle.
  sdk::Vec3D axis = image.axis, across = image.right;
  CHECK(sdk::vec3d_normalize(axis));
  const float lean = float(sdk::vec3d_dot(across, axis));
  across = {across.x - axis.x * lean, across.y - axis.y * lean, across.z - axis.z * lean};
  CHECK(sdk::vec3d_normalize(across));
  const sdk::Vec3D up = sdk::vec3d_cross(axis, across);
  std::vector<sdk::Vertex3D> vertices{{}};
  std::vector<uint32_t> indices;
  constexpr float corners[8][2] = {{-2, -2}, {0, -2}, {2, -2}, {2, 0}, {2, 2}, {0, 2}, {-2, 2}, {-2, 0}};
  for(uint32_t i = 0; i < 8; ++i) {
    const float a = corners[i][0], b = corners[i][1];
    vertices.push_back({{across.x * a + up.x * b, across.y * a + up.y * b, across.z * a + up.z * b}, {0, 1, 0}, 0, 0});
    for(const uint32_t corner : {0u, i + 1, i == 7 ? 1u : i + 2}) indices.push_back(corner);
  }
  sdk::ParticleMesh3DValue mesh;
  mesh.vertices = vertices.data();
  mesh.vertex_count = vertices.size();
  mesh.indices = indices.data();
  mesh.index_count = indices.size();
  mesh.pose.m[3] = image.position.x;
  mesh.pose.m[7] = image.position.y;
  mesh.pose.m[11] = image.position.z;
  mesh.opacity = image.opacity;
  sdk::ParticleList3D meshes;
  meshes.meshes = &mesh;
  meshes.mesh_count = 1;
  CHECK(view.renderer->set_particles(meshes, view.error));
  // Only rounding along the outline may differ; a gap or a second coat would show along every inner edge.
  CHECK(differing(view.picture(), whole) < 12);
}

void scenery_hides_pictures_and_bad_ones_are_refused() {
  const Show show;
  View view;
  const auto plain = view.picture();
  CHECK(view.renderer->prepare_particles(Show::room(), view.error));
  auto image = show.images[0];
  // Behind the wall.
  image.position = {0, .4f, -1.6f};
  sdk::ParticleList3D list;
  list.images = &image;
  list.image_count = 1;
  CHECK(view.renderer->set_particles(list, view.error));
  CHECK(view.picture() == plain);
  // One that counts as closer shows in front of the wall, in the same place.
  image.closer = 4;
  CHECK(view.renderer->set_particles(list, view.error));
  const auto closer = view.picture();
  CHECK(differing(closer, plain) > 50);
  auto hidden = dot({0, .4f, -1.6f}, .2f);
  hidden.closer = 4;
  CHECK(view.renderer->set_particles(&hidden, 1, view.error));
  CHECK(differing(view.picture(), plain) > 50);
  image.closer = 1;
  CHECK(view.renderer->set_particles(list, view.error));
  const auto refused = [&](sdk::Error3D reason) {
    CHECK(!view.renderer->set_particles(list, view.error) && view.error == reason);
    CHECK(view.picture() == plain);
  };
  image.picture.width = 24;
  refused(sdk::Error3D::InvalidTexture);
  image = show.images[4];
  image.source_x = 20;
  refused(sdk::Error3D::InvalidTexture);
  image = show.images[0];
  image.position.y = std::nanf("");
  refused(sdk::Error3D::InvalidTransform);
  list = show.list();
  list.image_count = 9;
  list.images = show.images.data();
  refused(sdk::Error3D::CapacityExceeded);
  auto mesh = show.meshes[0];
  list = {};
  list.meshes = &mesh;
  list.mesh_count = 1;
  mesh.vertex_count = 4;
  refused(sdk::Error3D::InvalidMesh);
  // A whole turn of the picture changes nothing, half of one does.
  const Show still, turned(1), half(.5f);
  CHECK(view.renderer->set_particles(still.list(), view.error));
  const auto first = view.picture();
  CHECK(view.renderer->set_particles(half.list(), view.error));
  CHECK(differing(view.picture(), first) > 200);
  CHECK(view.renderer->set_particles(turned.list(), view.error));
  CHECK(differing(view.picture(), first) < 200);
}

// Close pictures that face the camera shrink, and one on the ground does not.
void only_facing_pictures_shrink() {
  const Ring ring;
  View view;
  auto limits = Show::room();
  limits.pixels = uint32_t(view.width * view.height / 4);
  CHECK(view.renderer->prepare_particles(limits, view.error));
  std::vector<sdk::ParticleImage3DValue> images(6);
  for(size_t i = 0; i < images.size(); ++i) {
    images[i].picture = ring.view();
    images[i].position = {0, .5f, float(i) * .1f};
    images[i].half_width = images[i].half_height = 1;
  }
  sdk::ParticleList3D list;
  list.images = images.data();
  list.image_count = images.size();
  CHECK(view.renderer->set_particles(list, view.error));
  view.draw();
  auto stats = view.renderer->stats();
  CHECK(stats.shrunk_particles == 6 && stats.particle_pixels <= limits.pixels && stats.particle_pixels > limits.pixels * 9 / 10);
  for(auto &image : images) image.facing = sdk::ParticleFacing3D::Flat;
  CHECK(view.renderer->set_particles(list, view.error));
  view.draw();
  stats = view.renderer->stats();
  CHECK(stats.shrunk_particles == 0 && stats.particle_images == 6);
}

void nothing_allocates_while_playing() {
  View view;
  const Show show(.2f);
  auto limits = Show::room();
  limits.particles = 512;
  CHECK(view.renderer->prepare_particles(limits, view.error));
  sdk::ParticlePainter3D painter;
  CHECK(painter.prepare(limits));
  sdk::ParticleEffect3D effect;
  auto settings = settings_of(ParticlePreset3D::Explosion);
  settings.amount = 4;
  CHECK(effect.prepare(sdk::particle_recipe3d(settings)));
  Particles particles(effect.capacity());
  view.draw();
  const size_t before = test_support::allocations;
  uint32_t now = 0;
  effect.start(now, {});
  for(int i = 0; i < 60; ++i) {
    for(int step = 0; step < 5; ++step) effect.update(now += step_ms);
    if(i % 20 == 10) effect.burst();
    settings.preset = presets[size_t(i) / 10 % 5];
    if(i % 10 == 9) CHECK(effect.set_recipe(sdk::particle_recipe3d(settings)));
    const size_t count = effect.write(particles.data(), particles.size());
    CHECK(view.renderer->set_particles(particles.data(), count, view.error));
    view.draw();
    painter.draw(view.target(), view.camera, particles.data(), count);
    CHECK(view.renderer->set_particles(show.list(), view.error));
    view.draw();
    painter.draw(view.target(), view.camera, show.list());
  }
  CHECK(test_support::allocations == before);
}
}

int main() {
  a_seed_repeats_every_particle();
  the_reserved_pool_is_enough_and_never_exceeded();
  a_full_pool_drops_births_and_counts_them();
  one_play_ends_and_a_burst_plays_it_again();
  a_loop_goes_on_until_it_is_stopped();
  particles_follow_the_pose_they_were_born_with();
  particles_start_in_their_shape_and_fly_their_way();
  particles_land_follow_turn_and_grow_as_asked();
  settings_shape_the_effect();
  a_playing_effect_can_change();
  nothing_changes_without_particles();
  bands_and_lanes_draw_the_same_as_one_pass();
  scenery_hides_particles_and_near_surfaces_fade_them();
  particles_fade_into_fog();
  particles_and_alpha_billboards_are_sorted_together();
  a_close_effect_keeps_within_its_pixels();
  reused_bands_show_the_right_particles();
  a_wider_frame_shows_the_same_particles();
  pictures_and_meshes_draw_the_same_in_bands_and_in_one_pass();
  a_flat_picture_lies_where_a_billboard_does();
  triangles_of_a_mesh_leave_no_gap_and_never_overlap();
  scenery_hides_pictures_and_bad_ones_are_refused();
  only_facing_pictures_shrink();
  nothing_allocates_while_playing();
  std::puts("particles passed");
}
