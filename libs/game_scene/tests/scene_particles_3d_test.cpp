// ParticleEmitter3D and Vfx3D in a running Scene3D, and through every frame mode of Reprojection3D.
#include "reprojection_3d.hpp"
#include "scene_3d.hpp"
#include "project_assets.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"
#include "graphics/surface.hpp"
#include "../../tests/support/allocation_guard.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  // A wall far behind the effects and a card beside them.
  const std::string scenery =
    "scene 1 Particles\n"
    "entity camera\n Transform3D y=.6 z=4\n Camera3D far_plane=30\n"
    "entity sun\n Transform3D\n Light3D intensity=1\n"
    "entity wall\n Transform3D z=-3 scale_x=6 scale_y=5\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json lighting=0\n"
    "entity card\n Transform3D x=-1 z=1 scale_x=.3 scale_y=.5\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n";

  struct Project {
    std::filesystem::path root;
    Project() {
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      root = std::filesystem::temp_directory_path() / ("blit-particles-" + std::to_string(stamp));
      std::filesystem::create_directories(root / "assets");
      put("assets/quad.mesh.json",
          "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],"
          "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
      put("assets/red.material.json", "{\"version\":1,\"color\":[255,0,0]}");
      put("assets/green.material.json", "{\"version\":1,\"color\":[0,90,40]}");
      // Particles drawn as soft balls, and as a mesh that is see-through at the end; one growing mesh.
      put("assets/fire.vfx3d.json", R"({"name":"Fire","duration_ms":1000,"loop":true,"layers":[
        {"look":"soft","particles":{"rate":20,"lifetime_ms":[500,700],"speed":[1,1.5],"size":[0.1,0.2],"glow":1,"color":[255,120,40,255],"end_color":[255,30,0,0]}},
        {"mesh":"assets/quad.mesh.json","seed":4,"particles":{"rate":6,"lifetime_ms":[500,700],"speed":[0.6,1],"size":[0.05,0.1],"angular_velocity":[90,180],"color":[255,80,0,255],"end_color":[255,0,0,0]}},
        {"mesh":"assets/quad.mesh.json","show":{"duration_ms":500,"every_ms":500,"size":0.1,"end_size":3,"move":[0,1,0],"angular_velocity":90,"color":[255,80,0,200],"end_color":[255,0,0,0]}}]})");
      put("assets/hit.vfx3d.json", R"({"name":"Hit","duration_ms":200,"layers":[
        {"look":"spark","particles":{"burst":10,"lifetime_ms":[300,300],"speed":[1,2],"size":[0.05,0.05],"color":[255,255,255,255]}}]})");
      put("assets/lamp.vfx3d.json", R"({"name":"Lamp","duration_ms":1000,"loop":true,"layers":[
        {"light":{"range":6,"strength":2,"color":[255,0,0,255]}}]})");
      put("assets/shaft.vfx3d.json", R"({"name":"Shaft","duration_ms":1000,"loop":true,"layers":[
        {"beam":{"length":1.5,"width":0.5,"end_width":0.8,"color":[255,255,255,200]}}]})");
      // Opaque chunks are ordinary meshes.
      put("assets/debris.vfx3d.json", R"({"name":"Debris","duration_ms":200,"layers":[
        {"mesh":"assets/quad.mesh.json","particles":{"burst":6,"lifetime_ms":[600,600],"speed":[0.5,1],"size":[0.15,0.15],"color":[255,0,0,255]}}]})");
    }
    ~Project() { std::error_code ignored; std::filesystem::remove_all(root, ignored); }
    void put(const char *path, const std::string &text) const {
      std::ofstream stream(root / path, std::ios::binary);
      stream << text;
    }
  };

  struct Runtime {
    Project project;
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::World world{16};
    sdk::ComponentPool<sdk::Name> names{world, 16};
    sdk::ComponentPool<sdk::Transform3D> transforms{world, 16};
    sdk::ComponentPool<sdk::MeshRenderer3D> meshes{world, 16};
    sdk::ComponentPool<sdk::Camera3D> cameras{world, 16};
    sdk::ComponentPool<sdk::Light3D> lights{world, 16};
    sdk::ComponentPool<sdk::Parent3D> parents{world, 16};
    sdk::ComponentPool<sdk::Motion3D> motions{world, 16};
    sdk::ComponentPool<sdk::Zone3D> zones{world, 16};
    sdk::ComponentPool<sdk::PostFx3D> post_effects{world, 16};
    sdk::ComponentPool<sdk::ParticleEmitter3D> emitters{world, 16};
    sdk::ComponentPool<sdk::Vfx3D> effects{world, 16};
    sdk::ComponentPool<sdk::Fog3D> fogs{world, 16};
    sdk::ComponentPool<sdk::Weather3D> weathers{world, 16};
    sdk::ComponentPool<sdk::Collider3D> colliders{world, 16};
    sdk::ComponentPool<sdk::RoundShadow3D> round_shadows{world, 16};
    sdk::Scene3D scene{config()};
    sdk::SceneRuntime scenes;
    std::vector<std::shared_ptr<const std::string>> sources;
    sdk::SceneError error;
    uint32_t now = 0;

    static sdk::Scene3DConfig config() {
      sdk::Scene3DConfig result;
      result.renderer = {8, 8, 8, 64 * 1024, {0, 0, 32}};
      result.max_objects = 16;
      result.max_draws = 8;
      result.max_particles = 300;
      return result;
    }
    Runtime() : assets(std::make_shared<sdk::ProjectAssets>(project.root)), scenes(world, {16, 160, 768, 4}, {this, read, finish, prepare, restore}) {}
    static bool read(void *context, std::string_view path, std::string_view &text) {
      auto &self = *static_cast<Runtime *>(context);
      self.sources.push_back(self.assets->text(path));
      text = *self.sources.back();
      return true;
    }
    static bool prepare(void *context, const sdk::SceneDocument &document, sdk::SceneError &error) {
      auto &self = *static_cast<Runtime *>(context);
      return self.scene.prepare(document, self.assets, error);
    }
    static bool restore(void *context, const sdk::SceneDocument &snapshot, const sdk::SceneDocument &catalogue, sdk::SceneError &error) {
      auto &self = *static_cast<Runtime *>(context);
      return self.scene.prepare(snapshot, self.assets, error, true, &catalogue);
    }
    static void finish(void *context, bool success) noexcept {
      auto &self = *static_cast<Runtime *>(context);
      self.scene.finish(success, success ? &self.scenes : nullptr);
      self.sources.clear();
    }
    // Loads the scenery plus more entities under a new name, so nothing is cached.
    bool load(const std::string &more) {
      static int count = 0;
      const std::string name = "scene" + std::to_string(++count) + ".scene";
      project.put(name.c_str(), scenery + more);
      if(!scenes.load(name.c_str(), error)) return false;
      scene.reset_clock(now);
      return true;
    }
    void play(float seconds) {
      for(int i = 0; i < int(seconds * 100 + .5f); ++i) scene.update(now += 10);
    }
  };

  struct Screen {
    std::vector<uint16_t> pixels;
    blit::Surface surface;
    Screen() : pixels(size_t(sdk::Renderer3D::screen_width()) * sdk::Renderer3D::screen_height()),
               surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565,
                       blit::Size(sdk::Renderer3D::screen_width(), sdk::Renderer3D::screen_height())) {}
  };
  std::vector<uint16_t> picture(Runtime &runtime, const sdk::Camera3DValue *camera = nullptr) {
    Screen screen;
    sdk::Error3D error = sdk::Error3D::None;
    EXPECT_TRUE(runtime.scene.render(screen.surface, error, camera)) << sdk::error_text(error);
    return screen.pixels;
  }
  size_t differing(const std::vector<uint16_t> &a, const std::vector<uint16_t> &b) {
    size_t count = 0;
    for(size_t i = 0; i < a.size(); ++i) count += a[i] != b[i];
    return count;
  }
  sdk::Camera3DValue camera_at(float x) {
    sdk::Camera3DValue camera;
    camera.position = {x, .6f, 4};
    camera.target = {x, .6f, 0};
    camera.far_plane = 30;
    return camera;
  }
  const std::string fire = "entity effect\n Transform3D\n ParticleEmitter3D\n";
  const std::string burning = "entity effect\n Transform3D\n Vfx3D asset=assets/fire.vfx3d.json\n";
  const std::string fog_and_rain = "entity air\n Fog3D start=2 end=9 r=60 g=70 b=90\n Weather3D amount=1\n";
}

