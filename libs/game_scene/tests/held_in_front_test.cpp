// MeshRenderer3D::held_in_front in a running Scene3D: what it covers, what belongs to it, and that it stands
// still on the screen in every frame mode of Reprojection3D while the camera turns and walks.
#include "reprojection_3d.hpp"
#include "scene_3d.hpp"
#include "project_assets.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"
#include "graphics/surface.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/png.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {
  using Mode = sdk::ReprojectionMode3D;
  constexpr float degrees = 3.14159265f / 180;

  // A red gun below the camera, whose muzzle is a child of it, before a far wall with stripes. Nothing else is
  // red. The block is nearer than the gun once it is moved there.
  const std::string range =
    "scene 1 Range\n"
    "entity camera\n Transform3D\n Camera3D far_plane=40\n"
    "entity gun\n Transform3D x=.3 y=-.25 z=-1 scale_x=.16 scale_y=.1\n Parent3D parent=@camera\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0 held_in_front=true\n"
    "entity muzzle\n Transform3D x=-.8 y=1.4 z=-.1 scale_x=.3 scale_y=.5\n Parent3D parent=@gun\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n"
    "entity wall\n Transform3D z=-6 scale_x=14 scale_y=7\n MeshRenderer3D mesh=assets/quad.mesh.json texture=assets/stripes.png lighting=0\n"
    "entity block\n Transform3D x=40 z=-.5\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/blue.material.json lighting=0\n";

  struct Project {
    std::filesystem::path root;
    Project() {
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      root = std::filesystem::temp_directory_path() / ("blit-held-" + std::to_string(stamp));
      std::filesystem::create_directories(root / "assets");
      put("assets/quad.mesh.json",
          "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],"
          "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
      put("assets/red.material.json", "{\"version\":1,\"color\":[255,0,0]}");
      put("assets/blue.material.json", "{\"version\":1,\"color\":[0,0,255]}");
      put("assets/stripes.png", test_support::rgba_png(32, 32, [](unsigned x, unsigned y) {
        return std::array<unsigned, 4>{0, (x ^ y) & 4 ? 255u : 90u, x * 8, 255};
      }));
      put("assets/dot.png", test_support::rgba_png(4, 4, [](unsigned, unsigned) { return std::array<unsigned, 4>{255, 0, 0, 255}; }));
      put("assets/dot.sprite.json", R"({"image":"assets/dot.png","frame_width":4,"frame_height":4,"clips":{}})");
      put("assets/flash.vfx3d.json", R"({"name":"Flash","duration_ms":1000,"loop":true,"layers":[
        {"look":"soft","particles":{"burst":4,"lifetime_ms":[900,900],"speed":[0,0],"size":[0.1,0.1],"color":[255,0,0,255]}},
        {"beam":{"length":1.5,"width":0.1,"end_width":0.1,"color":[255,0,0,255]}}]})");
      put("assets/chunk.vfx3d.json", R"({"name":"Chunk","duration_ms":1000,"loop":true,"layers":[
        {"mesh":"assets/quad.mesh.json","particles":{"burst":1,"lifetime_ms":[900,900],"speed":[0,0],"size":[0.08,0.08],"color":[255,0,0,255]}}]})");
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
    sdk::ComponentPool<sdk::Parent3D> parents{world, 16};
    sdk::ComponentPool<sdk::Sprite3D> sprites{world, 16};
    sdk::ComponentPool<sdk::Vfx3D> effects{world, 16};
    sdk::ComponentPool<sdk::Fog3D> fogs{world, 16};
    sdk::ComponentPool<sdk::Weather3D> weathers{world, 16};
    sdk::Scene3D scene{config()};
    sdk::SceneRuntime scenes;
    std::vector<std::shared_ptr<const std::string>> sources;
    sdk::SceneError error;
    uint32_t now = 0;

    static sdk::Scene3DConfig config() {
      sdk::Scene3DConfig result;
      result.renderer = {8, 8, 12, 256 * 1024, {0, 0, 32}};
      result.max_objects = 16;
      result.max_draws = 12;
      result.max_particles = 64;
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
    bool load(const std::string &more = "") {
      static int count = 0;
      const std::string name = "scene" + std::to_string(++count) + ".scene";
      project.put(name.c_str(), range + more);
      if(!scenes.load(name.c_str(), error)) return false;
      scene.reset_clock(now);
      return true;
    }
    void play(float seconds) { for(int i = 0; i < int(seconds * 100 + .5f); ++i) scene.update(now += 10); }
    template<class T> T &get(const char *name) { return *world.get<T>(world.find(name)); }
    void block_at(float z) {
      auto &block = get<sdk::Transform3D>("block");
      block.x = 0;
      block.z = z;
    }
    void look(float yaw, float walked) {
      auto &camera = get<sdk::Transform3D>("camera");
      camera.rotation_y = std::sin(yaw * degrees / 2);
      camera.rotation_w = std::cos(yaw * degrees / 2);
      camera.x = walked;
    }
  };

  using Pixels = std::vector<uint16_t>;
  struct Screen {
    Pixels pixels;
    blit::Surface surface;
    Screen() : pixels(size_t(sdk::Renderer3D::screen_width()) * sdk::Renderer3D::screen_height()),
               surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565,
                       blit::Size(sdk::Renderer3D::screen_width(), sdk::Renderer3D::screen_height())) {}
  };
  Pixels picture(Runtime &runtime, const sdk::Camera3DValue *camera = nullptr) {
    Screen screen;
    sdk::Error3D error = sdk::Error3D::None;
    EXPECT_TRUE(runtime.scene.render(screen.surface, error, camera)) << sdk::error_text(error);
    return screen.pixels;
  }
  bool red(uint16_t pixel) { return (pixel & 31) > 4; }
  size_t reds(const Pixels &pixels) { return size_t(std::count_if(pixels.begin(), pixels.end(), red)); }
  size_t differing(const Pixels &a, const Pixels &b) {
    size_t count = 0;
    for(size_t i = 0; i < a.size(); ++i) count += a[i] != b[i];
    return count;
  }
  size_t moved_reds(const Pixels &a, const Pixels &b) {
    size_t count = 0;
    for(size_t i = 0; i < a.size(); ++i) count += red(a[i]) != red(b[i]);
    return count;
  }
  sdk::ReprojectionSettings3D settings_for(Mode mode) {
    sdk::ReprojectionSettings3D settings;
    settings.mode = mode;
    settings.log_switches = false;
    settings.trace_frames = 32;
    // Adaptive draws four frames by itself and then warps.
    settings.adaptive_on_ms = 0;
    settings.adaptive_off_ms = -1;
    settings.adaptive_dwell_ms = 0;
    return settings;
  }
  void show(sdk::Reprojection3D &frames, Runtime &runtime, Screen &screen) {
    sdk::Camera3DValue camera;
    ASSERT_TRUE(runtime.scene.active_camera(camera));
    sdk::Error3D error = sdk::Error3D::None;
    ASSERT_TRUE(frames.render(screen.surface, camera, {}, error)) << sdk::error_text(error);
  }
}

