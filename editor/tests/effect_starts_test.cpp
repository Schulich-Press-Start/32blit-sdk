// Starting points for 3D effects, effect files made from a ParticleEmitter3D, and from 2D effects.
#include "../vfx3d_starts.hpp"
#include "check.hpp"
#include "../../libs/game_scene/scene_3d_assets.hpp"
#include "../../libs/game_scene/project_assets.hpp"

#include <cmath>
#include <fstream>

namespace {
  using namespace sdk::detail;
  using namespace editor;
  bool near(float a, float b) { return std::fabs(a - b) < 1e-4f * (1 + std::fabs(a)); }
  bool same(blit::ParticleRange a, blit::ParticleRange b) { return near(a.min, b.min) && near(a.max, b.max); }
  bool same(blit::ParticleColor a, blit::ParticleColor b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

  // Every starting point is a valid file whose pictures and meshes the SDK loads.
  void starting_points_are_complete() {
    test::TemporaryFolder folder{"blit-effect-starts"};
    const auto root = std::filesystem::canonical(folder.root);
    for(size_t i = 0; i < effect_starts3d().size(); ++i) {
      const auto effect = make_effect_start3d(i);
      const auto json = write_vfx3d_descriptor(effect);
      CHECK(write_vfx3d_descriptor(read_vfx3d_descriptor(json)) == json);
      CHECK(effect.name == effect_starts3d()[i].name);
      add_effect_start_files(root, effect_start_files3d(effect));
      sdk::ProjectAssets assets(root);
      for(const auto &layer : effect.layers) {
        if(layer.picture == Vfx3DPicture::Texture) CHECK(assets.decal3d(layer.asset));
        if(layer.picture == Vfx3DPicture::Mesh) CHECK(assets.mesh3d(layer.asset));
      }
    }
  }

  void files_of_the_project_stay() {
    test::TemporaryFolder folder{"blit-effect-files"};
    const auto root = std::filesystem::canonical(folder.root);
    const auto files = effect_start_files3d(make_effect_start3d(6));
    CHECK(files.size() > 2);
    add_effect_start_files(root, files);
    { std::ofstream(root / "assets/vfx/ring.png") << "mine"; }
    add_effect_start_files(root, files);
    std::ifstream kept(root / "assets/vfx/ring.png");
    std::string text;
    kept >> text;
    CHECK(text == "mine");
  }

  // An effect file plays what the component played, number by number.
  void an_emitter_becomes_the_same_particles() {
    for(uint32_t preset = 0; preset < 5; ++preset) for(const bool loop : {false, true}) {
      sdk::ParticleEmitter3D emitter;
      emitter.preset = sdk::ParticlePreset3D(preset);
      emitter.loop = loop;
      emitter.size = 2;
      emitter.amount = 1.5f;
      emitter.seed = 7;
      const auto recipe = sdk::particle_recipe3d(sdk::to_particle_settings3d(emitter));
      const auto effect = read_vfx3d_descriptor(write_vfx3d_descriptor(make_emitter_effect3d(emitter, "Test")));
      CHECK(effect.layers.size() == recipe.layer_count && effect.loop == loop);
      for(size_t i = 0; i < effect.layers.size(); ++i) {
        const auto played = vfx3d_recipe(effect, effect.layers[i]);
        const auto &a = played.layers[0], &b = recipe.layers[i];
        CHECK(played.loop == recipe.loop && (loop || b.rate == 0 || played.duration_ms == recipe.duration_ms));
        CHECK(a.shape == b.shape && a.burst == b.burst && (!loop || !b.burst || a.burst_every_ms == b.burst_every_ms));
        CHECK(near(a.rate, b.rate) && near(a.radius, b.radius) && near(a.spread, b.spread) && near(a.lift, b.lift) && near(a.drag, b.drag));
        CHECK(same(a.life_ms, b.life_ms) && same(a.speed, b.speed) && same(a.size, b.size) && near(a.end_size, b.end_size));
        CHECK(near(a.streak_ms, b.streak_ms) && near(a.glow, b.glow) && near(a.end_glow, b.end_glow));
        CHECK(same(a.color, b.color) && same(a.end_color, b.end_color) && a.stop_count == b.stop_count);
        // The random numbers a layer of one ParticleEffect3D gets.
        CHECK(effect.layers[i].seed == emitter.seed + uint32_t(i) * 0x9e3779b9u);
      }
    }
  }

  void a_2d_effect_keeps_its_proportions() {
    VfxDescriptor flat;
    flat.name = "Flat";
    flat.duration_ms = 500;
    VfxLayer picture{"assets/star"};
    picture.x = -16;
    picture.y = -48;
    flat.layers.push_back(picture);
    VfxLayer rain;
    rain.disc_count = 1;
    rain.start_ms = 100;
    rain.particles = blit::ParticleConfig{};
    rain.particles->speed = {64, 96};
    // Straight up on the screen, 30 degrees to each side.
    rain.particles->direction = {-1.5707963f - .5235988f, -1.5707963f + .5235988f};
    rain.particles->gravity = blit::Vec2(0, 320);
    rain.particles->size = {2, 4};
    flat.layers.push_back(rain);
    const auto effect = make_effect_from_2d(flat, 32, [](const std::string &) { return std::pair<float, float>(32.0f, 16.0f); });
    const auto json = write_vfx3d_descriptor(effect);
    CHECK(write_vfx3d_descriptor(read_vfx3d_descriptor(json)) == json);
    const auto &star = effect.layers[0];
    CHECK(star.kind == Vfx3DKind::Show && near(star.show.life.size, .5f) && near(star.offset.x, 0) && near(star.offset.y, 1.25f));
    const auto &drops = effect.layers[1];
    CHECK(drops.start_ms == 100 && near(drops.particles.direction.y, 1) && std::fabs(drops.particles.direction.x) < 1e-3f);
    CHECK(near(drops.particles.spread, 30) && near(drops.particles.lift, -10) && near(drops.particles.size.max, 4 / 32.0f));
    CHECK(drops.particles.speed.min > 1.9f && drops.particles.speed.max < 3.3f);
  }
}

int main() {
  starting_points_are_complete();
  files_of_the_project_stay();
  an_emitter_becomes_the_same_particles();
  a_2d_effect_keeps_its_proportions();
  std::puts("effect starts passed");
}