TEST(SceneParticles3D, AnEffectAddedToAnEntityPlaysAndRepeatsFromItsSeed) {
  std::vector<std::vector<uint16_t>> pictures[3];
  for(int run = 0; run < 3; ++run) {
    Runtime runtime;
    // The clock a game starts at does not matter.
    runtime.now = run == 1 ? 123450 : 0;
    ASSERT_TRUE(runtime.load(run == 2 ? "entity effect\n Transform3D\n ParticleEmitter3D seed=9\n" : fire)) << runtime.error.message;
    // A fire already burns when the scene appears.
    EXPECT_GT(runtime.scene.stats().particles, 10u);
    for(int i = 0; i < 5; ++i) {
      pictures[run].push_back(picture(runtime));
      runtime.play(.2f);
    }
    EXPECT_GT(differing(pictures[run][0], pictures[run][1]), 20u);
  }
  EXPECT_EQ(pictures[0], pictures[1]);
  EXPECT_NE(pictures[0], pictures[2]);
}

TEST(SceneParticles3D, AScenesPictureStaysTheSameWithoutEffects) {
  std::vector<uint16_t> before;
  {
    Runtime runtime;
    ASSERT_TRUE(runtime.load(""));
    runtime.play(.1f);
    before = picture(runtime);
    EXPECT_EQ(runtime.scene.stats().particles, 0u);
  }
  Runtime runtime;
  ASSERT_TRUE(runtime.load(fire));
  EXPECT_NE(picture(runtime), before);
  // The next scene keeps nothing of them, and an effect that is off draws nothing.
  ASSERT_TRUE(runtime.load(""));
  EXPECT_EQ(picture(runtime), before);
  ASSERT_TRUE(runtime.load("entity effect\n Transform3D\n ParticleEmitter3D enabled=false\n"));
  runtime.play(.5f);
  EXPECT_EQ(picture(runtime), before);
}