TEST(HeldInFront, TheGunAndWhatHangsOnItCoverANearWall) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load()) << runtime.error.message;
  const auto open = picture(runtime);
  ASSERT_GT(reds(open), 200u);
  runtime.block_at(-.5f);
  EXPECT_EQ(moved_reds(picture(runtime), open), 0u);
  // The setting can change at any time, and so can the parent.
  auto &gun = runtime.get<sdk::MeshRenderer3D>("gun");
  Screen screen;
  sdk::Error3D error = sdk::Error3D::None;
  const size_t before = test_support::allocations;
  gun.held_in_front = false;
  const bool drawn = runtime.scene.render(screen.surface, error);
  EXPECT_EQ(test_support::allocations, before);
  ASSERT_TRUE(drawn);
  EXPECT_EQ(reds(screen.pixels), 0u);
  gun.held_in_front = true;
  EXPECT_EQ(moved_reds(picture(runtime), open), 0u);
  // A gun that is not drawn still holds its muzzle.
  gun.visible = false;
  const auto muzzle = reds(picture(runtime));
  EXPECT_GT(muzzle, 20u);
  EXPECT_LT(muzzle, reds(open));
  runtime.get<sdk::Parent3D>("muzzle").parent = runtime.world.find("camera");
  auto &at = runtime.get<sdk::Transform3D>("muzzle");
  at = {};
  at.z = -1;
  at.scale_x = at.scale_y = .2f;
  EXPECT_EQ(reds(picture(runtime)), 0u);
  runtime.get<sdk::Parent3D>("muzzle").parent = runtime.world.find("gun");
  at.z = 0;
  EXPECT_GT(reds(picture(runtime)), 5u);
}