TEST(SceneParticles3D, CodeCanPlayAnExplosionWhereverTheEntityIs) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load("entity boom\n Transform3D\n ParticleEmitter3D preset=4 loop=false enabled=false size=.3\n"));
  runtime.play(.2f);
  const auto quiet = picture(runtime);
  const auto boom = runtime.world.find("boom");
  EXPECT_FALSE(runtime.scene.burst_particles(runtime.world.find("card")));
  EXPECT_FALSE(runtime.scene.burst_particles({}));
  auto *at = runtime.world.get<sdk::Transform3D>(boom);
  at->x = 1;
  // It starts at the new place although update() has not seen the move yet.
  ASSERT_TRUE(runtime.scene.burst_particles(boom));
  runtime.play(.05f);
  const auto right = picture(runtime);
  const int width = sdk::Renderer3D::screen_width();
  size_t changed = 0, on_the_left = 0;
  for(size_t i = 0; i < quiet.size(); ++i) {
    const bool differs = right[i] != quiet[i];
    changed += differs;
    on_the_left += differs && int(i) % width < width / 2;
  }
  EXPECT_GT(changed, 50u);
  EXPECT_EQ(on_the_left, 0u);
  // A second one joins it, and then both end.
  const auto alive = runtime.scene.stats().particles;
  at->x = -1;
  ASSERT_TRUE(runtime.scene.burst_particles(boom));
  EXPECT_EQ(runtime.scene.stats().particles, alive * 2);
  EXPECT_EQ(runtime.scene.stats().dropped_particles, 0u);
  runtime.play(4);
  EXPECT_EQ(runtime.scene.stats().particles, 0u);
  EXPECT_EQ(picture(runtime), quiet);
  // Far too many at once reach the limit, which is counted.
  for(int i = 0; i < 4; ++i) ASSERT_TRUE(runtime.scene.burst_particles(boom));
  EXPECT_EQ(runtime.scene.stats().particles, alive * 2);
  EXPECT_EQ(runtime.scene.stats().dropped_particles, alive * 2);
}

TEST(SceneParticles3D, FieldsTakeEffectWhileTheGameRuns) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load(fire));
  auto *effect = runtime.world.get<sdk::ParticleEmitter3D>(runtime.world.find("effect"));
  runtime.play(1);
  const auto burning = runtime.scene.stats().particles;
  effect->enabled = false;
  runtime.play(.1f);
  // Flying particles finish.
  EXPECT_GT(runtime.scene.stats().particles, 0u);
  EXPECT_LT(runtime.scene.stats().particles, burning);
  runtime.play(2);
  EXPECT_EQ(runtime.scene.stats().particles, 0u);
  effect->enabled = true;
  runtime.play(1);
  EXPECT_GT(runtime.scene.stats().particles, burning / 2);
  // One play each time it is turned on.
  effect->loop = false;
  runtime.play(5);
  EXPECT_EQ(runtime.scene.stats().particles, 0u);
  effect->enabled = false;
  runtime.play(.02f);
  effect->enabled = true;
  runtime.play(.1f);
  EXPECT_GT(runtime.scene.stats().particles, 0u);
  effect->preset = sdk::ParticlePreset3D::Smoke;
  runtime.play(.1f);
  EXPECT_GT(runtime.scene.stats().particles, 0u);
  // A bad value stops the scene with an error that names it, as with every 3D component.
  effect->amount = 9;
  runtime.play(.02f);
  EXPECT_NE(std::string(runtime.scene.last_error().message).find("amount"), std::string::npos);
}

TEST(SceneEffects3D, AnEffectFilePlaysRepeatsFromItsSeedAndStops) {
  std::vector<uint16_t> pictures[3], quiet;
  for(int run = 0; run < 3; ++run) {
    Runtime runtime;
    runtime.now = run == 1 ? 123450 : 0;
    ASSERT_TRUE(runtime.load("entity effect\n Transform3D\n Vfx3D asset=assets/fire.vfx3d.json seed=" + std::to_string(run == 2 ? 9 : 1) + "\n")) << runtime.error.message;
    runtime.play(1.2f);
    pictures[run] = picture(runtime);
    runtime.world.get<sdk::Vfx3D>(runtime.world.find("effect"))->playing = false;
    runtime.play(1);
    EXPECT_EQ(runtime.scene.stats().particles, 0u);
    quiet = picture(runtime);
    EXPECT_GT(differing(pictures[run], quiet), 200u);
  }
  EXPECT_EQ(pictures[0], pictures[1]);
  EXPECT_NE(pictures[0], pictures[2]);
  Runtime runtime;
  ASSERT_TRUE(runtime.load(""));
  EXPECT_EQ(picture(runtime), quiet);
}

TEST(SceneEffects3D, CodePlaysCopiesWhereItWantsThem) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load("entity hit\n Transform3D x=1\n Vfx3D asset=assets/hit.vfx3d.json playing=false copies=2\n")) << runtime.error.message;
  auto &scene = runtime.scene;
  const auto hit = runtime.world.find("hit");
  const auto quiet = picture(runtime);
  EXPECT_FALSE(scene.play_effect(runtime.world.find("card")));
  EXPECT_FALSE(scene.play_effect({}));
  EXPECT_FALSE(scene.play_effect_at(hit, {0, 0, 0}, {0, 0, 0}));
  EXPECT_FALSE(scene.play_effect_on(hit, {}));
  const auto first = scene.play_effect_at(hit, {-1, .5f, 0}, {1, 0, 0});
  ASSERT_TRUE(first);
  runtime.play(.05f);
  const auto left = picture(runtime);
  const int width = sdk::Renderer3D::screen_width();
  size_t on_the_right = 0;
  for(size_t i = 0; i < quiet.size(); ++i) on_the_right += left[i] != quiet[i] && int(i) % width > width / 2;
  EXPECT_GT(differing(left, quiet), 10u);
  EXPECT_EQ(on_the_right, 0u);
  const auto second = scene.play_effect(hit);
  EXPECT_EQ(scene.stats().particles, 20u);
  // Both copies play, so the third takes the place of the oldest.
  const auto third = scene.play_effect_on(hit, runtime.world.find("card"));
  EXPECT_EQ(scene.stats().particles, 20u);
  EXPECT_FALSE(scene.effect_playing(first));
  EXPECT_TRUE(scene.effect_playing(second));
  EXPECT_TRUE(scene.stop_effect(second, true));
  EXPECT_FALSE(scene.stop_effect(second));
  EXPECT_EQ(scene.stats().particles, 10u);
  runtime.play(1);
  EXPECT_FALSE(scene.effect_playing(third));
  EXPECT_EQ(picture(runtime), quiet);
  // What a play followed is gone.
  ASSERT_TRUE(scene.play_effect_on(hit, runtime.world.find("card")));
  runtime.world.destroy(runtime.world.find("card"));
  runtime.play(.05f);
  EXPECT_EQ(scene.stats().particles, 0u);
}

TEST(SceneEffects3D, FieldsTakeEffectWhileTheGameRuns) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load(burning)) << runtime.error.message;
  auto *effect = runtime.world.get<sdk::Vfx3D>(runtime.world.find("effect"));
  runtime.play(1);
  const auto normal = runtime.scene.stats().particles;
  const auto before = picture(runtime);
  effect->opacity = .3f;
  runtime.play(.01f);
  EXPECT_GT(differing(before, picture(runtime)), 100u);
  effect->amount = .25f;
  effect->size = 2;
  runtime.play(1);
  EXPECT_LT(runtime.scene.stats().particles, normal / 2);
  EXPECT_GT(runtime.scene.stats().particles, 0u);
  effect->speed = 0;
  runtime.play(.02f);
  const auto still = picture(runtime);
  runtime.play(.5f);
  EXPECT_EQ(picture(runtime), still);
  effect->copies = 2;
  runtime.play(.02f);
  EXPECT_NE(std::string(runtime.scene.last_error().message).find("reload"), std::string::npos) << runtime.scene.last_error().message;
}

TEST(SceneEffects3D, SolidMeshesAreLitMeshesThatComeAndGo) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load("entity hit\n Transform3D y=.5\n Vfx3D asset=assets/debris.vfx3d.json playing=false\n")) << runtime.error.message;
  const auto hit = runtime.world.find("hit");
  const auto quiet = picture(runtime);
  ASSERT_TRUE(runtime.scene.play_effect(hit));
  runtime.play(.1f);
  const auto red = picture(runtime);
  // The chunks still overlap. Together they cover at least half of what one of them, .3 m wide and 4 m away, does.
  const float side = .3f / 4 * float(sdk::Renderer3D::screen_height()) * .5f / std::tan(sdk::Camera3DValue{}.fov_degrees * 3.14159265f / 360);
  const size_t covered = differing(red, quiet);
  EXPECT_GT(float(covered), side * side * .5f);
  auto *effect = runtime.world.get<sdk::Vfx3D>(hit);
  auto *sun = runtime.world.get<sdk::Light3D>(runtime.world.find("sun"));
  effect->speed = 0;
  // Light and tint each change every pixel of a chunk, and nothing else.
  sun->intensity = .2f;
  runtime.play(.01f);
  EXPECT_EQ(differing(picture(runtime), red), covered);
  sun->intensity = 1;
  runtime.play(.01f);
  EXPECT_EQ(picture(runtime), red);
  effect->r = 0;
  effect->b = 0;
  runtime.play(.01f);
  EXPECT_EQ(differing(picture(runtime), red), covered);
  effect->speed = 1;
  runtime.play(1);
  EXPECT_EQ(picture(runtime), quiet);
}

TEST(SceneEffects3D, LightsOnlyTakeTheSlotsTheSceneLeavesFree) {
  const std::string room = "entity lit\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json\n"
                           "entity effect\n Transform3D z=1.5\n Vfx3D asset=assets/lamp.vfx3d.json\n";
  std::string lamps;
  for(int i = 0; i < 4; ++i) lamps += "entity lamp" + std::to_string(i) + "\n Transform3D x=" + std::to_string(i - 1) + " z=2\n Light3D kind=1 range=5 intensity=.2\n";
  for(const bool full : {false, true}) {
    Runtime runtime;
    ASSERT_TRUE(runtime.load(full ? room + lamps : room)) << runtime.error.message;
    runtime.play(.1f);
    const auto on = picture(runtime);
    runtime.world.get<sdk::Vfx3D>(runtime.world.find("effect"))->playing = false;
    runtime.play(1);
    if(full) EXPECT_EQ(picture(runtime), on);
    else EXPECT_GT(differing(picture(runtime), on), 500u);
  }
}