TEST(HeldInFront, ItIsSavedAndRestored) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load()) << runtime.error.message;
  runtime.block_at(-.5f);
  runtime.get<sdk::MeshRenderer3D>("muzzle").held_in_front = true;
  runtime.get<sdk::MeshRenderer3D>("gun").held_in_front = false;
  const auto shown = picture(runtime);
  ASSERT_GT(reds(shown), 20u);
  std::vector<char> text(16384);
  const int length = runtime.scenes.save(text.data(), text.size());
  ASSERT_GT(length, 0);
  runtime.get<sdk::MeshRenderer3D>("muzzle").held_in_front = false;
  ASSERT_TRUE(runtime.scenes.restore({text.data(), size_t(length)}, runtime.error)) << runtime.error.message;
  EXPECT_TRUE(runtime.get<sdk::MeshRenderer3D>("muzzle").held_in_front);
  EXPECT_FALSE(runtime.get<sdk::MeshRenderer3D>("gun").held_in_front);
  EXPECT_FALSE(runtime.get<sdk::MeshRenderer3D>("wall").held_in_front);
  EXPECT_EQ(picture(runtime), shown);
}

// From outside, in an editor, a gun in a wall is in the wall.
TEST(HeldInFront, AnEditorsCameraSeesItWhereItIs) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load()) << runtime.error.message;
  runtime.block_at(-.5f);
  const auto held = picture(runtime);
  sdk::Camera3DValue camera;
  ASSERT_TRUE(runtime.scene.active_camera(camera));
  EXPECT_EQ(reds(picture(runtime, &camera)), 0u);
  EXPECT_EQ(picture(runtime), held);
  // A flat camera has nothing in front of it that could be held.
  runtime.get<sdk::Camera3D>("camera").projection = sdk::Projection3D::Flat;
  runtime.get<sdk::Camera3D>("camera").view_height = 1.5f;
  EXPECT_EQ(reds(picture(runtime)), 0u);
}

TEST(HeldInFront, SpritesAndEffectsBelongToIt) {
  for(const std::string &part : {std::string("entity part\n Transform3D z=.1\n Parent3D parent=@gun\n Sprite3D asset=assets/dot width=1 height=1\n"),
                                 std::string("entity part\n Transform3D z=.1\n Parent3D parent=@gun\n Sprite3D asset=assets/dot width=1 height=1 blend=1\n"),
                                 std::string("entity part\n Transform3D z=.1\n Parent3D parent=@gun\n Vfx3D asset=assets/flash.vfx3d.json\n"),
                                 std::string("entity part\n Transform3D z=.1\n Parent3D parent=@gun\n Vfx3D asset=assets/chunk.vfx3d.json\n")}) {
    SCOPED_TRACE(part);
    Runtime runtime;
    ASSERT_TRUE(runtime.load(part)) << runtime.error.message;
    auto &gun = runtime.get<sdk::MeshRenderer3D>("gun");
    gun.visible = false;
    runtime.get<sdk::MeshRenderer3D>("muzzle").visible = false;
    runtime.block_at(-.5f);
    runtime.play(.1f);
    const auto held = picture(runtime);
    EXPECT_GT(reds(held), 20u);
    gun.held_in_front = false;
    EXPECT_EQ(reds(picture(runtime)), 0u);
    gun.held_in_front = true;
    EXPECT_EQ(picture(runtime), held);
  }
}

// Standing still, every mode shows the picture that Scene3D draws by itself. Overlap shows it one frame later.
TEST(HeldInFront, EveryFrameModeShowsTheSamePicture) {
  const std::string around = "entity air\n Fog3D start=1.5 end=9 r=0 g=70 b=90\n Weather3D amount=1\n"
                             "entity smoke\n Transform3D x=-1 z=.1\n Parent3D parent=@gun\n Vfx3D asset=assets/flash.vfx3d.json\n"
                             "entity ammo\n Transform3D x=1 y=1 z=.05\n Parent3D parent=@gun\n Sprite3D asset=assets/dot width=.5 height=1 blend=1\n";
  for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Adaptive, Mode::Always}) {
    if(mode != Mode::Off && !sdk::Reprojection3D::available()) continue;
    for(const float wall : {-.5f, -3.f}) {
      SCOPED_TRACE(std::to_string(int(mode)) + " wall " + std::to_string(wall));
      Runtime runtime;
      ASSERT_TRUE(runtime.load(around)) << runtime.error.message;
      runtime.block_at(wall);
      sdk::Reprojection3D frames(runtime.scene, settings_for(mode));
      Pixels previous;
      for(int i = 0; i < 8; ++i) {
        runtime.play(.04f);
        const auto direct = picture(runtime);
        EXPECT_GT(reds(direct), 200u);
        Screen shown;
        show(frames, runtime, shown);
        if(mode != Mode::Overlap) EXPECT_EQ(differing(direct, shown.pixels), 0u) << i;
        else if(i > 1) EXPECT_EQ(differing(previous, shown.pixels), 0u) << i;
        previous = direct;
      }
      frames.stop();
    }
  }
}

// The gun must not shake, smear or leave a ghost while the world behind it moves. A render that starts ahead of
// a turn draws it from another camera, which may round an edge the other way.
TEST(HeldInFront, ItStandsStillOnTheScreenWhileTheCameraTurnsAndWalks) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP();
  for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Adaptive, Mode::Always})
    for(const bool refresh : {true, false})
      for(const float turn : {0.f, 1.5f, -4.f}) {
        SCOPED_TRACE(std::to_string(int(mode)) + (refresh ? " refresh " : " no refresh ") + std::to_string(turn));
        Runtime runtime;
        ASSERT_TRUE(runtime.load()) << runtime.error.message;
        const auto still = picture(runtime);
        const size_t gun = reds(still);
        auto settings = settings_for(mode);
        if(!refresh) {
          settings.max_fill_span_px = 0;
          settings.max_missing_fraction = 0;
        }
        sdk::Reprojection3D frames(runtime.scene, settings);
        Screen shown;
        size_t warped = 0;
        for(int i = 0; i < 20; ++i) {
          runtime.look(float(i) * turn, float(i) * .03f);
          show(frames, runtime, shown);
          EXPECT_LE(moved_reds(shown.pixels, still) * 50, gun) << i;
        }
        frames.stop();
        for(size_t i = 0; i < frames.trace_size(); ++i) warped += frames.trace()[i].kind == sdk::ReprojectionFrameKind3D::Warp;
        if(mode == Mode::Always && !refresh) EXPECT_GT(warped, 10u);
      }
}

// Between two updates a game draws an interpolated camera. What hangs on it follows exactly.
TEST(HeldInFront, ItFollowsAnInterpolatedCamera) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load()) << runtime.error.message;
  const auto still = picture(runtime);
  struct Turned { sdk::Entity camera; float yaw; } turned{runtime.world.find("camera"), 0};
  runtime.scene.set_render_transform_sampler({&turned, nullptr, [](const void *context, sdk::Entity entity, uint32_t, sdk::Transform3D &pose) noexcept {
    const auto &self = *static_cast<const Turned *>(context);
    if(entity.index() == self.camera.index()) {
      pose.rotation_y = std::sin(self.yaw * degrees / 2);
      pose.rotation_w = std::cos(self.yaw * degrees / 2);
    }
    return true;
  }});
  for(const float yaw : {.3f, 2.f, 20.f}) {
    turned.yaw = yaw;
    const auto sampled = picture(runtime);
    EXPECT_LE(moved_reds(sampled, still) * 50, reds(still)) << yaw;
    EXPECT_NE(sampled, still);
  }
}