TEST(SceneEffects3D, ABeamShinesAlongTheEntitysAxes) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load("entity effect\n Transform3D y=.6 rotation_z=-.7071068 rotation_w=.7071068\n Vfx3D asset=assets/shaft.vfx3d.json\n")) << runtime.error.message;
  runtime.play(.1f);
  const auto on = picture(runtime);
  runtime.world.get<sdk::Vfx3D>(runtime.world.find("effect"))->playing = false;
  runtime.play(1);
  const auto off = picture(runtime);
  // A quarter turn about z points its y axis to the right.
  const int width = sdk::Renderer3D::screen_width();
  size_t left = 0, right = 0;
  for(size_t i = 0; i < on.size(); ++i) if(on[i] != off[i]) ++(int(i) % width < width / 2 - 2 ? left : right);
  EXPECT_GT(right, 200u);
  EXPECT_EQ(left, 0u);
}

TEST(SceneEffects3D, ScenesThatCannotPlayAreRefusedWithAReason) {
  Runtime runtime;
  const auto refused = [&](const char *more, const char *reason) {
    EXPECT_FALSE(runtime.load(more)) << more;
    EXPECT_NE(std::string(runtime.error.message).find(reason), std::string::npos) << runtime.error.message;
  };
  refused("entity effect\n Vfx3D asset=assets/fire.vfx3d.json\n", "requires Transform3D");
  refused("entity effect\n Transform3D\n Vfx3D copies=9\n", "copies");
  refused("entity effect\n Transform3D\n Vfx3D asset=assets/none.vfx3d.json\n", "missing");
  refused("entity effect\n Transform3D\n Vfx3D asset=assets/fire.vfx.json\n", ".vfx3d.json");
  refused("entity effect\n Transform3D\n Vfx3D asset=assets/fire.vfx3d.json copies=8 amount=4\n", "room for 300");
  EXPECT_TRUE(runtime.load("entity effect\n Transform3D\n Vfx3D\n")) << runtime.error.message;
}

TEST(SceneEffects3D, ARoomThatIsNotDrawnHidesItsEffects) {
  Runtime runtime;
  const char *rooms = "entity here\n Transform3D z=2\n Zone3D half_x=6 half_y=6 half_z=3.5\n"
                      "entity there\n Transform3D x=40\n Zone3D half_x=6 half_y=6 half_z=6\n";
  ASSERT_TRUE(runtime.load(rooms + burning)) << runtime.error.message;
  runtime.play(.3f);
  const auto seen = picture(runtime);
  runtime.world.get<sdk::Transform3D>(runtime.world.find("effect"))->x = 40;
  runtime.play(.1f);
  const auto away = picture(runtime);
  EXPECT_EQ(runtime.scene.stats().session.particles, 0u);
  EXPECT_GT(runtime.scene.stats().particles, 0u);
  runtime.world.get<sdk::Vfx3D>(runtime.world.find("effect"))->playing = false;
  runtime.play(2);
  EXPECT_EQ(picture(runtime), away);
  EXPECT_GT(differing(seen, away), 100u);
}

TEST(SceneEffects3D, PlayingAndDrawingNeverAllocates) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load(burning + "entity hit\n Transform3D x=1\n Vfx3D asset=assets/hit.vfx3d.json playing=false copies=3\n"
                                     "entity debris\n Transform3D x=1\n Vfx3D asset=assets/debris.vfx3d.json playing=false\n")) << runtime.error.message;
  const auto hit = runtime.world.find("hit"), debris = runtime.world.find("debris");
  auto *effect = runtime.world.get<sdk::Vfx3D>(runtime.world.find("effect"));
  Screen screen;
  sdk::Error3D error = sdk::Error3D::None;
  runtime.play(.1f);
  ASSERT_TRUE(runtime.scene.render(screen.surface, error));
  const size_t before = test_support::allocations;
  bool drawn = true;
  for(int i = 0; i < 60; ++i) {
    effect->amount = float(i % 5) * .25f;
    effect->size = 1 + float(i % 3);
    effect->opacity = float(i % 4) * .33f;
    runtime.play(.03f);
    drawn &= bool(runtime.scene.play_effect(hit)) && bool(runtime.scene.play_effect_at(hit, {0, 1, 0}));
    if(i % 10 == 5) drawn &= bool(runtime.scene.play_effect(debris));
    drawn &= runtime.scene.render(screen.surface, error);
  }
  EXPECT_EQ(test_support::allocations, before);
  EXPECT_TRUE(drawn);
}

TEST(SceneParticles3D, ScenesThatCannotPlayAreRefusedWithAReason) {
  Runtime runtime;
  const auto refused = [&](const char *more, const char *reason) {
    EXPECT_FALSE(runtime.load(more)) << more;
    EXPECT_NE(std::string(runtime.error.message).find(reason), std::string::npos) << runtime.error.message;
  };
  refused("entity effect\n ParticleEmitter3D\n", "requires Transform3D");
  refused("entity effect\n Transform3D\n ParticleEmitter3D amount=5\n", "amount");
  refused("entity effect\n Transform3D\n ParticleEmitter3D preset=7\n", "preset");
  refused("entity effect\n Transform3D\n ParticleEmitter3D r=256\n", "colours");
  // The test's scene limit is 300 particles.
  refused("entity effect\n Transform3D\n ParticleEmitter3D preset=4 amount=4\n", "300");
}

TEST(SceneParticles3D, ARoomThatIsNotDrawnHidesItsEffects) {
  Runtime runtime;
  const char *rooms = "entity here\n Transform3D z=2\n Zone3D half_x=6 half_y=6 half_z=3.5\n"
                      "entity there\n Transform3D x=40\n Zone3D half_x=6 half_y=6 half_z=6\n";
  ASSERT_TRUE(runtime.load(std::string(rooms) + fire));
  runtime.play(.1f);
  (void)picture(runtime);
  EXPECT_GT(runtime.scene.stats().session.particles, 0u);
  // The effect walks into the other room.
  runtime.world.get<sdk::Transform3D>(runtime.world.find("effect"))->x = 40;
  runtime.play(.1f);
  (void)picture(runtime);
  EXPECT_EQ(runtime.scene.stats().session.particles, 0u);
  EXPECT_GT(runtime.scene.stats().particles, 0u);
}

TEST(SceneParticles3D, PlayingAndDrawingNeverAllocates) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load(fire + "entity boom\n Transform3D x=1\n ParticleEmitter3D preset=4 loop=false\n"));
  const auto boom = runtime.world.find("boom");
  auto *effect = runtime.world.get<sdk::ParticleEmitter3D>(runtime.world.find("effect"));
  Screen screen;
  sdk::Error3D error = sdk::Error3D::None;
  runtime.play(.1f);
  ASSERT_TRUE(runtime.scene.render(screen.surface, error));
  const size_t before = test_support::allocations;
  bool drawn = true;
  for(int i = 0; i < 40; ++i) {
    runtime.play(.05f);
    if(i % 10 == 5) drawn &= runtime.scene.burst_particles(boom);
    if(i == 20) effect->preset = sdk::ParticlePreset3D::Sparks;
    drawn &= runtime.scene.render(screen.surface, error);
  }
  EXPECT_EQ(test_support::allocations, before);
  EXPECT_TRUE(drawn);
}

// Every frame mode shows the picture that Scene3D draws by itself. Overlap shows it one frame later.
TEST(SceneParticles3D, EveryFrameModeShowsTheSameParticles) {
  using Mode = sdk::ReprojectionMode3D;
  for(const auto &effect : {fire, burning})
  for(const auto &[mode, air] : {std::pair{Mode::Off, ""}, {Mode::Overlap, ""}, {Mode::Adaptive, ""}, {Mode::Always, ""},
                                 {Mode::Off, fog_and_rain.c_str()}, {Mode::Overlap, fog_and_rain.c_str()},
                                 {Mode::Adaptive, fog_and_rain.c_str()}, {Mode::Always, fog_and_rain.c_str()}}) {
    if(mode != Mode::Off && !sdk::Reprojection3D::available()) continue;
    SCOPED_TRACE(std::to_string(int(mode)) + air);
    Runtime runtime;
    ASSERT_TRUE(runtime.load(effect + "entity grade\n PostFx3D vignette=.5\n" + air)) << runtime.error.message;
    sdk::ReprojectionSettings3D settings;
    settings.mode = mode;
    settings.log_switches = false;
    sdk::Reprojection3D reprojection(runtime.scene, settings);
    const auto camera = camera_at(0);
    std::vector<uint16_t> previous;
    for(int i = 0; i < 6; ++i) {
      runtime.play(.04f);
      const auto direct = picture(runtime, &camera);
      Screen shown;
      sdk::Error3D error = sdk::Error3D::None;
      ASSERT_TRUE(reprojection.render(shown.surface, camera, {}, error)) << sdk::error_text(error);
      if(mode != Mode::Overlap) EXPECT_EQ(differing(direct, shown.pixels), 0u) << i;
      else if(i > 1) EXPECT_EQ(differing(previous, shown.pixels), 0u) << i;
      previous = direct;
    }
    reprojection.stop();
  }
}

// A shadow belongs to the ground: fog and fire cover it, and a warp moves it with the floor.
TEST(SceneParticles3D, RoundShadowsLieUnderFogAndParticlesInEveryFrameMode) {
  using Mode = sdk::ReprojectionMode3D;
  const std::string ground =
    "entity floor\n Transform3D rotation_x=-.7071068 rotation_w=.7071068 scale_x=6 scale_y=3\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json lighting=0\n"
    "entity solid\n Transform3D y=-.5\n Collider3D size_x=12 size_y=1 size_z=6\n"
    "entity hero\n Transform3D y=.1\n RoundShadow3D radius=.8 opacity=.9\n";
  const auto view_from = [](float x) {
    sdk::Camera3DValue camera;
    camera.position = {x, 2.5f, 4};
    camera.target = {x, .2f, 0};
    camera.far_plane = 30;
    return camera;
  };
  const auto camera = view_from(0);
  const auto show_shadow = [](Runtime &runtime, bool visible) {
    runtime.world.get<sdk::RoundShadow3D>(runtime.world.find("hero"))->visible = visible;
  };
  // The floor has no red, so a shadow drawn over the fire is the only thing that could take red away.
  {
    Runtime runtime;
    ASSERT_TRUE(runtime.load(ground + fire)) << runtime.error.message;
    runtime.play(.5f);
    const auto with = picture(runtime, &camera);
    show_shadow(runtime, false);
    const auto without = picture(runtime, &camera);
    EXPECT_GT(differing(with, without), 100u);
    size_t under_fire = 0, red_changed = 0;
    for(size_t i = 0; i < with.size(); ++i) {
      under_fire += with[i] != without[i] && (without[i] & 31) > 4;
      red_changed += (with[i] & 31) != (without[i] & 31);
    }
    EXPECT_GT(under_fire, 10u);
    EXPECT_EQ(red_changed, 0u);
  }
  // Fog that is complete before the floor begins leaves nothing of the shadow.
  {
    Runtime runtime;
    ASSERT_TRUE(runtime.load(ground + "entity air\n Fog3D start=.5 end=1.2 r=60 g=70 b=90\n")) << runtime.error.message;
    const auto with = picture(runtime, &camera);
    show_shadow(runtime, false);
    EXPECT_EQ(differing(with, picture(runtime, &camera)), 0u);
  }
  for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Adaptive, Mode::Always}) {
    if(mode != Mode::Off && !sdk::Reprojection3D::available()) continue;
    SCOPED_TRACE(int(mode));
    Runtime runtime;
    ASSERT_TRUE(runtime.load(ground + fire + fog_and_rain)) << runtime.error.message;
    sdk::ReprojectionSettings3D settings;
    settings.mode = mode;
    settings.log_switches = false;
    settings.max_fill_span_px = 0;
    settings.max_missing_fraction = 0;
    settings.trace_frames = 8;
    sdk::Reprojection3D reprojection(runtime.scene, settings);
    std::vector<uint16_t> previous;
    Screen shown;
    sdk::Error3D error = sdk::Error3D::None;
    for(int i = 0; i < 5; ++i) {
      runtime.play(.04f);
      const auto direct = picture(runtime, &camera);
      ASSERT_TRUE(reprojection.render(shown.surface, camera, {}, error)) << sdk::error_text(error);
      if(mode != Mode::Overlap) EXPECT_EQ(differing(direct, shown.pixels), 0u) << i;
      else if(i > 1) EXPECT_EQ(differing(previous, shown.pixels), 0u) << i;
      previous = direct;
    }
    if(mode != Mode::Always) { reprojection.stop(); continue; }
    const auto moved = view_from(.15f);
    ASSERT_TRUE(reprojection.render(shown.surface, moved, {}, error));
    reprojection.stop();
    EXPECT_EQ(reprojection.trace()[5].kind, sdk::ReprojectionFrameKind3D::Warp);
    const auto direct = picture(runtime, &moved);
    show_shadow(runtime, false);
    const auto bare = picture(runtime, &moved);
    const auto green = [](uint16_t pixel) { return pixel >> 5 & 63; };
    // Drawn twice it would be darker than in `direct`; left behind, it would differ along two sides.
    size_t shadowed = 0, wrong = 0;
    for(size_t i = 0; i < bare.size(); ++i) {
      if(green(bare[i]) - green(direct[i]) < 3) continue;
      ++shadowed;
      wrong += std::abs(green(shown.pixels[i]) - green(direct[i])) > 2;
    }
    EXPECT_GT(shadowed, 100u);
    EXPECT_LT(wrong * 10, shadowed);
  }
}

// A lamp lights the floor and the shadow on it; fog and fire cover both, in every frame mode.
TEST(SceneParticles3D, ASpotLightLiesUnderFogAndParticlesInEveryFrameMode) {
  using Mode = sdk::ReprojectionMode3D;
  const std::string ground =
    "entity floor\n Transform3D rotation_x=-.7071068 rotation_w=.7071068 scale_x=6 scale_y=3\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json lighting=0\n"
    "entity solid\n Transform3D y=-.5\n Collider3D size_x=12 size_y=1 size_z=6\n"
    "entity hero\n Transform3D y=.1\n RoundShadow3D radius=.8 opacity=.9\n"
    "entity lamp\n Transform3D y=3 rotation_x=-.7071068 rotation_w=.7071068\n Light3D kind=2 angle=60 range=9\n";
  sdk::Camera3DValue camera;
  camera.position = {0, 2.5f, 4};
  camera.target = {0, .2f, 0};
  camera.far_plane = 30;
  const auto show = [](Runtime &runtime, bool light, bool shadow) {
    runtime.world.get<sdk::Light3D>(runtime.world.find("lamp"))->enabled = light;
    runtime.world.get<sdk::RoundShadow3D>(runtime.world.find("hero"))->visible = shadow;
  };
  const auto green = [](uint16_t pixel) { return pixel >> 5 & 63; };
  {
    Runtime runtime;
    ASSERT_TRUE(runtime.load(ground)) << runtime.error.message;
    std::vector<uint16_t> pictures[2][2];
    for(const bool light : {false, true})
      for(const bool shadow : {false, true}) {
        show(runtime, light, shadow);
        pictures[light][shadow] = picture(runtime, &camera);
      }
    size_t shadowed = 0;
    for(size_t i = 0; i < pictures[0][0].size(); ++i) {
      if(green(pictures[0][0][i]) - green(pictures[0][1][i]) < 8) continue;
      ++shadowed;
      // The lamp brightens a shadow, and the floor beside it more.
      EXPECT_GE(green(pictures[1][1][i]), green(pictures[0][1][i]));
      EXPECT_GT(green(pictures[1][0][i]), green(pictures[1][1][i]));
    }
    EXPECT_GT(shadowed, 100u);
  }
  // Fog that is complete before the floor begins leaves nothing of the light.
  {
    Runtime runtime;
    ASSERT_TRUE(runtime.load(ground + "entity air\n Fog3D start=.5 end=1.2 r=60 g=70 b=90\n")) << runtime.error.message;
    const auto with = picture(runtime, &camera);
    show(runtime, false, true);
    EXPECT_EQ(differing(with, picture(runtime, &camera)), 0u);
  }
  for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Adaptive, Mode::Always}) {
    if(mode != Mode::Off && !sdk::Reprojection3D::available()) continue;
    SCOPED_TRACE(int(mode));
    Runtime runtime;
    ASSERT_TRUE(runtime.load(ground + fire + fog_and_rain)) << runtime.error.message;
    sdk::ReprojectionSettings3D settings;
    settings.mode = mode;
    settings.log_switches = false;
    settings.max_fill_span_px = 0;
    settings.max_missing_fraction = 0;
    sdk::Reprojection3D reprojection(runtime.scene, settings);
    std::vector<uint16_t> previous;
    Screen shown;
    sdk::Error3D error = sdk::Error3D::None;
    for(int i = 0; i < 5; ++i) {
      runtime.play(.04f);
      const auto direct = picture(runtime, &camera);
      ASSERT_TRUE(reprojection.render(shown.surface, camera, {}, error)) << sdk::error_text(error);
      if(mode != Mode::Overlap) EXPECT_EQ(differing(direct, shown.pixels), 0u) << i;
      else if(i > 1) EXPECT_EQ(differing(previous, shown.pixels), 0u) << i;
      previous = direct;
    }
    reprojection.stop();
    show(runtime, false, true);
    EXPECT_GT(differing(previous, picture(runtime, &camera)), 500u);
  }
}

// Overlap draws particles into its pictures. None of those may be warped after a change of mode.
TEST(SceneParticles3D, APictureWithParticlesIsNeverWarped) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load(fire));
  sdk::ReprojectionSettings3D settings;
  settings.mode = sdk::ReprojectionMode3D::Always;
  settings.log_switches = false;
  settings.trace_frames = 8;
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  Screen shown;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(shown.surface, camera_at(0), {}, error));
  reprojection.set_mode(sdk::ReprojectionMode3D::Overlap);
  for(int i = 0; i < 3; ++i) ASSERT_TRUE(reprojection.render(shown.surface, camera_at(0), {}, error));
  reprojection.set_mode(sdk::ReprojectionMode3D::Always);
  const auto moved = camera_at(.15f);
  ASSERT_TRUE(reprojection.render(shown.surface, moved, {}, error));
  ASSERT_EQ(reprojection.trace_size(), 5u);
  EXPECT_EQ(reprojection.trace()[4].kind, sdk::ReprojectionFrameKind3D::WarpAfterRender);
  reprojection.stop();
  EXPECT_EQ(differing(picture(runtime, &moved), shown.pixels), 0u);
}

// While the camera moves, particles keep their place and shape instead of sticking to the wall behind them.
TEST(SceneParticles3D, AWarpedFrameDrawsParticlesWhereTheyAre) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load(fire));
  runtime.play(.3f);
  sdk::ReprojectionSettings3D settings;
  settings.mode = sdk::ReprojectionMode3D::Always;
  settings.log_switches = false;
  settings.max_fill_span_px = 0;
  settings.max_missing_fraction = 0;
  settings.trace_frames = 8;
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  Screen shown;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(shown.surface, camera_at(0), {}, error));
  ASSERT_TRUE(reprojection.render(shown.surface, camera_at(.15f), {}, error));
  ASSERT_EQ(reprojection.trace_size(), 2u);
  EXPECT_EQ(reprojection.trace()[1].kind, sdk::ReprojectionFrameKind3D::Warp);
  reprojection.stop();
  const auto moved = camera_at(.15f);
  const auto direct = picture(runtime, &moved);
  // Only the red channel: the wall has none, so this is the fire (and the card on the far left).
  const int width = sdk::Renderer3D::screen_width();
  size_t fire_pixels = 0, wrong = 0;
  for(size_t i = 0; i < direct.size(); ++i) {
    if(int(i) % width < width * 4 / 10) continue;
    const int a = direct[i] & 31, b = shown.pixels[i] & 31;
    fire_pixels += a > 2;
    wrong += std::abs(a - b) > 1;
  }
  EXPECT_GT(fire_pixels, 100u);
  EXPECT_LT(wrong * 50, fire_pixels);
}
