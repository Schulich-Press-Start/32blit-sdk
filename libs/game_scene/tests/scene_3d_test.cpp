#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/png.hpp"
#include "scene_3d.hpp"
#include "project_assets.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <limits>
#include <vector>

namespace {
  [[noreturn]] void fail(const char *expression, int line) {
    std::fprintf(stderr, "scene_3d_test.cpp:%d: assertion failed: %s\n", line, expression);
    std::exit(EXIT_FAILURE);
  }
#define CHECK(expression) do { if(!(expression)) fail(#expression, __LINE__); } while(false)

  struct Unattached3DTest { float value = 0; };
  SDK_COMPONENT(Unattached3DTest, value);

  constexpr const char *mesh_json =
    "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],"
    "[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],"
    "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}";
  // A solid tetrahedron whose corners all sit at |x|=|y|=|z|=1, so a hull collider placed at x=18 has
  // its world-aligned near face at 17. It also gives the solver the non-degenerate 4-point hull a
  // Convex Collider3D needs, which a flat quad does not.
  constexpr const char *hull_mesh_json =
    "{\"version\":1,\"vertices\":[[-1,-1,-1,0,0,-1,0,0],[1,-1,-1,0,0,-1,1,0],"
    "[-1,1,-1,0,0,-1,0,1],[-1,-1,1,0,0,1,1,1]],"
    "\"primitives\":[{\"indices\":[0,1,2,0,2,3,0,3,1,1,3,2]}]}";
  const std::string camera_light =
    "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
    "entity sun\n Transform3D\n Light3D intensity=1\n";
  std::string authored(const char *mesh = "assets/quad.mesh.json", const char *material = "assets/red.material.json") {
    return std::string("scene 1 Test\nentity hero\n Transform3D\n MeshRenderer3D mesh=") + mesh +
           " material=" + material + "\n Motion3D velocity_x=1 angular_y=90\n" + camera_light;
  }
  struct TemporaryProject {
    std::filesystem::path root;
    TemporaryProject() {
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      root = std::filesystem::temp_directory_path() / ("blit-scene3d-" + std::to_string(stamp));
      CHECK(std::filesystem::create_directory(root));
      std::filesystem::create_directory(root / "assets");
      put("assets/quad.mesh.json", mesh_json);
      put("assets/red.material.json", "{\"version\":1,\"color\":[255,0,0]}");
      put("assets/green.material.json", "{\"version\":1,\"color\":[0,255,0]}");
      put("assets/tetra.mesh.json", hull_mesh_json);
      put("good.scene", authored());
    }
    ~TemporaryProject() { std::error_code ignored; std::filesystem::remove_all(root, ignored); }
    void put(const char *path, const std::string &text) {
      std::ofstream stream(root / path, std::ios::binary);
      stream << text;
      stream.close();
      CHECK(bool(stream));
    }
  };
  sdk::Scene3DConfig config() {
    sdk::Scene3DConfig result;
    result.renderer = {8, 8, 8, 64 * 1024, {0, 0, 0}};
    result.max_objects = 16;
    result.max_draws = 8;
    return result;
  }
  struct Runtime {
    TemporaryProject project;
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::World world{16};
    sdk::ComponentPool<sdk::Name> names{world, 16};
    sdk::ComponentPool<sdk::Transform3D> transforms{world, 16};
    sdk::ComponentPool<sdk::MeshRenderer3D> meshes{world, 16};
    sdk::ComponentPool<sdk::Camera3D> cameras{world, 16};
    sdk::ComponentPool<sdk::Light3D> lights{world, 16};
    sdk::ComponentPool<sdk::Motion3D> motions{world, 16};
    sdk::ComponentPool<sdk::Parent3D> parents{world, 16};
    sdk::ComponentPool<sdk::Sprite3D> sprites{world,16};
    sdk::ComponentPool<sdk::Ui3D> panels{world,16};
    sdk::ComponentPool<sdk::RigidBody3D> rigid_bodies{world, 16};
    sdk::ComponentPool<sdk::Collider3D> colliders{world, 16};
    sdk::ComponentPool<sdk::CharacterController3D> controllers{world, 16};
    sdk::ComponentPool<sdk::TriggerVolume3D> triggers{world, 16};
    sdk::ComponentPool<sdk::Velocity3D> velocities{world, 16};
    sdk::ComponentPool<sdk::Joint3D> joints{world, 16};
    sdk::ComponentPool<sdk::Rope3D> ropes{world, 16};
    sdk::ComponentPool<sdk::BuoyancyZone3D> buoyancy_zones{world, 16};
    sdk::ComponentPool<sdk::Zone3D> visibility_zones{world, 16};
    sdk::ComponentPool<sdk::Portal3D> portals{world, 16};
    sdk::ComponentPool<sdk::ZoneMember3D> memberships{world, 16};
    sdk::ComponentPool<sdk::Lod3D> lods{world, 16};
    sdk::ComponentPool<sdk::Animator3D> animators{world, 16};
    sdk::ComponentPool<sdk::Ragdoll3D> ragdolls{world, 16};
    sdk::ComponentPool<sdk::RoundShadow3D> round_shadows{world, 16};
    sdk::ComponentPool<sdk::CameraRig3D> camera_rigs{world, 16};
    sdk::ComponentPool<sdk::Decal3D> decals{world, 16};
    sdk::ComponentPool<sdk::UvScroll3D> uv_scrolls{world, 16};
    sdk::ComponentPool<sdk::PostFx3D> post_effects{world, 16};
    sdk::ComponentPool<sdk::Sky3D> skies{world, 16};
    sdk::ComponentPool<sdk::Fog3D> fogs{world, 16};
    sdk::ComponentPool<sdk::Weather3D> weathers{world, 16};
    sdk::ComponentPool<sdk::Water3D> waters{world, 16};
    sdk::ComponentPool<sdk::LightBeam3D> light_beams{world, 16};
    sdk::ComponentPool<sdk::Vfx3D> effects{world, 16};
    sdk::Scene3D scene;
    sdk::SceneRuntime scenes;
    std::vector<std::shared_ptr<const std::string>> sources;
    sdk::SceneError error;
    uint32_t time = 1000;
    uint32_t reads = 0;
    explicit Runtime(const sdk::Scene3DConfig &configuration = config())
      : assets(std::make_shared<sdk::ProjectAssets>(project.root)), scene(configuration),
        scenes(world, {16, 160, 768, 4}, {this, read, finish, prepare, restore}) {}
    static bool read(void *context, std::string_view path, std::string_view &text) {
      auto &self = *static_cast<Runtime *>(context);
      ++self.reads;
      try {
        self.sources.push_back(self.assets->text(path));
        text = *self.sources.back();
        return true;
      } catch(const sdk::ProjectAssetError &) { return false; }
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
      if(success) self.scene.reset_clock(self.time);
      self.sources.clear();
    }
    void open() { CHECK(scenes.load("good.scene", error)); }
    sdk::Transform3D &hero() { return *world.get<sdk::Transform3D>(world.find("hero")); }
    uint32_t document_index(sdk::Entity entity) const {
      for(uint32_t index = 0; index < scenes.object_binding_count(); ++index)
        if(scenes.object_binding(index).index()==entity.index() && scenes.object_binding(index).generation()==entity.generation()) return index;
      CHECK(false);
      return sdk::scene_end;
    }
    void step(unsigned count = 1) {
      for(unsigned index = 0; index < count; ++index) {
        time += 10;
        scene.update(time);
        CHECK(scene.stats().last_update_steps == 1);
      }
    }
  };
  struct Frame {
    static constexpr uint16_t guard = 0xa55a;
    static constexpr size_t guards = 16;
    size_t pixels;
    std::vector<uint16_t> storage;
    blit::Surface surface;
    Frame() : pixels(size_t(sdk::Renderer3D::render_width()) * sdk::Renderer3D::render_height()),
              storage(pixels + 2 * guards, guard),
              surface(reinterpret_cast<uint8_t *>(storage.data() + guards), blit::PixelFormat::RGB565,
                      blit::Size(sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height())) {}
    std::vector<uint16_t> capture(sdk::Scene3D &scene, const sdk::Camera3DValue *navigation = nullptr) {
      sdk::Error3D error;
      CHECK(scene.render(surface, error, navigation));
      CHECK(error == sdk::Error3D::None);
      CHECK(std::all_of(storage.begin(), storage.begin() + guards, [](uint16_t value) { return value == guard; }));
      CHECK(std::all_of(storage.end() - guards, storage.end(), [](uint16_t value) { return value == guard; }));
      return {storage.begin() + guards, storage.end() - guards};
    }
  };
  void new_runtime_components_require_prepared_entities() {
    Runtime runtime;
    runtime.open();
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    const auto extra = runtime.world.create("extra");
    CHECK(extra);
    // An unrelated live entity is not new 3D geometry.
    CHECK(frame.capture(runtime.scene) == baseline);
    CHECK(runtime.world.add<sdk::Ui3D>(extra));
    sdk::Error3D error;
    // A component-only entity must be detected even without Transform3D.
    CHECK(!runtime.scene.render(frame.surface, error));
    CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(runtime.world.remove<sdk::Ui3D>(extra));
    CHECK(frame.capture(runtime.scene) == baseline);
    CHECK(runtime.world.add<sdk::Transform3D>(extra));
    CHECK(runtime.world.add<sdk::MeshRenderer3D>(extra));
    // Several component pools may contain the same unprepared entity.
    CHECK(!runtime.scene.render(frame.surface, error));
    CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(runtime.world.destroy(extra));
    CHECK(frame.capture(runtime.scene) == baseline);
  }
  struct Channels { uint64_t red=0,green=0,blue=0; };
  Channels channels(const std::vector<uint16_t> &pixels) {
    Channels result;
    for(const auto pixel:pixels) {
      result.red += (pixel&31)*8;
      result.green += ((pixel>>5)&63)*4;
      result.blue += ((pixel>>11)&31)*8;
    }
    return result;
  }
  void same_resources(const sdk::Stats3D &before, const sdk::Stats3D &after) {
    CHECK(before.meshes == after.meshes);
    CHECK(before.textures == after.textures);
    CHECK(before.instances == after.instances);
    CHECK(before.resource_bytes == after.resource_bytes);
  }
  bool near(float actual, float expected, float tolerance = .00002f) {
    return std::fabs(actual - expected) <= tolerance;
  }
  void same_affine(const sdk::Affine3D &actual, const sdk::Affine3D &expected) {
    for(size_t index = 0; index < actual.m.size(); ++index) CHECK(near(actual.m[index], expected.m[index]));
  }
  sdk::PhysicsBodyState3D body_state(Runtime &runtime, sdk::Entity entity) {
    CHECK(runtime.scene.physics());
    const auto handle = runtime.scene.physics_body(entity);
    CHECK(handle);
    sdk::PhysicsBodyState3D result;
    sdk::PhysicsError3D error;
    CHECK(runtime.scene.physics()->body_state(handle, result, error));
    CHECK(error == sdk::PhysicsError3D::None);
    return result;
  }
  void published_body_matches_simulation(Runtime &runtime, sdk::Entity entity) {
    const auto body = body_state(runtime, entity);
    sdk::Affine3D actual;
    CHECK(runtime.scene.world_transform(runtime.document_index(entity), actual));
    CHECK(near(actual.m[3], body.pose.position.x));
    CHECK(near(actual.m[7], body.pose.position.y));
    CHECK(near(actual.m[11], body.pose.position.z));
    sdk::Transform3DValue rigid;
    CHECK(sdk::affine3d_to_trs(actual, rigid));
    const auto expected = sdk::affine3d({body.pose.position, body.pose.rotation_x, body.pose.rotation_y,
      body.pose.rotation_z, body.pose.rotation_w, rigid.scale});
    same_affine(actual, expected);
    const auto *velocity = runtime.world.get<sdk::Velocity3D>(entity);
    CHECK(velocity);
    CHECK(near(velocity->x, body.velocity.x));
    CHECK(near(velocity->y, body.velocity.y));
    CHECK(near(velocity->z, body.velocity.z));
    CHECK(near(velocity->angular_x, body.angular_velocity.x));
    CHECK(near(velocity->angular_y, body.angular_velocity.y));
    CHECK(near(velocity->angular_z, body.angular_velocity.z));
  }
  const std::string hierarchy_scene =
    "scene 1 Hierarchy\nentity hero\n Transform3D x=.25 y=.1 scale_x=.5 scale_y=.5 scale_z=.5\n"
    " Parent3D parent=@branch\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    "entity branch\n Transform3D rotation_z=.3826834324 rotation_w=.9238795325\n Parent3D parent=@root\n"
    "entity root\n Transform3D x=-.25 scale_x=2\n Parent3D parent=null\n" + camera_light;
  void hierarchy_preserves_shear_in_queries_and_actual_render() {
    Runtime runtime;
    runtime.project.put("hierarchy.scene", hierarchy_scene);
    CHECK(runtime.scenes.load("hierarchy.scene", runtime.error));
    const auto hero = runtime.world.find("hero");
    const auto index = runtime.document_index(hero);
    const float diagonal = std::sqrt(.5f);
    // S(2,1,1) * Rz(45) * T(.25,.1,0) * S(.5): columns are not orthogonal.
    sdk::Affine3D expected;
    expected.m = {diagonal, -diagonal, 0, -.25f + .3f * diagonal,
                  .5f * diagonal, .5f * diagonal, 0, .35f * diagonal,
                  0, 0, .5f, 0};
    sdk::Affine3D world, parent;
    CHECK(runtime.scene.world_transform(index, world));
    same_affine(world, expected);
    CHECK(std::fabs(world.m[0] * world.m[1] + world.m[4] * world.m[5]) > .3f);
    CHECK(runtime.scene.parent_transform(index, parent));
    sdk::Affine3D expected_parent;
    expected_parent.m = {2 * diagonal, -2 * diagonal, 0, -.25f,
                        diagonal, diagonal, 0, 0, 0, 0, 1, 0};
    same_affine(parent, expected_parent);
    CHECK(runtime.scene.parent_transform(runtime.document_index(runtime.world.find("root")), parent));
    same_affine(parent, sdk::Affine3D{});
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    CHECK(channels(baseline).red > 0);
    // Check the silhouette against independent world-space geometry, not a baked
    // mesh's pixel bytes: create_mesh packs each mesh against its own signed16
    // extent, so mathematically equivalent meshes need not have identical edges.
    const auto check_silhouette = [](const std::vector<uint16_t> &pixels, double root_x) {
      const int width = sdk::Renderer3D::render_width();
      const int height = sdk::Renderer3D::render_height();
      const double diagonal = std::sqrt(.5);
      // The authored camera looks down -Z from z=5, with vertical FOV 60 degrees.
      const double focal = height / (10.0 * std::tan(std::acos(-1.0) / 6.0));
      struct Point { double x, y; };
      const Point corners[] = {{-1,-1},{1,-1},{1,1},{-1,1}};
      Point projected[4];
      double min_x = width, max_x = 0, min_y = height, max_y = 0;
      for(unsigned corner = 0; corner < 4; ++corner) {
        const double world_x = root_x + .3 * diagonal + diagonal * (corners[corner].x - corners[corner].y);
        const double world_y = .35 * diagonal + .5 * diagonal * (corners[corner].x + corners[corner].y);
        projected[corner] = {width * .5 + focal * world_x, height * .5 - focal * world_y};
        min_x = std::min(min_x, projected[corner].x);
        max_x = std::max(max_x, projected[corner].x);
        min_y = std::min(min_y, projected[corner].y);
        max_y = std::max(max_y, projected[corner].y);
      }
      struct Edge { double nx, ny, offset; };
      Edge edges[4];
      for(unsigned edge = 0; edge < 4; ++edge) {
        const auto &a = projected[edge];
        const auto &b = projected[(edge + 1) % 4];
        const double dx = b.x - a.x, dy = b.y - a.y;
        const double length = std::hypot(dx, dy);
        // Clockwise screen-space winding: positive distance is inside.
        edges[edge] = {dy / length, -dx / length, (a.y * dx - a.x * dy) / length};
      }
      // Packing and lookup-table projection errors here are subpixel. Two pixels
      // allow pixel-center edge ownership and fixed-point raster rounding only;
      // the interior and exterior still distinguish shear from an orthogonal TRS.
      constexpr double tolerance = 2.0;
      double actual_min_x = width, actual_max_x = 0, actual_min_y = height, actual_max_y = 0;
      unsigned interior_pixels = 0, red_pixels = 0;
      for(int y = 0; y < height; ++y) for(int x = 0; x < width; ++x) {
        double distance = std::numeric_limits<double>::infinity();
        for(const auto &edge : edges)
          distance = std::min(distance, edge.nx * (x + .5) + edge.ny * (y + .5) + edge.offset);
        const auto pixel = pixels[size_t(y) * width + x];
        const bool red = (pixel & 0xf800) != 0;
        CHECK(pixel == 0 || red);
        if(distance > tolerance) { CHECK(red); ++interior_pixels; }
        if(distance < -tolerance) CHECK(pixel == 0);
        if(red) {
          ++red_pixels;
          actual_min_x = std::min(actual_min_x, x + .5);
          actual_max_x = std::max(actual_max_x, x + .5);
          actual_min_y = std::min(actual_min_y, y + .5);
          actual_max_y = std::max(actual_max_y, y + .5);
        }
      }
      CHECK(interior_pixels > 0 && red_pixels > 0);
      CHECK(std::fabs(actual_min_x - min_x) <= tolerance);
      CHECK(std::fabs(actual_max_x - max_x) <= tolerance);
      CHECK(std::fabs(actual_min_y - min_y) <= tolerance);
      CHECK(std::fabs(actual_max_y - max_y) <= tolerance);
    };
    check_silhouette(baseline, -.25);
    auto *root = runtime.world.get<sdk::Transform3D>(runtime.world.find("root"));
    CHECK(root);
    root->x += .4f;
    CHECK(runtime.scene.world_transform(index, world));
    CHECK(near(world.m[3], expected.m[3] + .4f));
    const auto moved = frame.capture(runtime.scene);
    CHECK(moved != baseline);
    check_silhouette(moved, -.25 + .4);
    root->x -= .4f;
    check_silhouette(frame.capture(runtime.scene), -.25);
    world.m.fill(123);
    const auto unchanged = world;
    CHECK(!runtime.scene.world_transform(sdk::scene_end, world));
    CHECK(world.m == unchanged.m);
    CHECK(!runtime.scene.parent_transform(sdk::scene_end, world));
    CHECK(world.m == unchanged.m);
  }
  void invalid_hierarchies_are_transactional_and_runtime_cycles_recover() {
    Runtime runtime;
    runtime.project.put("hierarchy.scene", hierarchy_scene);
    CHECK(runtime.scenes.load("hierarchy.scene", runtime.error));
    const auto hero = runtime.world.find("hero");
    const auto root = runtime.world.find("root");
    const auto index = runtime.document_index(hero);
    sdk::Affine3D baseline_world;
    CHECK(runtime.scene.world_transform(index, baseline_world));
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    const auto resources = runtime.scene.stats().session;
    const std::string bad_scenes[] = {
      "scene 1 Self\nentity bad\n Transform3D\n Parent3D parent=@bad\n",
      "scene 1 Cycle\nentity a\n Transform3D\n Parent3D parent=@b\n"
      "entity b\n Transform3D\n Parent3D parent=@a\n",
      "scene 1 Missing\nentity bad\n Transform3D\n Parent3D parent=@missing\n",
      "scene 1 NoPose\nentity bad\n Transform3D\n Parent3D parent=@target\nentity target\n"
    };
    unsigned source = 0;
    for(const auto &text : bad_scenes) {
      const auto path = "bad-hierarchy-" + std::to_string(source++) + ".scene";
      runtime.project.put(path.c_str(), text + camera_light);
      CHECK(!runtime.scenes.load(path.c_str(), runtime.error));
      CHECK(runtime.world.alive(hero));
      same_resources(resources, runtime.scene.stats().session);
      sdk::Affine3D actual;
      CHECK(runtime.scene.world_transform(index, actual));
      same_affine(actual, baseline_world);
      CHECK(frame.capture(runtime.scene) == baseline);
    }
    auto *root_parent = runtime.world.get<sdk::Parent3D>(root);
    CHECK(root_parent);
    // Live world cycle, not merely a parse error.
    root_parent->parent = hero;
    sdk::Affine3D output;
    output.m.fill(321);
    const auto unchanged = output;
    CHECK(!runtime.scene.world_transform(index, output));
    CHECK(output.m == unchanged.m);
    CHECK(!runtime.scene.parent_transform(index, output));
    CHECK(output.m == unchanged.m);
    sdk::Error3D render_error;
    CHECK(!runtime.scene.render(frame.surface, render_error));
    CHECK(render_error == sdk::Error3D::InvalidTransform);
    root_parent->parent = {};
    CHECK(frame.capture(runtime.scene) == baseline);
    const auto stale = runtime.world.create("stale");
    CHECK(stale);
    CHECK(runtime.world.destroy(stale));
    root_parent->parent = stale;
    CHECK(!runtime.scene.world_transform(index, output));
    CHECK(output.m == unchanged.m);
    root_parent->parent = {};
    CHECK(frame.capture(runtime.scene) == baseline);
    // Existing child's parent disappears.
    CHECK(runtime.world.destroy(root));
    CHECK(!runtime.scene.world_transform(index, output));
    CHECK(output.m == unchanged.m);
    CHECK(!runtime.scene.render(frame.surface, render_error));
    CHECK(render_error == sdk::Error3D::InvalidTransform);
  }
  // Entities are authored child first, so document order is not parent order.
  const std::string family_scene =
    "scene 1 Family\nentity hero\n Transform3D x=1\n Parent3D parent=@branch\n Collider3D size_x=.5 size_y=.5 size_z=.5\n"
    "entity branch\n Transform3D x=1\n Parent3D parent=@root\nentity root\n Transform3D x=1\n"
    "entity second\n Transform3D y=2\n Parent3D parent=@root\nentity other\n Transform3D x=-4\n" + camera_light;
  float world_x(Runtime &runtime, const char *name) {
    sdk::Affine3D pose;
    CHECK(runtime.scene.world_transform(runtime.document_index(runtime.world.find(name)), pose));
    return pose.m[3];
  }
  void moved_ancestors_carry_their_unmoved_descendants() {
    Runtime runtime;
    runtime.project.put("family.scene", family_scene);
    CHECK(runtime.scenes.load("family.scene", runtime.error));
    const auto hero = runtime.world.find("hero"), branch = runtime.world.find("branch");
    auto &root_pose = *runtime.world.get<sdk::Transform3D>(runtime.world.find("root"));
    auto &branch_pose = *runtime.world.get<sdk::Transform3D>(branch);
    CHECK(near(world_x(runtime, "hero"), 3));
    root_pose.x = 5;
    sdk::SceneQueryHit3D hit;
    CHECK(runtime.scene.raycast_3d({7, 3, 0}, {0, -1, 0}, 5, UINT32_MAX, hit));
    CHECK(hit.entity.index() == hero.index());
    CHECK(near(world_x(runtime, "hero"), 7) && near(world_x(runtime, "branch"), 6) && near(world_x(runtime, "second"), 5));
    branch_pose.x = 2;
    CHECK(near(world_x(runtime, "hero"), 8) && near(world_x(runtime, "second"), 5));
    // Only the link of the middle entity changes; its child still has to follow.
    runtime.world.get<sdk::Parent3D>(branch)->parent = runtime.world.find("other");
    CHECK(near(world_x(runtime, "hero"), -1) && near(world_x(runtime, "branch"), -2));
    root_pose.x = 0;
    runtime.world.get<sdk::Transform3D>(runtime.world.find("other"))->x = 0;
    CHECK(near(world_x(runtime, "hero"), 3) && near(world_x(runtime, "second"), 0));
  }
  void poses_recover_in_full_after_a_failed_refresh() {
    Runtime runtime;
    runtime.project.put("family.scene", family_scene);
    CHECK(runtime.scenes.load("family.scene", runtime.error));
    auto &root_pose = *runtime.world.get<sdk::Transform3D>(runtime.world.find("root"));
    auto &branch_pose = *runtime.world.get<sdk::Transform3D>(runtime.world.find("branch"));
    CHECK(near(world_x(runtime, "hero"), 3));
    // Each scale is legal; together they leave the child no inverse. The refresh fails after the
    // parents were rebuilt and before the root's other child was.
    const auto shrink = [](sdk::Transform3D &pose, float scale) { pose.scale_x = pose.scale_y = pose.scale_z = scale; };
    root_pose.x = 5;
    shrink(branch_pose, 1e-30f);
    shrink(runtime.hero(), 1e-30f);
    sdk::Affine3D pose;
    for(unsigned attempt = 0; attempt < 2; ++attempt)
      CHECK(!runtime.scene.world_transform(runtime.document_index(runtime.world.find("second")), pose));
    // Only the child is put right, so the others must still be known as out of date.
    shrink(runtime.hero(), 1);
    CHECK(near(world_x(runtime, "second"), 5) && near(world_x(runtime, "branch"), 6) && near(world_x(runtime, "hero"), 6));
    shrink(branch_pose, 1);
    CHECK(near(world_x(runtime, "hero"), 7));
  }
  const std::string falling_scene =
    "scene 1 Falling\nentity hero\n Transform3D y=3\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    " RigidBody3D restitution=0 linear_damping=0 angular_damping=0\n Collider3D shape=1 radius=.5\n Velocity3D\n"
    "entity floor\n Transform3D y=-.5\n RigidBody3D mode=0 restitution=0\n"
    " Collider3D size_x=20 size_y=1 size_z=20\n"
    "entity camera\n Transform3D y=1.5 z=8\n Camera3D far_plane=20\n"
    "entity sun\n Transform3D\n Light3D intensity=1\n";
  void physics_falls_rests_and_publishes_without_render_advancing() {
    Runtime runtime;
    runtime.project.put("fall.scene", falling_scene);
    CHECK(runtime.scenes.load("fall.scene", runtime.error));
    const auto hero = runtime.world.find("hero");
    const auto floor = runtime.world.find("floor");
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    CHECK(channels(baseline).red > 0);
    runtime.scene.update(runtime.time);
    CHECK(runtime.hero().y == 3);
    runtime.step(20);
    CHECK(runtime.hero().y < 2.9f);
    CHECK(runtime.world.get<sdk::Velocity3D>(hero)->y < -1);
    published_body_matches_simulation(runtime, hero);
    CHECK(frame.capture(runtime.scene) != baseline);
    runtime.step(600);
    CHECK(near(runtime.hero().y, .5f, .08f));
    CHECK(std::fabs(runtime.world.get<sdk::Velocity3D>(hero)->y) < .15f);
    published_body_matches_simulation(runtime, hero);
    CHECK(near(body_state(runtime, floor).pose.position.y, -.5f));
    const auto resting_pose = runtime.hero();
    const auto resting_velocity = *runtime.world.get<sdk::Velocity3D>(hero);
    const auto resting_frame = frame.capture(runtime.scene);
    for(unsigned index = 0; index < 5; ++index) {
      CHECK(frame.capture(runtime.scene) == resting_frame);
      runtime.scene.update(runtime.time);
      CHECK(runtime.hero().y == resting_pose.y);
      CHECK(runtime.world.get<sdk::Velocity3D>(hero)->y == resting_velocity.y);
    }
  }
  const std::string impulse_scene =
    "scene 1 Impulses\nentity hero\n Transform3D x=.25\n Parent3D parent=@root\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    " RigidBody3D mass=2 linear_damping=0 angular_damping=0 can_sleep=false\n Collider3D\n Velocity3D x=1\n"
    "entity root\n Transform3D x=1 y=2 rotation_z=.7071067812 rotation_w=.7071067812"
    " scale_x=2 scale_y=2 scale_z=2\n" + camera_light;
  void physics_impulses_publish_local_poses_and_velocity() {
    auto configuration = config();
    configuration.physics.gravity = {};
    Runtime runtime(configuration);
    runtime.project.put("impulse.scene", impulse_scene);
    CHECK(runtime.scenes.load("impulse.scene", runtime.error));
    const auto hero = runtime.world.find("hero");
    const auto handle = runtime.scene.physics_body(hero);
    CHECK(handle);
    CHECK(!runtime.scene.physics_body(runtime.world.find("camera")));
    runtime.step();
    CHECK(near(body_state(runtime, hero).pose.position.x, 1.01f));
    CHECK(near(runtime.hero().x, .25f));
    CHECK(near(runtime.hero().y, -.005f));
    published_body_matches_simulation(runtime, hero);
    sdk::PhysicsError3D error;
    CHECK(runtime.scene.physics()->apply_impulse(handle, {2,0,0}, error));
    CHECK(error == sdk::PhysicsError3D::None);
    CHECK(near(body_state(runtime, hero).velocity.x, 2));
    CHECK(near(runtime.world.get<sdk::Velocity3D>(hero)->x, 1));
    CHECK(runtime.scene.physics()->apply_angular_impulse(handle, {0,0,.1f}, error));
    CHECK(error == sdk::PhysicsError3D::None);
    const auto before = runtime.hero();
    Frame frame;
    frame.capture(runtime.scene);
    CHECK(runtime.hero().y == before.y);
    CHECK(runtime.hero().rotation_z == before.rotation_z);
    runtime.step();
    CHECK(near(body_state(runtime, hero).pose.position.x, 1.03f));
    CHECK(near(runtime.hero().y, -.015f));
    CHECK(std::fabs(runtime.hero().rotation_z - before.rotation_z) > .00001f);
    CHECK(runtime.world.get<sdk::Velocity3D>(hero)->angular_z > .01f);
    published_body_matches_simulation(runtime, hero);
    runtime.world.get<sdk::Velocity3D>(hero)->x = -1;
    runtime.step();
    CHECK(near(body_state(runtime, hero).velocity.x, -1));
    CHECK(near(body_state(runtime, hero).pose.position.x, 1.02f));
    published_body_matches_simulation(runtime, hero);
  }
  void kinematic_motion_reaches_physics_targets_in_parent_space() {
    Runtime runtime;
    runtime.project.put("kinematic.scene",
      "scene 1 Kinematic\nentity hero\n Transform3D x=.5\n Parent3D parent=@root\n"
      " RigidBody3D mode=2\n Collider3D\n Velocity3D\n Motion3D velocity_x=1 angular_z=90\n"
      "entity root\n Transform3D x=-1 y=1 rotation_z=.7071067812 rotation_w=.7071067812"
      " scale_x=2 scale_y=2 scale_z=2\n" + camera_light);
    CHECK(runtime.scenes.load("kinematic.scene", runtime.error));
    const auto hero = runtime.world.find("hero");
    runtime.step(10);
    CHECK(near(runtime.hero().x, .6f));
    CHECK(near(runtime.hero().y, 0));
    CHECK(near(runtime.hero().rotation_z, std::sin(9.f * 3.14159265358979323846f / 360)));
    const auto moving = body_state(runtime, hero);
    CHECK(near(moving.pose.position.x, -1));
    CHECK(near(moving.pose.position.y, 2.2f));
    CHECK(near(moving.velocity.x, 0, .001f));
    CHECK(near(moving.velocity.y, 2, .003f));
    published_body_matches_simulation(runtime, hero);
    auto *rigid_body = runtime.world.get<sdk::RigidBody3D>(hero);
    CHECK(rigid_body);
    // A live edit must not let Motion3D move a dynamic collider.
    rigid_body->mode = sdk::PhysicsMode3D::Dynamic;
    runtime.time += 10;
    runtime.scene.update(runtime.time);
    CHECK(runtime.scene.stats().last_update_steps == 0);
    CHECK(near(runtime.hero().x, .6f));
    CHECK(near(body_state(runtime, hero).pose.position.y, moving.pose.position.y));
    CHECK(near(body_state(runtime, hero).velocity.y, moving.velocity.y));
    rigid_body->mode = sdk::PhysicsMode3D::Kinematic;
    runtime.world.get<sdk::Motion3D>(hero)->enabled = false;
    runtime.step(10);
    CHECK(near(runtime.hero().x, .6f));
    CHECK(near(body_state(runtime, hero).pose.position.y, 2.2f));
    CHECK(near(body_state(runtime, hero).velocity.y, 0, .003f));
  }
  void kinematic_snapshot_restores_published_velocity() {
    Runtime runtime;
    runtime.project.put("kinematic-snapshot.scene", "scene 1 KinematicSnapshot\nentity hero\n Transform3D\n"
      " RigidBody3D mode=2\n Collider3D\n Velocity3D\n Motion3D velocity_x=1\n" + camera_light);
    CHECK(runtime.scenes.load("kinematic-snapshot.scene", runtime.error));
    runtime.step(10);
    const float saved_x=runtime.hero().x;
    CHECK(near(runtime.world.get<sdk::Velocity3D>(runtime.world.find("hero"))->x,1));
    char snapshot[16384];const int length=runtime.scenes.save(snapshot,sizeof(snapshot));
    CHECK(length>0);
    runtime.step(10);
    CHECK(runtime.hero().x>saved_x+.09f);
    CHECK(runtime.scenes.restore({snapshot,size_t(length)},runtime.error));
    CHECK(near(runtime.hero().x,saved_x));
    CHECK(near(runtime.world.get<sdk::Velocity3D>(runtime.world.find("hero"))->x,1));
    runtime.step();
    CHECK(near(runtime.hero().x,saved_x+.01f));
    CHECK(near(body_state(runtime,runtime.world.find("hero")).velocity.x,1,.003f));
  }
  void invalid_physics_loads_preserve_active_simulation_and_pending_force() {
    auto configuration = config();
    configuration.physics.gravity = {};
    Runtime runtime(configuration);
    runtime.project.put("impulse.scene", impulse_scene);
    CHECK(runtime.scenes.load("impulse.scene", runtime.error));
    const auto hero = runtime.world.find("hero");
    runtime.step(3);
    auto *physics = runtime.scene.physics();
    const auto handle = runtime.scene.physics_body(hero);
    sdk::PhysicsError3D error;
    CHECK(physics->apply_impulse(handle, {2,0,0}, error));
    CHECK(error == sdk::PhysicsError3D::None);
    CHECK(physics->apply_force(handle, {100,0,0}, error));
    CHECK(error == sdk::PhysicsError3D::None);
    const auto state = body_state(runtime, hero);
    const auto pose = runtime.hero();
    const auto velocity = *runtime.world.get<sdk::Velocity3D>(hero);
    const auto resources = runtime.scene.stats().session;
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    const std::string bad_scenes[] = {
      "scene 1 Nonuniform\nentity bad\n Transform3D\n Parent3D parent=@root\n RigidBody3D\n Collider3D\n"
      "entity root\n Transform3D scale_x=2\n",
      "scene 1 Sheared\nentity bad\n Transform3D\n Parent3D parent=@branch\n RigidBody3D\n Collider3D\n"
      "entity branch\n Transform3D rotation_z=.3826834324 rotation_w=.9238795325\n Parent3D parent=@root\n"
      "entity root\n Transform3D scale_x=2\n",
      "scene 1 DynamicMotion\nentity bad\n Transform3D\n RigidBody3D\n Collider3D\n Motion3D velocity_x=1\n",
      "scene 1 StaticMotion\nentity bad\n Transform3D\n Collider3D\n Motion3D velocity_x=1\n",
      "scene 1 KinematicVelocity\nentity bad\n Transform3D\n RigidBody3D mode=2\n Collider3D\n Velocity3D x=1\n",
      "scene 1 InvalidCollider\nentity bad\n Transform3D\n RigidBody3D\n Collider3D radius=-1\n",
      "scene 1 NonBodyJoint\nentity a\n Transform3D\n RigidBody3D\n Collider3D\n"
      "entity b\n Transform3D x=2\nentity joint\n Joint3D a=@a b=@b\n"
    };
    unsigned source = 0;
    for(const auto &text : bad_scenes) {
      const auto path = "bad-physics-" + std::to_string(source++) + ".scene";
      runtime.project.put(path.c_str(), text + camera_light);
      CHECK(!runtime.scenes.load(path.c_str(), runtime.error));
      CHECK(runtime.world.alive(hero));
      CHECK(runtime.scene.physics() == physics);
      const auto current_handle = runtime.scene.physics_body(hero);
      CHECK(current_handle.value.owner == handle.value.owner);
      CHECK(current_handle.value.slot == handle.value.slot);
      CHECK(current_handle.value.generation == handle.value.generation);
      CHECK(runtime.hero().x == pose.x && runtime.hero().y == pose.y);
      CHECK(runtime.world.get<sdk::Velocity3D>(hero)->x == velocity.x);
      const auto current = body_state(runtime, hero);
      CHECK(current.pose.position.x == state.pose.position.x);
      CHECK(current.velocity.x == state.velocity.x);
      same_resources(resources, runtime.scene.stats().session);
      CHECK(frame.capture(runtime.scene) == baseline);
    }
    runtime.step();
    // The active impulse and queued force survive every failed prepare/finish.
    CHECK(near(body_state(runtime, hero).velocity.x, 2.5f, .002f));
    CHECK(body_state(runtime, hero).pose.position.x > state.pose.position.x + .02f);
    published_body_matches_simulation(runtime, hero);
  }
  void physics_reset_restore_reload_rebinds_and_discards_old_world() {
    Runtime runtime;
    runtime.project.put("fall.scene", falling_scene);
    CHECK(runtime.scenes.load("fall.scene", runtime.error));
    Frame frame;
    const auto initial_frame = frame.capture(runtime.scene);
    auto hero = runtime.world.find("hero");
    runtime.step(20);
    const float previous_y = runtime.hero().y;
    runtime.time += 5000;
    runtime.scene.reset_clock(runtime.time);
    runtime.scene.update(runtime.time);
    CHECK(runtime.hero().y == previous_y);
    runtime.step();
    CHECK(runtime.hero().y < previous_y);
    const auto saved_pose = runtime.hero();
    const auto saved_velocity = *runtime.world.get<sdk::Velocity3D>(hero);
    const auto saved_frame = frame.capture(runtime.scene);
    const auto old_handle = runtime.scene.physics_body(hero);
    char snapshot[16384];
    const auto length = runtime.scenes.save(snapshot, sizeof(snapshot));
    CHECK(length > 0);
    runtime.step(10);
    CHECK(runtime.hero().y < saved_pose.y);
    CHECK(runtime.scenes.restore({snapshot, size_t(length)}, runtime.error));
    CHECK(!runtime.world.alive(hero));
    CHECK(!runtime.scene.physics_body(hero));
    hero = runtime.world.find("hero");
    CHECK(near(runtime.hero().y, saved_pose.y));
    CHECK(near(runtime.world.get<sdk::Velocity3D>(hero)->y, saved_velocity.y));
    published_body_matches_simulation(runtime, hero);
    CHECK(frame.capture(runtime.scene) == saved_frame);
    sdk::PhysicsBodyState3D output;
    output.pose.position.y = 123;
    sdk::PhysicsError3D error;
    CHECK(!runtime.scene.physics()->body_state(old_handle, output, error));
    CHECK(error == sdk::PhysicsError3D::InvalidHandle);
    CHECK(output.pose.position.y == 123);
    runtime.scene.update(runtime.time);
    CHECK(near(runtime.hero().y, saved_pose.y));
    runtime.step();
    CHECK(runtime.hero().y < saved_pose.y);
    const auto restored_handle = runtime.scene.physics_body(hero);
    const auto restored_entity = hero;
    CHECK(runtime.scenes.load("fall.scene", runtime.error));
    CHECK(!runtime.world.alive(restored_entity));
    CHECK(!runtime.scene.physics_body(restored_entity));
    hero = runtime.world.find("hero");
    CHECK(runtime.hero().y == 3);
    CHECK(runtime.world.get<sdk::Velocity3D>(hero)->y == 0);
    CHECK(!runtime.scene.physics()->body_state(restored_handle, output, error));
    CHECK(error == sdk::PhysicsError3D::InvalidHandle);
    CHECK(frame.capture(runtime.scene) == initial_frame);
    runtime.scene.update(runtime.time);
    CHECK(runtime.hero().y == 3);
    runtime.step();
    CHECK(runtime.hero().y < 3);
    published_body_matches_simulation(runtime, hero);
    runtime.project.put("empty-physics.scene", "scene 1 Empty\nentity empty\n");
    CHECK(runtime.scenes.load("empty-physics.scene", runtime.error));
    CHECK(!runtime.world.alive(hero));
    CHECK(!runtime.scene.physics());
    CHECK(!runtime.scene.physics_body(hero));
    const auto cleared = frame.capture(runtime.scene);
    CHECK(std::all_of(cleared.begin(), cleared.end(), [](uint16_t pixel) { return pixel == 0; }));
  }
  void authored_joints_hold_retarget_and_release_published_bodies() {
    Runtime runtime;
    runtime.project.put("joint.scene",
      "scene 1 Joint\nentity anchor\n Transform3D y=3\n RigidBody3D mode=0 trigger=true\n Collider3D\n"
      "entity hero\n Transform3D y=1\n RigidBody3D trigger=true linear_damping=0 angular_damping=0 can_sleep=false\n"
      " Collider3D\n Velocity3D\nentity tether\n Joint3D a=@anchor b=@hero rest_length=2\n" + camera_light);
    CHECK(runtime.scenes.load("joint.scene", runtime.error));
    const auto hero = runtime.world.find("hero");
    runtime.step(150);
    CHECK(near(runtime.hero().y, 1, .08f));
    CHECK(near(body_state(runtime, runtime.world.find("anchor")).pose.position.y, 3));
    published_body_matches_simulation(runtime, hero);
    auto *joint = runtime.world.get<sdk::Joint3D>(runtime.world.find("tether"));
    CHECK(joint);
    joint->kind = sdk::PhysicsJointKind3D::Point;
    joint->anchor_a_y = -1;
    runtime.step(150);
    CHECK(near(runtime.hero().y, 2, .08f));
    published_body_matches_simulation(runtime, hero);
    const float held_y = runtime.hero().y;
    joint->enabled = false;
    runtime.step(20);
    CHECK(runtime.hero().y < held_y - .1f);
    CHECK(runtime.world.get<sdk::Velocity3D>(hero)->y < -1);
    published_body_matches_simulation(runtime, hero);
  }
  void authored_rope_renders_and_simulation_moves_its_segments() {
    Runtime runtime;
    runtime.project.put("rope.scene",
      "scene 1 Rope\nentity cord\n Transform3D y=1\n"
      " Rope3D start_x=-1 start_y=1 end_x=1 end_y=1 segments=6 fixed_end=false radius=.08\n" + camera_light);
    CHECK(runtime.scenes.load("rope.scene", runtime.error));
    Frame frame;
    const auto straight = frame.capture(runtime.scene);
    const auto tint = channels(straight);
    CHECK(tint.red + tint.green + tint.blue > 0);
    runtime.step(60);
    const auto falling = frame.capture(runtime.scene);
    CHECK(falling != straight);
    const auto falling_tint = channels(falling);
    CHECK(falling_tint.red + falling_tint.green + falling_tint.blue > 0);
    for(unsigned index = 0; index < 5; ++index) CHECK(frame.capture(runtime.scene) == falling);
    auto *transform = runtime.world.get<sdk::Transform3D>(runtime.world.find("cord"));
    CHECK(transform);
    // Fixed endpoint follows local-to-world authoring pose on Update.
    transform->x = .75f;
    runtime.step();
    CHECK(frame.capture(runtime.scene) != falling);
  }
  // Rope3D owns its appearance (Sprite3D/Ui3D precedent), so the fields it carries
  // all reach the drawn segments and a MeshRenderer3D on the same entity styles only
  // its own meshes. double_sided and cast_shadows are renderer-level and covered by
  // libs/three_d/tests/render_modes_test.cpp.
  void rope_segments_follow_rope3d_options_not_the_mesh_renderer() {
    Runtime runtime;
    // The MeshRenderer3D is authored invisible, so no quad is ever drawn: the rope
    // segments are the only geometry on screen and any frame change can only come
    // from options the segments obey. The tint it names is red, which no rope pixel
    // may ever show.
    runtime.project.put("rope_options.scene",
      "scene 1 RopeOptions\nentity cord\n Transform3D y=1\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json visible=false lighting=1\n"
      " Rope3D start_x=-1 start_y=1 end_x=1 end_y=1 segments=6 radius=.08\n" + camera_light);
    CHECK(runtime.scenes.load("rope_options.scene", runtime.error));
    Frame frame;
    const auto default_frame = frame.capture(runtime.scene);
    CHECK(channels(default_frame).red + channels(default_frame).green + channels(default_frame).blue > 0);
    auto *mesh = runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("cord"));
    auto *rope = runtime.world.get<sdk::Rope3D>(runtime.world.find("cord"));
    CHECK(mesh && rope);
    // A MeshRenderer3D shading mode no longer reaches the segments at all.
    mesh->lighting = sdk::LightingMode3D::Unlit;
    CHECK(frame.capture(runtime.scene) == default_frame);
    mesh->lighting = sdk::LightingMode3D::Gouraud;
    CHECK(frame.capture(runtime.scene) == default_frame);
    // Rope3D::lighting does reach them. The prism's per-vertex radial normals
    // smooth-shade under Gouraud, unlike Flat's one normal per face, and Unlit
    // skips shading, so all three differ from each other and back again.
    rope->lighting = sdk::LightingMode3D::Flat;
    const auto flat = frame.capture(runtime.scene);
    CHECK(flat != default_frame);
    rope->lighting = sdk::LightingMode3D::Unlit;
    const auto unlit = frame.capture(runtime.scene);
    CHECK(unlit != flat);
    rope->lighting = sdk::LightingMode3D::Gouraud;
    CHECK(frame.capture(runtime.scene) == default_frame);
    // The tint is the rope's own, not the primitive material's.
    rope->r = 20; rope->g = 200; rope->b = 30;
    CHECK(frame.capture(runtime.scene) != default_frame);
    rope->r = 165; rope->g = 115; rope->b = 65;
    CHECK(frame.capture(runtime.scene) == default_frame);
    // visible=false drops the segments from the frame; the rope keeps simulating.
    rope->visible = false;
    const auto hidden = frame.capture(runtime.scene);
    const auto hidden_channels = channels(hidden);
    CHECK(hidden_channels.red + hidden_channels.green + hidden_channels.blue == 0);
    rope->visible = true;
    CHECK(frame.capture(runtime.scene) == default_frame);
  }
  void rollback_preserves_world_and_actual_render() {
    Runtime runtime;
    runtime.open();
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    const auto tint = channels(baseline);
    CHECK(tint.red > tint.green && tint.red > tint.blue);
    const auto hero = runtime.world.find("hero");
    const auto resources = runtime.scene.stats().session;
    runtime.project.put("missing.scene", authored("assets/missing.mesh.json"));
    runtime.project.put("assets/broken.mesh.json", "{\"version\":1,\"vertices\":[]}");
    runtime.project.put("malformed.scene", authored("assets/broken.mesh.json"));
    runtime.project.put("preflight.scene", authored() + "entity unavailable\n Unattached3DTest value=1\n");
    runtime.project.put("invalid.scene", "scene 1 Bad\nentity bad\n Transform3D rotation_w=0\n" + camera_light);
    for(const auto *path : {"missing.scene", "malformed.scene", "preflight.scene", "invalid.scene"}) {
      CHECK(!runtime.scenes.load(path, runtime.error));
      CHECK(runtime.world.alive(hero));
      CHECK(runtime.hero().x == 0);
      same_resources(resources, runtime.scene.stats().session);
      CHECK(frame.capture(runtime.scene) == baseline);
    }
    const auto read_count = runtime.reads;
    for(int i = 0; i < 20; ++i) CHECK(frame.capture(runtime.scene) == baseline);
    CHECK(runtime.reads == read_count);
    same_resources(resources, runtime.scene.stats().session);
  }
  void combined_capacity_failure_releases_staged_instances() {
    auto bounded = config();
    // Active one + only one staging slot.
    bounded.renderer.max_instances = 2;
    Runtime runtime(bounded);
    runtime.open();
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    const auto resources = runtime.scene.stats().session;
    const auto hero = runtime.world.find("hero");
    runtime.project.put("full.scene", authored() +
      "entity extra\n Transform3D x=2\n MeshRenderer3D mesh=assets/quad.mesh.json\n");
    CHECK(!runtime.scenes.load("full.scene", runtime.error));
    CHECK(runtime.world.alive(hero));
    same_resources(resources, runtime.scene.stats().session);
    CHECK(frame.capture(runtime.scene) == baseline);
  }
  void resource_budget_failure_preserves_published_resources() {
    auto bounded = config();
    bounded.renderer.resource_budget_bytes = 4096;
    Runtime runtime(bounded);
    runtime.open();
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    const auto resources = runtime.scene.stats().session;
    const auto hero = runtime.world.find("hero");
    std::string geometry = "{\"version\":1,\"vertices\":[";
    std::string indices;
    for(int triangle = 0; triangle < 1000; ++triangle) {
      if(triangle) { geometry += ','; indices += ','; }
      const auto x = std::to_string(triangle % 100);
      const auto y = std::to_string(triangle / 100);
      const auto right = std::to_string(triangle % 100 + 1);
      const auto top = std::to_string(triangle / 100 + 1);
      geometry += '[' + x + ',' + y + ",0,0,0,1,0,0],[" + right + ',' + y +
                  ",0,0,0,1,1,0],[" + x + ',' + top + ",0,0,0,1,0,1]";
      indices += std::to_string(triangle * 3) + ',' + std::to_string(triangle * 3 + 1) + ',' + std::to_string(triangle * 3 + 2);
    }
    geometry += "],\"primitives\":[{\"indices\":[" + indices + "]}]}";
    runtime.project.put("assets/large.mesh.json", geometry);
    runtime.project.put("budget.scene", authored("assets/large.mesh.json"));
    CHECK(!runtime.scenes.load("budget.scene", runtime.error));
    CHECK(runtime.world.alive(hero));
    same_resources(resources, runtime.scene.stats().session);
    CHECK(frame.capture(runtime.scene) == baseline);
  }
  void shared_views_render_only_their_instances_and_retire_owners() {
    // Even before a renderer session exists, a successful empty render writes pixels.
    sdk::Scene3D unprepared(config());
    Frame initial;
    initial.surface.clip = blit::Rect(1,1,1,1);
    const auto clear = initial.capture(unprepared);
    CHECK(std::all_of(clear.begin(), clear.end(), [](uint16_t pixel) { return pixel == 0; }));
    CHECK(initial.surface.clip == blit::Rect(1,1,1,1));
    Runtime runtime;
    runtime.open();
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    const auto before = runtime.scene.stats().session;
    {
      sdk::Scene3D view(runtime.scene.session());
      sdk::SceneDocument document({16, 160, 768, 4});
      CHECK(sdk::read_scene(document, authored("assets/quad.mesh.json", "assets/green.material.json"), "asset.scene", {}, runtime.error));
      CHECK(view.prepare(document, runtime.assets, runtime.error, false));
      view.finish(true);
      CHECK(runtime.scene.stats().session.meshes == 1);
      CHECK(runtime.scene.stats().session.instances == 2);
      sdk::Camera3DValue navigation;
      navigation.position = {0, 0, 5}; navigation.target = {0, 0, 0};
      const auto green = frame.capture(view, &navigation);
      CHECK(green != baseline);
      const auto tint = channels(green);
      CHECK(tint.green > tint.red && tint.green > tint.blue);
      CHECK(frame.capture(runtime.scene) == baseline);
      sdk::Scene3D empty(runtime.scene.session());
      sdk::SceneDocument empty_document({16, 160, 768, 4});
      CHECK(sdk::read_scene(empty_document, "scene 1 Empty\nentity empty\n", "empty.scene", {}, runtime.error));
      CHECK(empty.prepare(empty_document, runtime.assets, runtime.error, false));
      empty.finish(true);
      const auto empty_pixels = frame.capture(empty);
      CHECK(std::all_of(empty_pixels.begin(), empty_pixels.end(), [](uint16_t pixel) { return pixel == 0; }));
      // Clearing one selected view cannot discard another view's retained instances.
      CHECK(frame.capture(runtime.scene) == baseline);
      CHECK(frame.capture(view, &navigation) == green);
    }
    same_resources(before, runtime.scene.stats().session);
    runtime.project.put("empty.scene", "scene 1 Empty\nentity empty\n");
    CHECK(runtime.scenes.load("empty.scene", runtime.error));
    CHECK(!runtime.scene.has_geometry());
    CHECK(runtime.scene.stats().session.meshes == 0);
    CHECK(runtime.scene.stats().session.instances == 0);
    const auto empty_pixels = frame.capture(runtime.scene);
    CHECK(std::all_of(empty_pixels.begin(), empty_pixels.end(), [](uint16_t pixel) { return pixel == 0; }));
  }
  void same_source_snapshot_stages_effective_asset_paths_and_rebinds() {
    Runtime runtime;
    runtime.open();
    Frame frame;
    const auto red = frame.capture(runtime.scene);
    const auto old_hero = runtime.world.find("hero");
    auto *mesh = runtime.world.get<sdk::MeshRenderer3D>(old_hero);
    std::strcpy(mesh->material, "assets/green.material.json");
    runtime.hero().x = .25f;
    char snapshot[8192];
    const auto length = runtime.scenes.save(snapshot, sizeof(snapshot));
    CHECK(length > 0);
    // Non-aligned endpoint: reset discards old partial-step debt.
    runtime.time = 2007;
    CHECK(runtime.scenes.restore({snapshot, size_t(length)}, runtime.error));
    CHECK(!runtime.world.alive(old_hero));
    CHECK(runtime.hero().x == .25f);
    CHECK(runtime.scenes.object_binding_count() == 3);
    CHECK(runtime.world.alive(runtime.scenes.object_binding(0)));
    CHECK(frame.capture(runtime.scene) != red);
    CHECK(runtime.scene.stats().session.instances == 1);
    CHECK(runtime.scene.stats().session.meshes == 1);
    // Paused redraw/Update has no elapsed simulation time.
    runtime.scene.update(runtime.time);
    CHECK(runtime.hero().x == .25f);
    // First Step after restore uses the endpoint clock.
    runtime.scene.update(runtime.time + 10);
    CHECK(runtime.scene.stats().last_update_steps == 1);
    CHECK(std::fabs(runtime.hero().x - .26f) < .00001f);
    const auto live = runtime.world.find("hero");
    const auto green = frame.capture(runtime.scene);
    std::string broken(snapshot, size_t(length));
    const auto material = broken.find("assets/green.material.json");
    CHECK(material != std::string::npos);
    broken.replace(material, std::strlen("assets/green.material.json"), "assets/missing.material.json");
    CHECK(!runtime.scenes.restore(broken, runtime.error));
    CHECK(runtime.world.alive(live));
    CHECK(frame.capture(runtime.scene) == green);
  }
  void restore_validates_prefabs_without_drawing_authored_placements() {
    Runtime runtime;
    runtime.open();
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    const auto hero = runtime.world.find("hero");
    char saved[8192];
    const int length = runtime.scenes.save(saved, sizeof(saved));
    CHECK(length > 0);
    std::string snapshot(saved, size_t(length));
    const auto source = snapshot.find("good.scene");
    CHECK(source != std::string::npos);
    snapshot.replace(source, std::strlen("good.scene"), "other.scene");
    runtime.project.put("other.scene", "scene 1 Other\nprefab extra\n Transform3D\n"
      " MeshRenderer3D mesh=assets/missing.mesh.json\nentity hero\n Transform3D x=3\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n" + camera_light);
    CHECK(!runtime.scenes.restore(snapshot, runtime.error));
    CHECK(runtime.world.alive(hero));
    CHECK(frame.capture(runtime.scene) == baseline);
    runtime.project.put("other.scene", "scene 1 Other\nprefab extra\n Transform3D\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json\nentity hero\n Transform3D x=3\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n" + camera_light);
    CHECK(runtime.scenes.restore(snapshot, runtime.error));
    CHECK(!runtime.world.alive(hero));
    CHECK(runtime.hero().x == 0);
    CHECK(frame.capture(runtime.scene) == baseline);
    CHECK(runtime.scene.stats().session.instances == 1);
    CHECK(runtime.scene.stats().session.meshes == 1);
  }
  void stationary_updates_observe_live_edits_and_reject_invalid_values() {
    for(bool with_motion : {false,true}) {
      Runtime runtime;
      runtime.project.put("stationary.scene",std::string("scene 1 Stationary\nentity hero\n Transform3D x=.5\n Parent3D parent=@root\n") +
        (with_motion ? " Motion3D enabled=false velocity_x=2\n" : "") +
        "entity root\n Transform3D x=1\nentity other\n Transform3D x=-2\n" + camera_light);
      CHECK(runtime.scenes.load("stationary.scene",runtime.error));
      const auto hero=runtime.world.find("hero"),root=runtime.world.find("root"),other=runtime.world.find("other");
      auto *parent=runtime.world.get<sdk::Parent3D>(hero);
      auto *motion=runtime.world.get<sdk::Motion3D>(hero);
      runtime.step(3);
      CHECK(runtime.hero().x==.5f);
      runtime.hero().x=1;
      runtime.world.get<sdk::Transform3D>(root)->x=2;
      parent->parent=other;
      runtime.step();
      sdk::Affine3D pose;
      CHECK(runtime.scene.world_transform(runtime.document_index(hero),pose));
      CHECK(near(pose.m[3],-1));
      // Stationary/disabled motion must not disable validation between updates.
      parent->parent=hero;
      runtime.time+=10;runtime.scene.update(runtime.time);
      CHECK(runtime.scene.stats().last_update_steps==0);
      parent->parent=root;
      runtime.hero().scale_x=0;
      runtime.time+=10;runtime.scene.update(runtime.time);
      CHECK(runtime.scene.stats().last_update_steps==0);
      // An invalid edit is never cached as trusted: it keeps failing until corrected.
      runtime.time+=10;runtime.scene.update(runtime.time);
      CHECK(runtime.scene.stats().last_update_steps==0);
      runtime.hero().scale_x=1;
      if(motion) {
        motion->velocity_x=std::numeric_limits<float>::quiet_NaN();
        runtime.time+=10;runtime.scene.update(runtime.time);
        CHECK(runtime.scene.stats().last_update_steps==0);
        CHECK(runtime.hero().x==1);
        motion->velocity_x=0;motion->enabled=true;
        runtime.time+=30;runtime.scene.update(runtime.time);
        CHECK(runtime.scene.stats().last_update_steps==3);
        CHECK(runtime.hero().x==1);
        motion->velocity_x=2;
      }
      runtime.time+=30;runtime.scene.update(runtime.time);
      CHECK(runtime.scene.stats().last_update_steps==3);
      CHECK(near(runtime.hero().x,with_motion?1.06f:1.f));
      CHECK(runtime.scene.world_transform(runtime.document_index(hero),pose));
      CHECK(near(pose.m[3],with_motion?3.06f:3.f));
      const auto before_rewind=runtime.hero();
      runtime.time-=20;runtime.scene.update(runtime.time);
      CHECK(runtime.scene.stats().last_update_steps==0);
      CHECK(runtime.hero().x==before_rewind.x);
      runtime.step();
      CHECK(near(runtime.hero().x,before_rewind.x+(with_motion?.02f:0.f)));
    }
  }
  void stationary_physics_updates_observe_live_targets_and_geometry() {
    Runtime runtime;
    runtime.project.put("stationary-physics.scene","scene 1 StationaryPhysics\nentity hero\n Transform3D\n"
      " Parent3D parent=@root\n RigidBody3D mode=2\n Collider3D size_x=1\n Velocity3D\n"
      "entity root\n Transform3D\n"+camera_light);
    CHECK(runtime.scenes.load("stationary-physics.scene",runtime.error));
    const auto hero=runtime.world.find("hero");
    auto *root=runtime.world.get<sdk::Transform3D>(runtime.world.find("root"));
    auto *collider=runtime.world.get<sdk::Collider3D>(hero);
    runtime.step(3);
    runtime.hero().x=1;root->x=2;
    runtime.step();
    CHECK(near(body_state(runtime,hero).pose.position.x,3));
    published_body_matches_simulation(runtime,hero);
    collider->size_x=2;
    runtime.hero().x=2;
    runtime.time+=10;runtime.scene.update(runtime.time);
    CHECK(runtime.scene.stats().last_update_steps==0);
    CHECK(runtime.scene.stats().refresh_required);
    CHECK(near(body_state(runtime,hero).pose.position.x,3));
    collider->size_x=1;root->scale_x=2;
    runtime.time+=10;runtime.scene.update(runtime.time);
    CHECK(runtime.scene.stats().last_update_steps==0);
    CHECK(near(body_state(runtime,hero).pose.position.x,3));
    root->scale_x=1;
    runtime.step();
    CHECK(near(body_state(runtime,hero).pose.position.x,4));
    published_body_matches_simulation(runtime,hero);
  }
  void update_owns_motion_pause_step_and_bounded_debt() {
    Runtime runtime;
    runtime.open();
    Frame frame;
    for(int i = 0; i < 5; ++i) frame.capture(runtime.scene);
    CHECK(runtime.hero().x == 0);
    // Paused repeated timestamp.
    runtime.scene.update(1000);
    CHECK(runtime.hero().x == 0);
    // First Step is exactly ten milliseconds.
    runtime.scene.update(1010);
    CHECK(std::fabs(runtime.hero().x - .01f) < .000001f);
    CHECK(std::fabs(runtime.hero().rotation_y - std::sin(.9 * 3.141592653589793 / 360)) < .000001);
    const auto pose = runtime.hero();
    for(int i = 0; i < 5; ++i) frame.capture(runtime.scene);
    CHECK(runtime.hero().x == pose.x);
    CHECK(runtime.hero().rotation_y == pose.rotation_y);
    runtime.scene.update(1010);
    CHECK(runtime.hero().x == pose.x);
    runtime.scene.update(1015);
    CHECK(runtime.hero().x == pose.x);
    runtime.scene.update(1020);
    CHECK(std::fabs(runtime.hero().x - .02f) < .000001f);
    runtime.scene.update(2020);
    CHECK(runtime.scene.stats().last_update_steps == 25);
    CHECK(runtime.scene.stats().dropped_simulation_ms == 750);
    CHECK(std::fabs(runtime.hero().x - .27f) < .00001f);
    // Resume/load seeds simulation, never wall pause debt.
    runtime.scene.reset_clock(8000);
    runtime.scene.update(8010);
    CHECK(runtime.scene.stats().last_update_steps == 1);
    CHECK(std::fabs(runtime.hero().x - .28f) < .00001f);
    const auto &transform = runtime.hero();
    const double norm = double(transform.rotation_x) * transform.rotation_x + double(transform.rotation_y) * transform.rotation_y +
                        double(transform.rotation_z) * transform.rotation_z + double(transform.rotation_w) * transform.rotation_w;
    CHECK(std::fabs(norm - 1) < .000001);
  }
  void sprite_art(TemporaryProject &project) {
    const unsigned char png[]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,4,0,0,0,2,8,6,0,0,0,127,168,125,99,0,0,0,26,73,68,65,84,120,156,99,248,207,192,240,159,1,4,254,67,104,70,16,19,196,2,49,64,66,0,136,178,6,252,71,66,67,59,0,0,0,0,73,69,78,68,174,66,96,130};
    project.put("assets/actor.png",std::string(reinterpret_cast<const char *>(png),sizeof(png)));
    project.put("assets/actor.sprite.json", "{\"image\":\"assets/actor.png\",\"frame_width\":2,\"frame_height\":2,\"clips\":{"
      "\"idle\":{\"loop\":true,\"frames\":[{\"cell\":0,\"duration_ms\":20},{\"cell\":1,\"duration_ms\":20}]},"
      "\"still\":{\"loop\":false,\"frames\":[{\"cell\":1,\"duration_ms\":20}]}}}");
  }
  void sprite_animation_uses_simulation_clock_and_rejects_unknown_clips() {
    Runtime runtime;sprite_art(runtime.project);
    runtime.project.put("sprite.scene","scene 1 Sprite\nentity hero\n Transform3D\n"
      " Sprite3D asset=assets/actor clip=idle width=2 height=2 pivot_y=0.5 billboard=0\n"+camera_light);
    CHECK(runtime.scenes.load("sprite.scene",runtime.error));Frame frame;
    const auto red=frame.capture(runtime.scene);CHECK(channels(red).red>channels(red).green);
    for(unsigned i=0;i<5;++i) CHECK(frame.capture(runtime.scene)==red);
    runtime.step(2);const auto green=frame.capture(runtime.scene);CHECK(channels(green).green>channels(green).red);
    runtime.scene.reset_clock(9000);runtime.time=9000;runtime.scene.update(9000);CHECK(frame.capture(runtime.scene)==green);
    runtime.step(2);CHECK(frame.capture(runtime.scene)==red);
    auto *sprite=runtime.world.get<sdk::Sprite3D>(runtime.world.find("hero"));CHECK(sprite);
    std::strcpy(sprite->clip,"still");CHECK(frame.capture(runtime.scene)==green);runtime.step(20);CHECK(frame.capture(runtime.scene)==green);
    std::strcpy(sprite->clip,"missing");sdk::Error3D error;CHECK(!runtime.scene.render(frame.surface,error));CHECK(error==sdk::Error3D::InvalidTexture);
    std::strcpy(sprite->clip,"idle");CHECK(frame.capture(runtime.scene)==red);
    char snapshot[16384];const auto size=runtime.scenes.save(snapshot,sizeof(snapshot));CHECK(size>0);
    CHECK(runtime.scenes.restore({snapshot,size_t(size)},runtime.error));CHECK(frame.capture(runtime.scene)==red);
    const auto hero=runtime.world.find("hero");const auto stable=frame.capture(runtime.scene);
    std::filesystem::remove(runtime.project.root/"assets/actor.png");CHECK(frame.capture(runtime.scene)==stable);
    auto fresh=std::make_shared<sdk::ProjectAssets>(runtime.project.root);sdk::SceneDocument document({16,160,768,4});
    CHECK(sdk::read_scene(document,"scene 1 Broken\nentity hero\n Transform3D\n Sprite3D asset=assets/actor\n"+camera_light,"broken.scene",{},runtime.error));
    CHECK(!runtime.scene.prepare(document,fresh,runtime.error));runtime.scene.finish(false);
    CHECK(runtime.world.alive(hero));CHECK(frame.capture(runtime.scene)==stable);
  }
  void world_ui_ray_mapping_respects_cutout_black_flip_and_occlusion() {
    Runtime runtime;sprite_art(runtime.project);
    runtime.project.put("assets/panel.ui.json","{\"width\":16,\"height\":16,\"initial_focus\":\"go\",\"widgets\":["
      "{\"id\":\"go\",\"kind\":\"button\",\"x\":0,\"y\":0,\"w\":16,\"h\":16,\"text\":\"\"}]}");
    runtime.project.put("ui.scene","scene 1 WorldUi\nentity panel\n Transform3D z=-1\n"
      " Ui3D asset=assets/panel.ui.json width=2 height=2 billboard=0\nentity portal\n Transform3D\n"
      " Sprite3D asset=assets/actor clip=idle width=2 height=2 pivot_y=0.5 billboard=0\n"
      "entity blocker\n Transform3D x=3 y=0.333333 z=1 scale_x=0.3 scale_y=0.3 scale_z=0.3\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"+camera_light);
    CHECK(runtime.scenes.load("ui.scene",runtime.error));Frame frame;frame.capture(runtime.scene);
    sdk::Camera3DValue camera;camera.position={0,0,5};camera.target={0,0,0};camera.far_plane=20;
    const auto width=sdk::Renderer3D::render_width(),height=sdk::Renderer3D::render_height();
    const float focal=height/(2*std::tan(3.14159265358979323846f/6));
    const float right=width*.5f+.5f*focal/6,top=height*.5f-.5f*focal/6;
    const float left=width*.5f-.5f*focal/6,bottom=height*.5f+.5f*focal/6;
    sdk::ScenePick3D hit;sdk::Error3D error;
    CHECK(runtime.scene.pick(camera,right,top,width,height,hit,error));CHECK(hit.ui);
    const auto press=runtime.scene.pointer(camera,right,top,width,height,true,error);CHECK(press.id.empty());
    sdk::SceneDocument replacement({16,160,768,4});
    CHECK(sdk::read_scene(replacement,"scene 1 Replacement\nentity other\n Transform3D x=4\n Ui3D asset=assets/panel.ui.json\n"+camera_light,"replacement.scene",{},runtime.error));
    // Picking must stay with the published World.
    CHECK(runtime.scene.prepare(replacement,runtime.assets,runtime.error));
    const auto release=runtime.scene.pointer(camera,right,top,width,height,false,error);CHECK(release.id=="go");
    CHECK(runtime.scene.pointer(camera,right,top,width,height,false,error).id.empty());
    runtime.scene.finish(false);
    // Opaque black is not a transparent key.
    CHECK(runtime.scene.pick(camera,left,bottom,width,height,hit,error));CHECK(!hit.ui);
    CHECK(runtime.scene.pointer(camera,left,bottom,width,height,true,error).id.empty());
    CHECK(runtime.scene.pointer(camera,left,bottom,width,height,false,error).id.empty());
    runtime.scene.pointer(camera,right,top,width,height,true,error);
    // Release behind portal cancels.
    CHECK(runtime.scene.pointer(camera,left,bottom,width,height,false,error).id.empty());
    auto *blocker=runtime.world.get<sdk::Transform3D>(runtime.world.find("blocker"));blocker->x=.333333f;
    CHECK(runtime.scene.pick(camera,right,top,width,height,hit,error));CHECK(!hit.ui);
    CHECK(runtime.scene.pointer(camera,right,top,width,height,true,error).id.empty());
    CHECK(runtime.scene.pointer(camera,right,top,width,height,false,error).id.empty());blocker->x=3;
    auto *portal=runtime.world.get<sdk::Sprite3D>(runtime.world.find("portal"));portal->flip_x=true;
    CHECK(runtime.scene.pick(camera,right,top,width,height,hit,error));CHECK(!hit.ui);
    CHECK(runtime.scene.pick(camera,left,top,width,height,hit,error));CHECK(hit.ui);
    runtime.scene.pointer(camera,left,top,width,height,true,error);
    CHECK(runtime.scene.pointer(camera,left,top,width,height,false,error).id=="go");
    CHECK(runtime.scene.pick(camera,right,top,width,height,hit,error));CHECK(!hit.ui);
    const auto original_u=hit.u,original_v=hit.v;
    portal->clip_bottom=.5f;
    CHECK(runtime.scene.pick(camera,right,top,width,height,hit,error));CHECK(!hit.ui);
    CHECK(near(hit.u,original_u)&&near(hit.v,original_v));
    CHECK(runtime.scene.pick(camera,right,bottom,width,height,hit,error));CHECK(hit.ui);
    portal->clip_bottom=1;
    CHECK(runtime.scene.pick(camera,right,top,width,height,hit,error));CHECK(hit.ui);
    portal->clip_bottom=0;
    auto *panel=runtime.world.get<sdk::Ui3D>(runtime.world.find("panel"));panel->interactive=false;
    runtime.scene.pointer(camera,left,top,width,height,true,error);
    CHECK(runtime.scene.pointer(camera,left,top,width,height,false,error).id.empty());
  }
  // Travel to a cached scene reuses its validated assets; anything else revalidates.
  void retained_snapshot_reuses_validated_assets_only_in_the_same_generation() {
    Runtime runtime;
    runtime.open();
    const auto retained = runtime.scene.retained_resources();
    CHECK(retained);
    std::filesystem::rename(runtime.project.root / "assets/quad.mesh.json", runtime.project.root / "assets/moved.mesh.json");
    sdk::SceneDocument document({16, 160, 768, 4});
    CHECK(sdk::read_scene(document, authored(), "good.scene", {}, runtime.error));

    sdk::Scene3D same(runtime.scene.session());
    CHECK(same.prepare(document, runtime.assets, runtime.error, true, nullptr, retained));
    same.finish(true);
    Frame frame;
    // The snapshot's mesh still draws.
    CHECK(channels(frame.capture(same)).red > 0);

    sdk::Scene3D unshared(runtime.scene.session());
    // No snapshot: the moved file is refused.
    CHECK(!unshared.prepare(document, runtime.assets, runtime.error));
    unshared.finish(false);
    CHECK(std::strstr(runtime.error.message, "quad.mesh.json") || std::strstr(runtime.error.file, "quad.mesh.json"));

    sdk::Scene3D reloaded(runtime.scene.session());
    auto fresh = std::make_shared<sdk::ProjectAssets>(runtime.project.root);
    // Another generation: revalidated.
    CHECK(!reloaded.prepare(document, fresh, runtime.error, true, nullptr, retained));
    reloaded.finish(false);
  }

  void billboard_bounds_keep_component_identity() {
    Runtime runtime;sprite_art(runtime.project);
    runtime.project.put("assets/panel.ui.json","{\"width\":16,\"height\":16,\"widgets\":[]}");
    runtime.project.put("combined.scene","scene 1 Combined\nentity hero\n Transform3D\n"
      " Sprite3D asset=assets/actor visible=false width=1 height=1 pivot_y=0.5 billboard=0\n"
      " Ui3D asset=assets/panel.ui.json width=4 height=2 billboard=0\n"+camera_light);
    CHECK(runtime.scenes.load("combined.scene",runtime.error));
    sdk::Camera3DValue camera;camera.position={0,0,5};camera.target={0,0,0};sdk::Vec3D sprite[4],panel[4];
    const auto index=runtime.document_index(runtime.world.find("hero"));
    CHECK(runtime.scene.billboard_corners(index,sdk::SceneBillboardKind3D::Sprite,camera,sprite));
    CHECK(runtime.scene.billboard_corners(index,sdk::SceneBillboardKind3D::Ui,camera,panel));
    CHECK(near(sprite[1].x-sprite[0].x,1));CHECK(near(panel[1].x-panel[0].x,4));
    CHECK(near(panel[3].y-panel[0].y,2));
    const auto original_top=sprite[3];
    auto *component=runtime.world.get<sdk::Sprite3D>(runtime.world.find("hero"));CHECK(component);
    component->clip_bottom=.5f;
    CHECK(runtime.scene.billboard_corners(index,sdk::SceneBillboardKind3D::Sprite,camera,sprite));
    CHECK(near(sprite[0].y,0));CHECK(near(sprite[3].y,original_top.y));
    CHECK(runtime.scene.billboard_corners(index,sdk::SceneBillboardKind3D::Ui,camera,panel));
    CHECK(near(panel[3].y-panel[0].y,2));
    char snapshot[16384];const auto size=runtime.scenes.save(snapshot,sizeof(snapshot));CHECK(size>0);
    const bool restored=runtime.scenes.restore({snapshot,size_t(size)},runtime.error);
    if(!restored) std::fprintf(stderr,"cropped sprite restore: %s:%u: %s\n",runtime.error.file,runtime.error.line,runtime.error.message);
    CHECK(restored);
    component=runtime.world.get<sdk::Sprite3D>(runtime.world.find("hero"));CHECK(component);
    CHECK(near(component->clip_bottom,.5f));
    component->clip_bottom=1;
    CHECK(runtime.scene.billboard_corners(index,sdk::SceneBillboardKind3D::Sprite,camera,sprite));
    CHECK(sprite[0].x==sprite[3].x&&sprite[0].y==sprite[3].y&&sprite[0].z==sprite[3].z);
    for(float invalid:{-.01f,1.01f,std::numeric_limits<float>::infinity(),
                       -std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
      component->clip_bottom=invalid;CHECK(sdk::validate_sprite3d(*component));
    }
    component->clip_bottom=0;CHECK(!sdk::validate_sprite3d(*component));
  }
  void scene_directional_shadows_reflect_parented_runtime_changes_and_restore() {
    Runtime runtime;
    runtime.project.put("assets/shadow.mesh.json",
      "{\"version\":1,\"vertices\":[[-0.5,1,-0.5,0,1,0,0,0],[0.5,1,-0.5,0,1,0,1,0],"
      "[0.5,1,0.5,0,1,0,1,1],[-0.5,1,0.5,0,1,0,0,1]],\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
    const std::string source=
      "scene 1 Shadows\nentity hero\n Transform3D rotation_y=.3826834324 rotation_w=.9238795325\n"
      " Parent3D parent=@root\n MeshRenderer3D mesh=assets/shadow.mesh.json material=assets/red.material.json cast_shadows=true\n"
      "entity root\n Transform3D scale_x=2\n"
      "entity floor\n Transform3D y=-1 scale_x=40 scale_z=40\n"
      " MeshRenderer3D mesh=assets/shadow.mesh.json material=assets/green.material.json\n"
      "entity camera\n Transform3D y=8 rotation_x=-.7071067812 rotation_w=.7071067812\n Camera3D far_plane=40\n"
      "entity sun\n Transform3D rotation_x=-.3826834324 rotation_w=.9238795325\n Parent3D parent=@light_root\n"
      " Light3D cast_shadows=true shadow_plane_y=0 shadow_opacity=.6\n"
      "entity light_root\n Transform3D\n";
    runtime.project.put("shadow.scene",source);CHECK(runtime.scenes.load("shadow.scene",runtime.error));
    auto *mesh=runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("hero"));
    auto *light=runtime.world.get<sdk::Light3D>(runtime.world.find("sun"));
    CHECK(mesh->cast_shadows && light->cast_shadows && light->shadow_opacity==.6f);
    CHECK(!runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("floor"))->cast_shadows);
    Frame frame;const auto shadowed=frame.capture(runtime.scene);
    const auto resources=runtime.scene.stats().session;
    const auto asset_counts=runtime.assets->stats();
    mesh->cast_shadows=false;const auto baseline=frame.capture(runtime.scene);CHECK(baseline!=shadowed);
    mesh->cast_shadows=true;CHECK(frame.capture(runtime.scene)==shadowed);
    light->cast_shadows=false;CHECK(frame.capture(runtime.scene)==baseline);light->cast_shadows=true;
    light->enabled=false;const auto unlit=frame.capture(runtime.scene);
    light->cast_shadows=false;CHECK(frame.capture(runtime.scene)==unlit);light->enabled=true;light->cast_shadows=true;
    light->intensity=0;const auto zero=frame.capture(runtime.scene);
    light->cast_shadows=false;CHECK(frame.capture(runtime.scene)==zero);light->intensity=1;light->cast_shadows=true;
    auto *light_root=runtime.world.get<sdk::Transform3D>(runtime.world.find("light_root"));
    light_root->rotation_y=.7071067812f;light_root->rotation_w=.7071067812f;
    const auto rotated=frame.capture(runtime.scene);CHECK(rotated!=shadowed);
    light->cast_shadows=false;CHECK(frame.capture(runtime.scene)!=rotated);light->cast_shadows=true;
    runtime.hero().x=.5f;CHECK(frame.capture(runtime.scene)!=rotated);
    same_resources(resources,runtime.scene.stats().session);
    CHECK(runtime.assets->stats().read_count==asset_counts.read_count);
    CHECK(runtime.assets->stats().decode_count==asset_counts.decode_count);
    char snapshot[8192];const int length=runtime.scenes.save(snapshot,sizeof(snapshot));CHECK(length>0);
    CHECK(std::strstr(snapshot,"cast_shadows=true") && std::strstr(snapshot,"shadow_opacity="));
    const auto saved=frame.capture(runtime.scene);mesh->cast_shadows=false;light->shadow_opacity=.1f;
    CHECK(runtime.scenes.restore({snapshot,size_t(length)},runtime.error));CHECK(frame.capture(runtime.scene)==saved);
    light=runtime.world.get<sdk::Light3D>(runtime.world.find("sun"));
    light->kind=sdk::LightKind3D::Point;sdk::Error3D failure;
    CHECK(!runtime.scene.render(frame.surface,failure));CHECK(failure==sdk::Error3D::InvalidLight);
    CHECK(std::equal(saved.begin(),saved.end(),frame.storage.begin()+Frame::guards));light->kind=sdk::LightKind3D::Directional;
    CHECK(frame.capture(runtime.scene)==saved);
    auto bad=source;const auto location=bad.find("Light3D cast_shadows=true");
    bad.insert(location+std::strlen("Light3D")," kind=1");runtime.project.put("bad_shadow.scene",bad);
    CHECK(!runtime.scenes.load("bad_shadow.scene",runtime.error));
    CHECK(std::strstr(runtime.error.message,"point-light shadows are unsupported"));
    CHECK(frame.capture(runtime.scene)==saved);
  }
  void saved_mesh_options_reach_rendering_preview_and_picking() {
    Runtime runtime;
    const unsigned char png[]={0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0,0,0,0x0d,0x49,0x48,0x44,0x52,0,0,0,2,0,0,0,2,8,6,0,0,0,0x72,0xb6,0x0d,0x24,0,0,0,0x13,0x49,0x44,0x41,0x54,0x78,0x9c,0x63,0xf8,0xcf,0xc0,0xf0,0x1f,0x0c,0x19,0x18,0xfe,0x83,1,0,0x49,0xc8,9,0xf7,0x14,0x63,0x32,0x9d,0,0,0,0,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82};
    runtime.project.put("assets/checker.png",std::string(reinterpret_cast<const char *>(png),sizeof(png)));
    runtime.project.put("assets/checker.material.json","{\"version\":1,\"texture\":\"assets/checker.png\"}");
    const std::string authored_options="scene 1 Options\nentity hero\n Transform3D rotation_y=.3826834324 rotation_w=.9238795325 scale_x=2 scale_y=2\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/checker.material.json lighting=0 texture_mapping=1 double_sided=false\n"
      "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n";
    runtime.project.put("options.scene",authored_options);
    CHECK(runtime.scenes.load("options.scene",runtime.error));
    Frame frame;
    const auto affine=frame.capture(runtime.scene);
    CHECK(channels(affine).red>0);
    auto *mesh=runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("hero"));
    CHECK(mesh);
    CHECK(mesh->filter==sdk::TextureFilter3D::Nearest);
    const auto resources=runtime.scene.stats().session;
    const auto asset_counts=runtime.assets->stats();
    mesh->filter=sdk::TextureFilter3D::PixelArt;
    const auto filtered_affine=frame.capture(runtime.scene);
    CHECK(filtered_affine!=affine);
    mesh->filter=sdk::TextureFilter3D::Nearest;
    CHECK(frame.capture(runtime.scene)==affine);
    mesh->texture_mapping=sdk::TextureMapping3D::Perspective;
    const auto perspective=frame.capture(runtime.scene);
    CHECK(perspective!=affine);
    mesh->lighting=sdk::LightingMode3D::Gouraud;
    CHECK(channels(frame.capture(runtime.scene)).red<channels(perspective).red);
    mesh->lighting=sdk::LightingMode3D::Unlit;
    mesh->filter=sdk::TextureFilter3D::PixelArt;
    const auto filtered_perspective=frame.capture(runtime.scene);
    CHECK(filtered_perspective!=perspective);
    same_resources(resources,runtime.scene.stats().session);
    CHECK(runtime.assets->stats().read_count==asset_counts.read_count);
    CHECK(runtime.assets->stats().decode_count==asset_counts.decode_count);
    sdk::Camera3DValue back;back.position={0,0,-5};back.target={0,0,0};back.far_plane=20;
    CHECK(channels(frame.capture(runtime.scene,&back)).red==0);
    sdk::ScenePick3D hit;sdk::Error3D error;
    const auto width=sdk::Renderer3D::render_width(),height=sdk::Renderer3D::render_height();
    CHECK(!runtime.scene.pick(back,width*.5f,height*.5f,width,height,hit,error));
    mesh->double_sided=true;
    CHECK(channels(frame.capture(runtime.scene,&back)).red>0);
    CHECK(runtime.scene.pick(back,width*.5f,height*.5f,width,height,hit,error));
    char snapshot[16384];
    const auto saved=runtime.scenes.save(snapshot,sizeof(snapshot));CHECK(saved>0);
    mesh->lighting=sdk::LightingMode3D::Flat;mesh->double_sided=false;mesh->filter=sdk::TextureFilter3D::Nearest;
    CHECK(runtime.scenes.restore({snapshot,size_t(saved)},runtime.error));
    mesh=runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("hero"));
    CHECK(mesh->lighting==sdk::LightingMode3D::Unlit && mesh->texture_mapping==sdk::TextureMapping3D::Perspective && mesh->double_sided);
    CHECK(mesh->filter==sdk::TextureFilter3D::PixelArt);
    CHECK(frame.capture(runtime.scene)==filtered_perspective);
    mesh->filter=sdk::TextureFilter3D(2);
    CHECK(!runtime.scene.render(frame.surface,error) && error==sdk::Error3D::InvalidRenderOptions);
    CHECK(std::equal(filtered_perspective.begin(),filtered_perspective.end(),frame.storage.begin()+Frame::guards));
    mesh->filter=sdk::TextureFilter3D::PixelArt;
    mesh->visible=false;mesh->lighting=sdk::LightingMode3D(3);
    CHECK(!runtime.scene.render(frame.surface,error) && error==sdk::Error3D::InvalidRenderOptions);
    mesh->lighting=sdk::LightingMode3D::Unlit;mesh->visible=true;
    sdk::SceneDocument preview_document({16,160,768,4});
    CHECK(sdk::read_scene(preview_document,authored_options,"options.scene",{},runtime.error));
    sdk::Scene3D preview(runtime.scene.session());
    CHECK(preview.prepare(preview_document,runtime.assets,runtime.error));preview.finish(true);
    CHECK(frame.capture(preview)==affine);
    const auto hero=runtime.world.find("hero");
    runtime.project.put("invalid-options.scene","scene 1 Invalid\nentity hero\n Transform3D\n MeshRenderer3D filter=2 visible=false\n"+camera_light);
    CHECK(!runtime.scenes.load("invalid-options.scene",runtime.error));
    CHECK(runtime.world.alive(hero));
    CHECK(frame.capture(runtime.scene)==filtered_perspective);
  }

  std::string solid_png(unsigned size, unsigned char r, unsigned char g, unsigned char b) {
    return test_support::rgba_png(size, size, [=](unsigned, unsigned) { return std::array<unsigned char, 4>{r, g, b, 255}; });
  }
  // RGB565 channels of the pixel at the centre of the last render: red 0-31, green 0-63, blue 0-31.
  struct Rgb565 { unsigned r = 0, g = 0, b = 0; };
  Rgb565 centre(const Frame &frame) {
    const auto pixel = frame.storage[Frame::guards + frame.pixels / 2 + sdk::Renderer3D::render_width() / 2];
    return {unsigned(pixel & 31u), unsigned((pixel >> 5) & 63u), unsigned(pixel >> 11)};
  }
  bool same(Rgb565 a, Rgb565 b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

  void reflections_come_from_components_and_materials_and_switch_live() {
    // Room for the old scene's pictures next to the new one's.
    auto roomy = config();
    roomy.renderer.resource_budget_bytes = 256 * 1024;
    Runtime runtime(roomy);
    auto &project = runtime.project;
    project.put("assets/room.png", solid_png(4, 0, 0, 255));
    project.put("assets/hall.png", solid_png(4, 0, 255, 0));
    project.put("assets/steel.material.json", "{\"version\":1,\"color\":[255,0,0],\"reflection\":\"Picture\",\"reflection_picture\":\"assets/room.png\","
      "\"reflection_strength\":0.5,\"reflection_tint\":[255,255,255]}");
    project.put("assets/paint.material.json", "{\"version\":1,\"color\":[255,0,0]}");
    const std::string hero = "scene 1 Shiny\nentity hero\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json lighting=0 material=assets/";
    Frame frame;
    sdk::Error3D error;
    const auto draw = [&] {
      CHECK(runtime.scene.render(frame.surface, error));
      return centre(frame);
    };
    const auto load = [&](const std::string &text) {
      project.put("shiny.scene", text);
      CHECK(runtime.scenes.load("shiny.scene", runtime.error));
      return runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("hero"));
    };
    // The same look from a material and from the component gives the same pixels, and the component's
    // strength and tint apply to a material's look.
    auto *mesh = load(hero + "steel.material.json\n" + camera_light);
    const auto half = draw();
    CHECK(half.r >= 14 && half.r <= 16 && half.g <= 1 && half.b >= 14 && half.b <= 16);
    const auto allocations = test_support::allocations;
    mesh->reflection_strength = 0;
    const auto paint = draw();
    CHECK(paint.r == 31 && paint.g == 0 && paint.b == 0);
    mesh->reflection_strength = 1;
    mesh->reflection_b = 0;
    CHECK(draw().b == 0);
    mesh->reflection = sdk::ReflectionLook3D::None;
    CHECK(same(draw(), paint));
    CHECK(test_support::allocations == allocations);

    mesh = load(hero + "paint.material.json reflection=7 reflection_picture=assets/room.png reflection_strength=.5\n"
      "prefab spare\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json reflection=3\n" + camera_light);
    CHECK(same(draw(), half));
    // A prefab's look is loaded with the scene; any other one needs a preload.
    mesh->reflection = sdk::ReflectionLook3D::Gold;
    mesh->reflection_strength = 1;
    runtime.step();
    const auto gold = draw();
    CHECK(gold.r > gold.b);
    sdk::ScenePacket3D packet;
    packet.instances.reserve(8); packet.billboards.reserve(8); packet.overlays.reserve(8);
    CHECK(runtime.scene.record(packet, error) && runtime.scene.execute(packet, frame.surface, nullptr, error));
    CHECK(same(centre(frame), gold));
    mesh->reflection = sdk::ReflectionLook3D::Picture;
    std::strcpy(mesh->reflection_picture, "assets/hall.png");
    CHECK(!runtime.scene.render(frame.surface, error) && error == sdk::Error3D::InvalidTexture);
    CHECK(std::strstr(runtime.scene.last_error().message, "preload_reflection"));
    CHECK(runtime.scene.preload_reflection(sdk::ReflectionLook3D::Picture, "assets/hall.png", runtime.error));
    const auto hall = draw();
    CHECK(hall.r == 0 && hall.g == 63 && hall.b == 0);
    CHECK(!runtime.scene.preload_reflection(sdk::ReflectionLook3D::Picture, "assets/missing.png", runtime.error));
    mesh->reflection_strength = 2;
    CHECK(!runtime.scene.render(frame.surface, error) && error == sdk::Error3D::InvalidRenderOptions);

    // Sky follows the scene's Sky3D through the day, and shows a plain day without one.
    const std::string mirror = hero + "paint.material.json reflection=6\n" + camera_light;
    mesh = load(mirror);
    const auto day = draw();
    mesh = load(mirror + "entity sky\n Sky3D time=12\n");
    const auto noon = draw();
    CHECK(day.b > day.r && noon.b > noon.r);
    auto *sky = runtime.world.get<sdk::Sky3D>(runtime.world.find("sky"));
    sky->time = 0;
    const auto sky_allocations = test_support::allocations;
    runtime.step();
    const auto night = draw();
    CHECK(test_support::allocations == sky_allocations);
    CHECK(night.r + night.g + night.b < (noon.r + noon.g + noon.b) / 2);

    // A Picture look without its picture, and a material with an unknown look, are load errors.
    project.put("shiny.scene", hero + "paint.material.json reflection=7\n" + camera_light);
    CHECK(!runtime.scenes.load("shiny.scene", runtime.error) && std::strstr(runtime.error.message, "reflection_picture"));
    project.put("assets/odd.material.json", "{\"version\":1,\"reflection\":\"Silver\"}");
    project.put("shiny.scene", hero + "odd.material.json\n" + camera_light);
    CHECK(!runtime.scenes.load("shiny.scene", runtime.error) && std::strstr(runtime.error.message, "DarkSteel"));
  }

  void mesh_tint_texture_and_vertex_colours_switch_live_without_allocating() {
    Runtime runtime;
    auto &project = runtime.project;
    project.put("assets/white.png", solid_png(2, 255, 255, 255));
    project.put("assets/green.png", solid_png(2, 0, 255, 0));
    project.put("assets/blue.png", solid_png(2, 0, 0, 255));
    project.put("assets/paint.material.json", "{\"version\":1,\"texture\":\"assets/white.png\"}");
    project.put("assets/colored.mesh.json",
      "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],"
      "\"colors\":[[255,128,255],[255,128,255],[255,128,255],[255,128,255]],\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
    // The prefab is never placed; naming green.png in it loads the texture with the scene.
    project.put("materials.scene", "scene 1 Materials\nentity hero\n Transform3D\n"
      " MeshRenderer3D mesh=assets/colored.mesh.json material=assets/paint.material.json lighting=0\n"
      "prefab swatch\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json texture=assets/green.png\n" + camera_light);
    CHECK(runtime.scenes.load("materials.scene", runtime.error));
    Frame frame;
    sdk::Error3D error;
    const auto draw = [&] {
      CHECK(runtime.scene.render(frame.surface, error));
      CHECK(error == sdk::Error3D::None);
      return centre(frame);
    };
    // Unlit pixels are texel x material colour x vertex colour, so each switch shows exactly.
    const auto both = draw();
    CHECK(both.r == 31 && both.g >= 30 && both.g <= 34 && both.b == 31);
    auto *mesh = runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("hero"));
    const auto resources = runtime.scene.stats().session;
    const auto reads = runtime.assets->stats().read_count;

    // Every switch reaches the next frame, through update or straight to render, without allocating.
    const auto allocations = test_support::allocations;
    mesh->vertex_colors = false;
    runtime.step();
    const auto white = draw();
    CHECK(white.r == 31 && white.g == 63 && white.b == 31);
    std::strcpy(mesh->texture, "assets/green.png");
    const auto green = draw();
    CHECK(green.r == 0 && green.g == 63 && green.b == 0);
    mesh->vertex_colors = true;
    const auto green_coloured = draw();
    CHECK(green_coloured.r == 0 && green_coloured.g == both.g && green_coloured.b == 0);
    mesh->textured = false;
    CHECK(same(draw(), both));
    mesh->r = 0;
    runtime.step();
    const auto tinted = draw();
    CHECK(tinted.r == 0 && tinted.g == both.g && tinted.b == 31);
    CHECK(test_support::allocations == allocations);

    // record()/execute() apply the same switches without allocating, the first execute included:
    // a render thread runs it.
    sdk::ScenePacket3D packet;
    packet.instances.reserve(8); packet.billboards.reserve(8); packet.overlays.reserve(8);
    const auto recorded_allocations = test_support::allocations;
    CHECK(runtime.scene.record(packet, error) && runtime.scene.execute(packet, frame.surface, nullptr, error));
    CHECK(same(centre(frame), tinted));
    mesh->r = 255; mesh->textured = true; mesh->vertex_colors = false;
    CHECK(runtime.scene.record(packet, error) && runtime.scene.execute(packet, frame.surface, nullptr, error));
    CHECK(test_support::allocations == recorded_allocations);
    CHECK(same(centre(frame), green));

    // Switching to a texture the scene never loaded is an error, not a load.
    std::strcpy(mesh->texture, "assets/blue.png");
    CHECK(!runtime.scene.render(frame.surface, error) && error == sdk::Error3D::InvalidTexture);
    CHECK(std::strstr(runtime.scene.last_error().message, "not loaded"));
    CHECK(runtime.assets->stats().read_count == reads);
    CHECK(runtime.scene.preload_texture("assets/blue.png", runtime.error));
    const auto blue = draw();
    CHECK(blue.r == 0 && blue.g == 0 && blue.b == 31);
    CHECK(!runtime.scene.preload_texture("assets/missing.png", runtime.error));

    // Pixel updates change a loaded texture in place, for every mesh showing it.
    std::strcpy(mesh->texture, "assets/green.png");
    CHECK(same(draw(), green));
    const std::array<uint16_t, 4> red{{31, 31, 31, 31}};
    const auto update_allocations = test_support::allocations;
    CHECK(runtime.scene.update_texture("assets/green.png", {red.data(), 2, 2}, error));
    CHECK(test_support::allocations == update_allocations);
    const auto updated = draw();
    CHECK(updated.r == 31 && updated.g == 0 && updated.b == 0);
    CHECK(!runtime.scene.update_texture("assets/green.png", {red.data(), 1, 1}, error) && error == sdk::Error3D::InvalidTexture);
    CHECK(!runtime.scene.update_texture("assets/unknown.png", {red.data(), 2, 2}, error) && error == sdk::Error3D::InvalidHandle);
    CHECK(runtime.scene.stats().session.textures == resources.textures + 1);

    // Saved fields restore the same frame; the snapshot names blue.png, so restore loads it.
    std::strcpy(mesh->texture, "assets/blue.png");
    mesh->g = 0;
    const auto saved = draw();
    char snapshot[8192];
    const int length = runtime.scenes.save(snapshot, sizeof(snapshot));
    CHECK(length > 0);
    CHECK(std::strstr(snapshot, "texture=assets/blue.png") && std::strstr(snapshot, "vertex_colors=false") && std::strstr(snapshot, "g=0"));
    mesh->vertex_colors = true; mesh->textured = false;
    CHECK(runtime.scenes.restore({snapshot, size_t(length)}, runtime.error));
    CHECK(same(draw(), saved));

    // A reload uploads the file's pixels again instead of the updated ones.
    CHECK(runtime.scenes.load("materials.scene", runtime.error));
    mesh = runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("hero"));
    mesh->vertex_colors = false;
    std::strcpy(mesh->texture, "assets/green.png");
    CHECK(same(draw(), green));
  }
  void ambient_level_scales_lit_brightness() {
    Runtime runtime;
    runtime.open();
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    auto *light = runtime.world.get<sdk::Light3D>(runtime.world.find("sun"));
    light->ambient = .1f;
    const auto dim = channels(frame.capture(runtime.scene)).red;
    light->ambient = 1.5f;
    const auto bright = channels(frame.capture(runtime.scene)).red;
    CHECK(dim < channels(baseline).red && channels(baseline).red < bright);
    light->ambient = sdk::default_ambient3d;
    CHECK(frame.capture(runtime.scene) == baseline);
    light->ambient = 3;
    sdk::Error3D error;
    CHECK(!runtime.scene.render(frame.surface, error) && error == sdk::Error3D::InvalidLight);
  }

  // Decoding, live editing and rejecting a zone graph must not disturb a frame this fixture
  // draws. It still does not, for a reason that has to be stated now the pass is live: the
  // camera stands at z=5, outside every room box, so the pass has no containing zone to seed
  // and falls back to the frustum's own answer - both rooms are in view, so everything is
  // submitted. A camera inside a room changes that, which is what
  // zone_pass_declines_a_sealed_room_and_restores_it() holds instead.
  void zone_graph_decodes_and_edits_live_without_changing_a_frame() {
    Runtime runtime;
    const std::string source=
      "scene 1 Zones\nentity camera\n Transform3D z=5\n Camera3D far_plane=40\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity room_a\n Transform3D x=-3\n Zone3D half_x=3 half_y=2 half_z=3\n"
      "entity room_b\n Transform3D x=3\n Zone3D half_x=3 half_y=2 half_z=3 always_visible=true\n"
      "entity door\n Transform3D x=0\n Portal3D zone_a=@room_a zone_b=@room_b width=1.5 height=2\n"
      "entity crate\n Transform3D x=3\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      " ZoneMember3D zone=@room_b\nentity wall\n Transform3D x=-3\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n";
    runtime.project.put("rooms.scene",source);
    if(!runtime.scenes.load("rooms.scene",runtime.error)) std::fprintf(stderr,"rooms load: %s:%u: %s\n",runtime.error.file,runtime.error.line,runtime.error.message);
    CHECK(runtime.scenes.load("rooms.scene",runtime.error));
    auto *zone=runtime.world.get<sdk::Zone3D>(runtime.world.find("room_a"));
    const auto *door=runtime.world.get<sdk::Portal3D>(runtime.world.find("door"));
    const auto *member=runtime.world.get<sdk::ZoneMember3D>(runtime.world.find("crate"));
    CHECK(zone && door && member);
    CHECK(zone->half_x==3 && zone->half_y==2 && zone->half_z==3 && !zone->always_visible);
    CHECK(runtime.world.get<sdk::Zone3D>(runtime.world.find("room_b"))->always_visible);
    CHECK(door->open && door->width==1.5f && door->height==2);
    const auto room_a=runtime.world.find("room_a"),room_b=runtime.world.find("room_b");
    CHECK(door->zone_a.index()==room_a.index() && door->zone_a.generation()==room_a.generation());
    CHECK(door->zone_b.index()==room_b.index() && door->zone_b.generation()==room_b.generation());
    CHECK(member->zone.index()==room_b.index() && member->zone.generation()==room_b.generation());

    // Authored values survive a save/restore round trip, including both entity handles.
    char snapshot[8192];const int length=runtime.scenes.save(snapshot,sizeof(snapshot));CHECK(length>0);
    // A saved scene writes entity handles as @e<slot>, the format every other 3D link uses.
    CHECK(std::strstr(snapshot,"Zone3D") && std::strstr(snapshot,"Portal3D zone_a=@e"));
    CHECK(std::strstr(snapshot,"Portal3D zone_a=@e") && std::strstr(snapshot,"zone_b=@e"));
    CHECK(std::strstr(snapshot,"ZoneMember3D zone=@e"));
    CHECK(runtime.scenes.restore({snapshot,size_t(length)},runtime.error));
    // Restore rebuilds the entity table, so both ends are re-resolved before comparing:
    // a portal that still pointed at the pre-restore handle would be a dangling link.
    door=runtime.world.get<sdk::Portal3D>(runtime.world.find("door"));
    const auto restored_a=runtime.world.find("room_a"),restored_b=runtime.world.find("room_b");
    CHECK(door->zone_a.index()==restored_a.index() && door->zone_a.generation()==restored_a.generation());
    CHECK(door->zone_b.index()==restored_b.index() && door->zone_b.generation()==restored_b.generation());
    CHECK(runtime.world.get<sdk::ZoneMember3D>(runtime.world.find("crate"))->zone.index()==restored_b.index());

    Frame frame;const auto baseline=frame.capture(runtime.scene);
    // A door closing, a room resized, a room moved and a prop re-pinned (then unpinned)
    // all reach the scene live and allocate nothing: the poll re-resolves links in place.
    // The capture is outside the counted window because it returns a pixel vector.
    auto *member_live=runtime.world.get<sdk::ZoneMember3D>(runtime.world.find("crate"));
    const auto allocations=test_support::allocations;
    runtime.world.get<sdk::Portal3D>(runtime.world.find("door"))->open=false;
    runtime.step();
    zone=runtime.world.get<sdk::Zone3D>(runtime.world.find("room_a"));
    zone->half_x=6;zone->half_z=1;
    runtime.step();
    runtime.world.get<sdk::Transform3D>(runtime.world.find("room_b"))->z=1;
    runtime.step();
    member_live->zone=runtime.world.find("room_a");
    runtime.step();
    member_live->zone={};
    runtime.step();
    CHECK(test_support::allocations==allocations);
    CHECK(frame.capture(runtime.scene)==baseline);

    // A room with a degenerate box is rejected live, and the previous frame survives.
    zone->half_x=0;sdk::Error3D failure;
    CHECK(!runtime.scene.render(frame.surface,failure));CHECK(failure==sdk::Error3D::InvalidTransform);
    CHECK(std::strstr(runtime.scene.last_error().message,"half extents"));
    zone->half_x=3;CHECK(frame.capture(runtime.scene)==baseline);

    // An unopenable door is rejected live: World-side handles are decoded, so the
    // validator can see a room named on both sides.
    auto *door_live=runtime.world.get<sdk::Portal3D>(runtime.world.find("door"));
    door_live->zone_b=door_live->zone_a;
    CHECK(!runtime.scene.render(frame.surface,failure));CHECK(failure==sdk::Error3D::InvalidTransform);
    CHECK(std::strstr(runtime.scene.last_error().message,"two different zones"));
    CHECK(runtime.scenes.load("rooms.scene",runtime.error));
    CHECK(frame.capture(runtime.scene)==baseline);

    // Re-aiming a prop at an entity that is not a room, or at a dead entity, needs a reload.
    member_live->zone=runtime.world.find("wall");
    CHECK(!runtime.scene.render(frame.surface,failure));CHECK(failure==sdk::Error3D::InvalidTransform);
    CHECK(std::strstr(runtime.scene.last_error().message,"ZoneMember3D needs a live prepared Zone3D target"));
    if(!runtime.scenes.load("rooms.scene",runtime.error)) std::fprintf(stderr,"rooms load: %s:%u: %s\n",runtime.error.file,runtime.error.line,runtime.error.message);
    CHECK(runtime.scenes.load("rooms.scene",runtime.error));
    CHECK(frame.capture(runtime.scene)==baseline);
    // A room destroyed under a pinned prop leaves a dangling link: the scene refuses
    // rather than guessing, and a reload re-binds. Every handle here comes from after the
    // last load, since each load rebuilds the entity table.
    member_live=runtime.world.get<sdk::ZoneMember3D>(runtime.world.find("crate"));
    const auto room_b_now=runtime.world.find("room_b");
    member_live->zone=room_b_now;
    CHECK(runtime.scene.render(frame.surface,failure)&&failure==sdk::Error3D::None);
    CHECK(runtime.world.destroy(room_b_now));
    CHECK(!runtime.scene.render(frame.surface,failure));CHECK(failure==sdk::Error3D::InvalidTransform);
    CHECK(runtime.scenes.load("rooms.scene",runtime.error));
    CHECK(frame.capture(runtime.scene)==baseline);
  }

  void zone_graph_rejects_bad_authored_links() {
    Runtime runtime;
    const char *base="scene 1 Zones\nentity camera\n Transform3D z=5\n Camera3D far_plane=40\n"
      "entity room_a\n Transform3D x=-3\n Zone3D half_x=3\n"
      "entity room_b\n Transform3D x=3\n Zone3D half_x=3\n";
    const struct { const char *tail; const char *reason; } cases[]{
      // A door that names one room twice links nothing.
      {"entity door\n Transform3D\n Portal3D zone_a=@room_a zone_b=@room_a\n","two different zones"},
      // A box with no interior cannot be stood in.
      {"entity bad\n Transform3D\n Zone3D half_x=0\n","half extents"},
      {"entity bad\n Transform3D\n Zone3D half_y=-1\n","half extents"},
      {"entity bad\n Transform3D\n Zone3D half_z=-0.000001\n","half extents"},
      // A zone and an opening are places, so both need a pose.
      {"entity door\n Portal3D zone_a=@room_a zone_b=@room_b\n","require Transform3D"},
      {"entity bad\n Zone3D half_x=2\n","require Transform3D"},
      // Endpoints and pins must name a room that exists in the same file. The document
      // reader rejects an unknown key before the scene sees the link.
      {"entity door\n Transform3D\n Portal3D zone_a=@nowhere zone_b=@room_b\n","unknown entity reference target"},
      {"entity wall\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n ZoneMember3D zone=@wall\n","needs a Zone3D entity"},
    };
    for(size_t index=0;index<sizeof(cases)/sizeof(*cases);++index) {
      const std::string name="bad-"+std::to_string(index)+".scene";
      runtime.project.put(name.c_str(),std::string(base)+cases[index].tail);
      CHECK(!runtime.scenes.load(name.c_str(),runtime.error));
      CHECK(std::strstr(runtime.error.message,cases[index].reason));
    }
  }

  // Both doors are inside the camera's view, but the second is not visible through the first.
  void zone_pass_narrows_the_view_through_each_door() {
    Runtime runtime;
    runtime.project.put("chain.scene",
      "scene 1 Chain\nentity camera\n Transform3D z=8\n Camera3D far_plane=60\n"
      "entity room_a\n Transform3D z=6\n Zone3D half_x=12 half_y=3 half_z=3\n"
      "entity room_b\n Transform3D z=-2\n Zone3D half_x=12 half_y=3 half_z=3\n"
      "entity room_c\n Transform3D x=6 z=-9\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity prop\n Transform3D x=-1 z=4 scale_x=.25 scale_y=.25\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      "entity near_door\n Transform3D z=1.5\n Portal3D zone_a=@room_a zone_b=@room_b width=1 height=2\n"
      "entity far_door\n Transform3D x=6 z=-5.5\n Portal3D zone_a=@room_b zone_b=@room_c width=2 height=2\n"
      "entity side_door\n Transform3D x=5 z=0\n Portal3D zone_a=@room_a zone_b=@room_c width=1 height=2 open=false\n");
    CHECK(runtime.scenes.load("chain.scene",runtime.error));
    const auto room_b=runtime.world.find("room_b"),room_c=runtime.world.find("room_c");
    Frame frame;
    frame.capture(runtime.scene);
    CHECK(runtime.scene.zone_visible(room_b) && !runtime.scene.zone_visible(room_c));
    // A wider first door exposes the second.
    auto *near_door=runtime.world.get<sdk::Portal3D>(runtime.world.find("near_door"));
    near_door->width=7;
    frame.capture(runtime.scene);
    CHECK(runtime.scene.zone_visible(room_c));
    near_door->width=1;
    frame.capture(runtime.scene);
    CHECK(!runtime.scene.zone_visible(room_c));
    // Any route is enough, and the loop of three rooms settles without allocating.
    runtime.world.get<sdk::Portal3D>(runtime.world.find("side_door"))->open=true;
    frame.capture(runtime.scene);
    const auto allocations=test_support::allocations;
    sdk::Error3D failure;
    CHECK(runtime.scene.render(frame.surface,failure));
    CHECK(test_support::allocations==allocations);
    CHECK(runtime.scene.zone_visible(room_b) && runtime.scene.zone_visible(room_c));
  }

  // A closed boundary is a decision the player can see: the room behind it stops being
  // submitted. Frames differ here on purpose - that is what the pass is for.
  void zone_pass_declines_a_sealed_room_and_restores_it() {
    Runtime runtime;
    // The camera sits inside room_a at z=8 facing -z. room_a's own red quad (z=3, x=-1)
    // covers the left of the view and room_b's green quad (z=-2, x=+1.5) covers the right;
    // both are scaled to a quarter, so their screen rectangles do not overlap. An identical
    // frame is what one quad hiding the other would give, and that would prove nothing about
    // the pass - these two are separately visible, so a missing colour is a declined room.
    const std::string source=
      "scene 1 Sealed\nentity camera\n Transform3D z=8\n Camera3D far_plane=40\n"
      "entity room_a\n Transform3D z=6\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity room_b\n Transform3D z=-2\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity door\n Transform3D z=1.5\n Portal3D zone_a=@room_a zone_b=@room_b width=2 height=2\n"
      "entity wall\n Transform3D x=-3 z=3 scale_x=.25 scale_y=.25\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      "entity target\n Transform3D x=1.5 z=-2 scale_x=.25 scale_y=.25\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n";
    runtime.project.put("sealed.scene",source);
    CHECK(runtime.scenes.load("sealed.scene",runtime.error));
    const auto room_a=runtime.world.find("room_a"),room_b=runtime.world.find("room_b");
    Frame frame;
    const auto through=frame.capture(runtime.scene);
    CHECK(channels(through).red>0 && channels(through).green>0);
    CHECK(runtime.scene.stats().zone_count==2);
    CHECK(runtime.scene.stats().visible_zones==2);
    CHECK(runtime.scene.zone_visible(room_a) && runtime.scene.zone_visible(room_b));

    auto *door=runtime.world.get<sdk::Portal3D>(runtime.world.find("door"));
    door->open=false;
    const auto sealed=frame.capture(runtime.scene);
    // The near room keeps drawing and the far room's quad is gone: the pass declined it.
    CHECK(sealed!=through);
    CHECK(channels(sealed).red>0 && channels(sealed).green==0);
    CHECK(runtime.scene.stats().visible_zones==1);
    CHECK(runtime.scene.zone_visible(room_a) && !runtime.scene.zone_visible(room_b));

    // Closing and reopening returns to the identical frame, and neither step allocates:
    // the graph is rebuilt in storage reserved when the scene was prepared.
    const auto allocations=test_support::allocations;
    door->open=true;
    runtime.step();
    door->open=false;
    runtime.step();
    CHECK(test_support::allocations==allocations);
    CHECK(frame.capture(runtime.scene)==sealed);
    door->open=true;
    CHECK(frame.capture(runtime.scene)==through);

    // An opening with no size is rejected rather than drawn.
    door->width=0;
    sdk::Error3D failure;
    CHECK(!runtime.scene.render(frame.surface,failure));CHECK(failure==sdk::Error3D::InvalidTransform);
    door->width=2;
    CHECK(frame.capture(runtime.scene)==through);

    // Slide the opening off the view axis: it is still a real door, just not one this camera
    // can see through, so the flood cannot use it.
    runtime.world.get<sdk::Transform3D>(runtime.world.find("door"))->x=20;
    CHECK(frame.capture(runtime.scene)==sealed);
    CHECK(!runtime.scene.zone_visible(room_b));
    runtime.world.get<sdk::Transform3D>(runtime.world.find("door"))->x=0;
    CHECK(frame.capture(runtime.scene)==through);

    // A room marked always_visible survives a closed door: that is the outdoor region, and
    // it is how a level keeps sky or a neighbouring district on screen.
    door->open=false;
    CHECK(frame.capture(runtime.scene)==sealed);
    auto *outdoor=runtime.world.get<sdk::Zone3D>(runtime.world.find("room_b"));
    outdoor->always_visible=true;
    CHECK(frame.capture(runtime.scene)==through);
    CHECK(runtime.scene.zone_visible(room_b));
    outdoor->always_visible=false;
    CHECK(frame.capture(runtime.scene)==sealed);

    // Standing in the other room makes it the seed and the first room the one that has to be
    // reached, so the same door decides the opposite pair of contents.
    sdk::Camera3DValue inside;
    inside.position={0,0,-4};inside.target={0,0,2};inside.far_plane=40;
    door->open=true;
    const auto from_b_open=frame.capture(runtime.scene,&inside);
    CHECK(runtime.scene.zone_visible(room_b) && runtime.scene.zone_visible(room_a));
    door->open=false;
    const auto from_b_closed=frame.capture(runtime.scene,&inside);
    CHECK(runtime.scene.zone_visible(room_b) && !runtime.scene.zone_visible(room_a));
    CHECK(from_b_closed!=from_b_open);
  }

  // The renderer has four forward point-light slots. A level can author more; the scene
  // picks which four reach the renderer instead of refusing to draw at all.
  void point_light_slots_take_more_than_four_and_choose_the_strongest() {
    Runtime runtime;
    std::string source="scene 1 Lamps\nentity camera\n Transform3D z=4\n Camera3D far_plane=40\n"
      "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n";
    // Six lamps in front of the camera, all within range, one per authoring order slot so
    // nothing but strength can explain which four win.
    // range covers every lamp's distance from the camera, so the ranking is intensity alone.
    const int intensities[]{1,2,3,4,5,6};
    for(int index=0;index<6;++index)
      source+="entity lamp"+std::to_string(index)+"\n Transform3D x="+std::to_string(index)+" z=6"+
              "\n Light3D kind=1 range=20 intensity="+std::to_string(intensities[index])+"\n";
    runtime.project.put("lamps.scene",source);
    CHECK(runtime.scenes.load("lamps.scene",runtime.error));
    Frame frame;
    const auto six=frame.capture(runtime.scene);
    CHECK(channels(six).red>0);
    sdk::Error3D failure;
    CHECK(runtime.scene.render(frame.surface,failure) && failure==sdk::Error3D::None);
    // The weakest lamp is not one of the four, so disabling it cannot change the frame.
    auto *weak=runtime.world.get<sdk::Light3D>(runtime.world.find("lamp0"));
    CHECK(weak && weak->intensity==1);
    weak->enabled=false;
    CHECK(frame.capture(runtime.scene)==six);
    // The strongest is, so disabling it must.
    auto *strong=runtime.world.get<sdk::Light3D>(runtime.world.find("lamp5"));
    CHECK(strong && strong->intensity==6);
    strong->enabled=false;
    const auto five=frame.capture(runtime.scene);
    CHECK(five!=six);
    // Turning every lamp off leaves nothing lit: with no directional light in the scene there
    // is no ambient fill either, so the quad goes black and rendering still succeeds.
    for(int index=0;index<6;++index) {
      auto *lamp=runtime.world.get<sdk::Light3D>(runtime.world.find(("lamp"+std::to_string(index)).c_str()));
      CHECK(lamp);lamp->enabled=false;
    }
    // Every slot is empty, which is a legal frame: the renderer's own ambient fill is all
    // that is left, and no error is reported for a level whose lamps are all switched off.
    const auto dark=frame.capture(runtime.scene);
    CHECK(runtime.scene.render(frame.surface,failure) && failure==sdk::Error3D::None);
    // A zone the pass declines takes its lamps with it, so a lamp in the next room cannot
    // spend a slot on geometry nobody can see.
    const std::string zoned=
      "scene 1 Zoned\nentity camera\n Transform3D z=8\n Camera3D far_plane=40\n"
      "entity room_a\n Transform3D z=6\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity room_b\n Transform3D z=-2\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity door\n Transform3D z=2\n Portal3D zone_a=@room_a zone_b=@room_b width=2 height=2\n"
      "entity hero\n Transform3D z=-2\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      "entity lamp_a\n Transform3D z=5\n Light3D kind=1 range=20 intensity=1\n"
      "entity lamp_b\n Transform3D z=-1\n Light3D kind=1 range=20 intensity=1\n";
    runtime.project.put("zoned_lamps.scene",zoned);
    CHECK(runtime.scenes.load("zoned_lamps.scene",runtime.error));
    const auto open=frame.capture(runtime.scene);
    CHECK(channels(open).red>0);
    runtime.world.get<sdk::Portal3D>(runtime.world.find("door"))->open=false;
    const auto closed=frame.capture(runtime.scene);
    CHECK(closed!=open && channels(closed).red==0);
  }

  void spot_lights_follow_their_entity_and_the_strongest_ones_shine() {
    Runtime runtime;
    std::string source="scene 1 Spots\nentity camera\n Transform3D z=4\n Camera3D far_plane=40\n"
      "entity wall\n Transform3D scale_x=9 scale_y=9\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      "entity sun\n Transform3D\n Light3D intensity=.3\n"
      // Held by the camera and turned half around, so it shines behind the player.
      "entity torch\n Transform3D rotation_y=1 rotation_w=0\n Parent3D parent=@camera\n Light3D kind=2 range=20 enabled=false intensity=9\n";
    for(int index=0;index<5;++index)
      source+="entity lamp"+std::to_string(index)+"\n Transform3D x="+std::to_string(index-2)+" z=3\n Light3D kind=2 angle=12 range=20 intensity="+
              std::to_string(index+1)+"\n";
    runtime.project.put("spots.scene",source);
    CHECK(runtime.scenes.load("spots.scene",runtime.error));
    const auto light=[&](const char *name) {auto *value=runtime.world.get<sdk::Light3D>(runtime.world.find(name));CHECK(value);return value;};
    Frame frame;
    const auto four=frame.capture(runtime.scene);
    // The weakest of five has no slot, so its pool is missing until a stronger one goes out.
    light("lamp0")->enabled=false;
    CHECK(frame.capture(runtime.scene)==four);
    light("lamp4")->enabled=false;
    const auto three=frame.capture(runtime.scene);
    CHECK(three!=four);
    light("lamp0")->enabled=true;
    CHECK(frame.capture(runtime.scene)!=three);
    for(const char *name:{"lamp0","lamp1","lamp2","lamp3"}) light(name)->enabled=false;
    const auto dim=frame.capture(runtime.scene);
    light("torch")->enabled=true;
    CHECK(frame.capture(runtime.scene)==dim);
    auto *pose=runtime.world.get<sdk::Transform3D>(runtime.world.find("torch"));
    pose->rotation_y=0;pose->rotation_w=1;
    const auto ahead=frame.capture(runtime.scene);
    CHECK(ahead!=dim && channels(ahead).red>channels(dim).red);
    // A carried light keeps its place in the picture of an even wall, while a fixed one would not.
    runtime.world.get<sdk::Transform3D>(runtime.world.find("camera"))->x=1;
    const auto moved=frame.capture(runtime.scene);
    const size_t centre=size_t(sdk::Renderer3D::render_width())*(size_t(sdk::Renderer3D::render_height())+1)/2;
    CHECK(moved[centre]==ahead[centre]);
    light("torch")->angle=0;
    sdk::Error3D failure;
    CHECK(!runtime.scene.render(frame.surface,failure));
    for(const char *bad:{"angle=0","angle=161","softness=-.1","softness=2","cast_shadows=true"}) {
      runtime.project.put("bad_spot.scene","scene 1 Bad\nentity camera\n Transform3D z=4\n Camera3D\nentity lamp\n Transform3D\n Light3D kind=2 "+std::string(bad)+"\n");
      CHECK(!runtime.scenes.load("bad_spot.scene",runtime.error));
    }
  }

  // Nothing is zoned, so the pass must be invisible: the same fixture, the same frame, and
  // no scene in the repo pays a cost for a feature it does not use.
  void scenes_without_zones_are_unchanged_by_the_pass() {
    Runtime runtime;
    runtime.open();
    Frame frame;
    const auto baseline=frame.capture(runtime.scene);
    CHECK(runtime.scene.stats().zone_count==0);
    CHECK(runtime.scene.stats().visible_zones==0);
    CHECK(runtime.scene.zone_visible(runtime.world.find("hero")));
    const auto allocations=test_support::allocations;
    runtime.step();
    runtime.hero().x=.5f;
    runtime.step();
    CHECK(test_support::allocations==allocations);
    CHECK(frame.capture(runtime.scene)!=baseline);
    CHECK(runtime.scene.stats().visible_zones==0);
  }
}

  sdk::Camera3DValue navigation(Runtime &runtime) {
    const auto camera = runtime.world.get<sdk::Camera3D>(runtime.world.find("camera"));
    const auto pose = runtime.world.get<sdk::Transform3D>(runtime.world.find("camera"));
    CHECK(camera && pose);
    sdk::Camera3DValue value;
    value.position = {pose->x, pose->y, pose->z};
    value.target = {0, 0, 0};
    value.far_plane = camera->far_plane;
    return value;
  }

  // The cheaper mesh has to exist in memory before the frame that draws it, so every Lod3D
  // level is loaded and uploaded at prepare; a swap is then a handle choice that reads no
  // file, allocates nothing and leaves pose, material and options untouched.
  // Lit (non-black) pixels in a range of screen columns, so a test can say which part of the
  // frame a mesh covers without depending on what the light does to its colour.
  unsigned lit_between(const std::vector<uint16_t> &pixels, unsigned first, unsigned last) {
    const unsigned width = sdk::Renderer3D::render_width();
    unsigned count = 0;
    for(unsigned index = first; index <= last; ++index)
      for(unsigned row = 0; row < sdk::Renderer3D::render_height(); ++row)
        if(pixels[size_t(row) * width + index]) ++count;
    return count;
  }
  // The level spatial queries run against: a floor, a box wall, a sphere, a 45-degree box, a hull
  // and a capsule, each in its own collision category so a mask can be tested against them.
  const std::string query_scene =
    "scene 1 Queries\n"
    "entity floor\n Transform3D y=-.5\n Collider3D size_x=40 size_y=1 size_z=40 category=1\n"
    "entity wall\n Transform3D x=5\n Collider3D size_x=1 size_y=4 size_z=4 category=2\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    "entity ball\n Transform3D x=10\n Collider3D shape=1 radius=1 category=3\n"
    "entity turned\n Transform3D x=8 rotation_y=.3826834324 rotation_w=.9238795325\n"
    " Collider3D size_x=2 size_y=2 size_z=2 category=4\n"
    "entity hull\n Transform3D x=18\n Collider3D shape=4 convex_mesh=assets/tetra.mesh.json category=5\n"
    "entity capsule\n Transform3D x=22\n Collider3D shape=2 radius=.5 half_height=1\n" + camera_light;
  bool entity_equal(sdk::Entity left, sdk::Entity right) {
    return left.index()==right.index() && left.generation()==right.generation();
  }
  void spatial_queries_answer_from_shapes_and_filter_by_category() {
    Runtime runtime;
    runtime.project.put("queries.scene", query_scene);
    CHECK(runtime.scenes.load("queries.scene", runtime.error));
    CHECK(runtime.scene.stats().colliders==6);
    CHECK(runtime.scene.stats().triggers==0);
    const auto same=entity_equal;
    const auto wall=runtime.world.find("wall");
    const auto turned=runtime.world.find("turned");
    sdk::SceneQueryHit3D hit;
    // A hitscan stops on the authored face and names the entity, the document index and the
    // category it stopped on: the +x face of a box centred at x=5, size 1, is at x=4.5.
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,UINT32_MAX,hit));
    CHECK(near(hit.distance,4.5f,.0005f));
    CHECK(near(hit.point.x,4.5f,.0005f));
    CHECK(near(hit.point.y,0.0f,.0005f));
    CHECK(near(hit.normal.x,-1.0f,.0005f));
    CHECK(hit.category==2);
    CHECK(same(hit.entity,wall));
    CHECK(hit.document_index<runtime.scene.stats().colliders);
    // Distance is always world units, so a doubled direction is the same hit at the same distance.
    CHECK(runtime.scene.raycast_3d({0,0,0},{2,0,0},50,UINT32_MAX,hit));
    CHECK(near(hit.distance,4.5f,.0005f));
    CHECK(near(hit.point.x,4.5f,.0005f));
    // Out of reach, and pointing away from everything: no hit, and the caller's own hit is untouched.
    hit={};
    CHECK(!runtime.scene.raycast_3d({0,0,0},{1,0,0},4,UINT32_MAX,hit));
    CHECK(hit.distance==0);
    CHECK(!runtime.scene.raycast_3d({0,0,0},{-1,0,0},50,UINT32_MAX,hit));
    // Categories filter before geometry: the floor is category 1, so a mask of only that category
    // answers nothing along +x, and a mask of the wall's category 2 answers 4.5.
    CHECK(!runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x2,hit));
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x4,hit));
    CHECK(near(hit.distance,4.5f,.0005f));
    // A ray running along the floor's own top face does not hit the floor: resting contact on the
    // surface you are standing on is not a wall in front of you.
    CHECK(!runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x2,hit));
    // The shape is what gets hit, not a box around it: a 2-unit cube turned 45 degrees about Y
    // reaches sqrt(2) from its centre, so along +x the first thing met is at 8 - 1.4142 = 6.5858
    // and the surface there is a corner, 45 degrees off axis. An axis-aligned proxy would give the
    // same distance with a face-on normal, which is what a character would feel as a flat wall.
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x10,hit));
    CHECK(near(hit.distance,8.0f-1.4142136f,.0005f));
    CHECK(same(hit.entity,turned));
    CHECK(near(std::fabs(hit.normal.x),0.7071068f,.0005f));
    CHECK(near(std::fabs(hit.normal.z),0.7071068f,.0005f));
    // Off the corner, the same shot meets one of the turned faces: the ray at z=-0.5 crosses the
    // z-plane of the box's own frame first, at 7.0858, and the normal is that face's, again
    // 45 degrees off axis.
    CHECK(runtime.scene.raycast_3d({0,0,-0.5f},{1,0,0},50,0x10,hit));
    CHECK(near(hit.distance,7.0857864f,.0005f));
    CHECK(near(std::fabs(hit.normal.x),0.7071068f,.0005f));
    CHECK(near(std::fabs(hit.normal.z),0.7071068f,.0005f));
    // A swept sphere stops one radius early and reports the collider's real surface, not the grown
    // one: a radius-0.5 sphere heading for the face at 4.5 travels to x=4.0.
    CHECK(runtime.scene.sphere_cast_3d({0,0,0},{1,0,0},50,0.5f,0x4,hit));
    CHECK(near(hit.distance,4.0f,.0005f));
    CHECK(near(hit.point.x,4.5f,.0005f));
    // A capsule's flank is a cylinder test and its cap is a sphere test: at mid height a radius-0.5
    // sphere reaches 22 - 0.5 - 0.5 = 21, while 1.2 up (past the straight half-height of 1) the end
    // sphere owns the touch and the answer is the chord through it.
    CHECK(runtime.scene.sphere_cast_3d({0,0,0},{1,0,0},50,0.5f,0x1,hit));
    CHECK(near(hit.distance,21.0f,.0005f));
    CHECK(runtime.scene.sphere_cast_3d({0,1.2f,0},{1,0,0},50,0,0x1,hit));
    CHECK(near(hit.distance,22.0f-std::sqrt(0.25f-0.04f),.0005f));
    // A hull is measured from its own vertices: the named tetrahedron's corners all sit at x=-1, so
    // placed at x=18 its near face is at 17. A Convex collider is queried through its world-aligned
    // bounds, the same way the solver treats it, which is why a Slice authors walls as boxes.
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x20,hit));
    CHECK(near(hit.distance,17.0f,.0005f));
    CHECK(same(hit.entity,runtime.world.find("hull")));
    // A sphere query at one position is the "am I inside" question. The floor's top face is at y=0,
    // so a radius-0.5 sphere centred at 0.35 is already 0.15 inside the grown boundary at 0.5: the
    // answer is zero travel with the way out pointing up. Centred exactly on that boundary and
    // heading into it, it is touching: also zero travel.
    CHECK(runtime.scene.sphere_cast_3d({0,0.35f,0},{0,-1,0},0.1f,0.5f,0x2,hit));
    CHECK(near(hit.distance,0.0f,.0005f));
    CHECK(near(hit.normal.y,1.0f,.0005f));
    CHECK(runtime.scene.sphere_cast_3d({0,0.5f,0},{0,-1,0},0.1f,0.5f,0x2,hit));
    CHECK(near(hit.distance,0.0f,.0005f));
    CHECK(near(hit.normal.y,1.0f,.0005f));
    // Clear of the floor, the same 0.1 probe answers nothing.
    CHECK(!runtime.scene.sphere_cast_3d({0,2,0},{0,-1,0},0.1f,0.5f,0x2,hit));
    // The nearest collider wins, and a query can skip its own owner: a shot fired from the wall does
    // not hit the wall, and the turned box at 6.5858 is the next thing along.
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,UINT32_MAX,hit));
    CHECK(near(hit.distance,4.5f,.0005f));
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,UINT32_MAX,hit,wall));
    CHECK(near(hit.distance,8.0f-1.4142136f,.0005f));
    CHECK(same(hit.entity,turned));
    // A mask of no categories hits nothing, and a run of queries allocates nothing.
    const auto allocations=test_support::allocations;
    CHECK(!runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0,hit));
    for(unsigned index=0;index<32;++index) CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,UINT32_MAX,hit));
    CHECK(test_support::allocations==allocations);
  }
  // The far end of a shape along world z, from the points that span it (and the radius of a capsule's caps).
  sdk::Vec3D furthest_z(const sdk::Affine3D &world, const std::vector<sdk::Vec3D> &points, float radius) {
    sdk::Vec3D furthest = sdk::affine3d_point(world, points[0]);
    for(const auto &point : points) if(const auto at = sdk::affine3d_point(world, point); at.z > furthest.z) furthest = at;
    furthest.z += radius;
    return furthest;
  }
  // A long shape lies down and points along world z. A ray, a character and a trigger touch only its end, which lies
  // outside the box the shape has when it stands, and another of each just misses it.
  void turned_shapes_are_found_at_their_far_end() {
    std::vector<sdk::Vec3D> ring, spear{{-.4f,-2,-.3f},{.5f,-2,-.3f},{0,-2,.6f},{0,2,.1f}};
    for(int i = 0; i < 720; ++i) for(const float side : {-2.f, 2.f})
      ring.push_back({.5f*std::cos(float(i)*.0087266463f), side, .5f*std::sin(float(i)*.0087266463f)});
    struct Case { const char *shape; std::vector<sdk::Vec3D> points; float radius; sdk::Transform3DValue turn; };
    sdk::Transform3DValue cyclic, slanted, lying;
    cyclic.rotation_x=cyclic.rotation_y=cyclic.rotation_z=cyclic.rotation_w=.5f;
    slanted.rotation_x=.5470208f;slanted.rotation_y=.4102656f;slanted.rotation_z=.5014357f;slanted.rotation_w=.5298263f;
    lying.rotation_x=lying.rotation_w=.70710678f;
    const Case cases[] = {
      {"shape=2 radius=0.5 half_height=2", {{0,-2,0},{0,2,0}}, .5f, cyclic},
      {"shape=2 radius=0.5 half_height=2", {{0,-2,0},{0,2,0}}, .5f, slanted},
      {"shape=3 radius=0.5 half_height=2", ring, 0, lying},
      {"shape=3 radius=0.5 half_height=2", ring, 0, slanted},
      {"shape=4 convex_mesh=assets/spear.mesh.json", spear, 0, lying},
      {"shape=4 convex_mesh=assets/spear.mesh.json", spear, 0, slanted},
    };
    for(const auto &entry : cases) {
      const auto &turn = entry.turn;
      auto end = furthest_z(sdk::affine3d(turn), entry.points, entry.radius);
      // Cylinders and hulls are found by the box around them; stay off its very edge.
      if(entry.radius == 0) { end.x *= .98f; end.y *= .98f; }
      CHECK(end.z > 1.7f);
      const auto number = [](float value) { char text[32]; std::snprintf(text, sizeof(text), "%.9g", double(value)); return std::string(text); };
      const auto at = [&](float x, float y, float z) { return "\n Transform3D x=" + number(x) + " y=" + number(y) + " z=" + number(z); };
      const std::string trigger = "\n TriggerVolume3D half_x=0.01 half_y=0.01 half_z=0.01\n";
      Runtime runtime;
      runtime.project.put("assets/spear.mesh.json", "{\"version\":1,\"vertices\":[[-0.4,-2,-0.3,0,-1,0,0,0],[0.5,-2,-0.3,0,-1,0,1,0],"
        "[0,-2,0.6,0,-1,0,0,1],[0,2,0.1,0,1,0,1,1]],\"primitives\":[{\"indices\":[0,1,2,0,3,1,1,3,2,2,3,0]}]}");
      // The character's middle is level with the far end, so that its side meets it first.
      runtime.project.put("turned.scene", "scene 1 Turned\n" + camera_light + "entity shape\n Transform3D rotation_x=" + number(turn.rotation_x) +
        " rotation_y=" + number(turn.rotation_y) + " rotation_z=" + number(turn.rotation_z) + " rotation_w=" + number(turn.rotation_w) + "\n Collider3D " + entry.shape +
        "\nentity walker" + at(end.x, end.y - .8f, end.z + .6f) + "\n CharacterController3D radius=0.3 height=1.6 step_height=0\n" +
        "entity passer" + at(end.x - 4, end.y - .8f, end.z + .32f) + "\n CharacterController3D radius=0.3 height=1.6 step_height=0\n" +
        "entity touched" + at(end.x, end.y, end.z - .005f) + trigger + "entity missed" + at(end.x, end.y, end.z + .03f) + trigger);
      if(!runtime.scenes.load("turned.scene", runtime.error)) std::fprintf(stderr, "%s\n", runtime.error.message);
      CHECK(!runtime.error.message[0]);
      sdk::SceneQueryHit3D hit;
      CHECK(runtime.scene.raycast_3d({end.x,end.y,end.z+.3f},{0,0,-1},.4f,UINT32_MAX,hit));
      CHECK(near(hit.distance,.3f,.0005f));
      CHECK(!runtime.scene.raycast_3d({end.x,end.y,end.z+.3f},{0,0,-1},.28f,UINT32_MAX,hit));
      sdk::CharacterMove3D move;
      move.apply_gravity = false;
      sdk::CharacterStep3D step;
      const auto walk = [&](const char *name, sdk::Vec3D velocity, int steps) {
        move.velocity = velocity;
        for(int i = 0; i < steps; ++i) CHECK(runtime.scene.move_and_slide(runtime.world.find(name), move, .01f, step));
        return step.position;
      };
      // Just long enough to arrive: pushing on would slide the character off a round end.
      CHECK(near(walk("walker", {0,0,-2}, 16).z, end.z+.3f, .002f));
      CHECK(near(walk("passer", {8,0,0}, 100).x, end.x+4, .002f));
      runtime.step();
      CHECK(runtime.scene.trigger_events().size()==1);
      CHECK(entity_equal(runtime.scene.trigger_events()[0].trigger,runtime.world.find("touched")));
    }
  }
  // A collider's own mask: which bodies it meets, and what a query made for its entity finds.
  void collider_masks_filter_bodies_and_the_entity_queries() {
    Runtime runtime;
    runtime.project.put("masks.scene", "scene 1 Masks\n" + camera_light +
      "entity floor\n Transform3D y=-0.5\n Collider3D size_x=20 size_z=20 category=1\n"
      "entity debris\n Transform3D y=2\n RigidBody3D\n Collider3D category=2 mask=2\n"
      "entity pillar\n Transform3D x=6 y=1\n Collider3D size_y=2 category=3\n"
      "entity ghost\n Transform3D x=6 y=4\n RigidBody3D\n Collider3D category=2 mask=2\n");
    CHECK(runtime.scenes.load("masks.scene", runtime.error));
    const auto debris=runtime.world.find("debris"),ghost=runtime.world.find("ghost"),pillar=runtime.world.find("pillar");
    runtime.step(300);
    const auto height=[&](sdk::Entity entity) { return runtime.world.get<sdk::Transform3D>(entity)->y; };
    CHECK(near(height(debris),.5f,.05f));
    // The pillar accepts the ghost, but the ghost accepts only the floor below it.
    CHECK(near(height(ghost),.5f,.05f));
    sdk::SceneQueryHit3D hit;
    const sdk::Vec3D origin{0,.5f,0},right{1,0,0},down{0,-1,0};
    CHECK(!runtime.scene.raycast_3d(debris,origin,right,20,hit));
    CHECK(!runtime.scene.sphere_cast_3d(debris,origin,right,20,.2f,hit));
    CHECK(runtime.scene.raycast_3d(debris,origin,down,20,hit)&&entity_equal(hit.entity,runtime.world.find("floor")));
    // An explicit mask ignores the field.
    CHECK(runtime.scene.raycast_3d(origin,right,20,1u<<3,hit)&&entity_equal(hit.entity,pillar));
    CHECK(!runtime.scene.raycast_3d(runtime.world.find("camera"),origin,down,20,hit));
    auto &mask=runtime.world.get<sdk::Collider3D>(debris)->mask;
    const auto allocations=test_support::allocations;
    mask=1u<<3;
    CHECK(runtime.scene.raycast_3d(debris,origin,right,20,hit)&&entity_equal(hit.entity,pillar));
    CHECK(runtime.scene.sphere_cast_3d(debris,origin,right,20,.2f,hit)&&near(hit.distance,5.3f));
    // Live in the physics too: it lay on the floor and now falls through it.
    runtime.step(40);
    CHECK(test_support::allocations==allocations);
    CHECK(height(debris)<.2f);
    mask=UINT32_MAX;
    auto &pose=*runtime.world.get<sdk::Transform3D>(debris);
    pose.y=2;
    *runtime.world.get<sdk::Transform3D>(debris)=pose;
    runtime.step(300);
    CHECK(near(height(debris),.5f,.05f));
  }
  void category_and_pose_edits_change_query_answers_without_a_reload() {
    Runtime runtime;
    runtime.project.put("queries.scene", query_scene);
    CHECK(runtime.scenes.load("queries.scene", runtime.error));
    Frame frame;
    const auto baseline = frame.capture(runtime.scene);
    sdk::SceneQueryHit3D hit;
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,UINT32_MAX,hit));
    CHECK(near(hit.distance,4.5f,.0005f));
    // Re-categorying a collider only changes what a query answers, not a renderer resource or the
    // solver's body, so it is live: no reload, and the drawn frame is byte-identical.
    auto *wall=runtime.world.get<sdk::Collider3D>(runtime.world.find("wall"));
    wall->category=8;
    CHECK(!runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x4,hit));
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x100,hit));
    CHECK(near(hit.distance,4.5f,.0005f));
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x10,hit));
    CHECK(near(hit.distance,8.0f-1.4142136f,.0005f));
    CHECK(frame.capture(runtime.scene)==baseline);
    // Reshaping it is a reload: the solver body and the query volume were both built from the
    // authored shape, so the existing 3D structure rule refuses the frame and the query alike.
    wall->size_x=4;
    sdk::Error3D error;
    CHECK(!runtime.scene.render(frame.surface,error));
    CHECK(error==sdk::Error3D::InvalidHandle);
    runtime.time+=10;
    runtime.scene.update(runtime.time);
    // The solver body was built from the authored shape, so the step refuses and asks for the
    // reload too, exactly as an authored collider edit does today.
    CHECK(runtime.scene.stats().last_update_steps==0);
    CHECK(runtime.scene.stats().refresh_required);
    CHECK(!runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x100,hit));
    CHECK(runtime.scenes.load("queries.scene",runtime.error));
    // The reload restores the authored shape and category.
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x4,hit));
    CHECK(near(hit.distance,4.5f,.0005f));
    CHECK(!runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x100,hit));
    // A moved collider moves the answer, through the same pose path a game uses for a moving wall,
    // and a swept sphere stops a radius short of it.
    auto *wall_pose=runtime.world.get<sdk::Transform3D>(runtime.world.find("wall"));
    wall_pose->x=10;
    CHECK(runtime.scene.raycast_3d({0,0,0},{1,0,0},50,0x4,hit));
    CHECK(near(hit.distance,9.5f,.0005f));
    CHECK(runtime.scene.sphere_cast_3d({0,0,0},{1,0,0},50,0.5f,0x4,hit));
    CHECK(near(hit.distance,9.0f,.0005f));
    CHECK(frame.capture(runtime.scene)==baseline);
  }
  void character_controller_walks_climbs_falls_and_jumps_through_the_level() {
    const std::string level =
      "scene 1 Controller\nentity hero\n Transform3D\n CharacterController3D radius=.35 height=1.6\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      "entity floor\n Transform3D y=-.5\n Collider3D size_x=80 size_y=1 size_z=40\n"
      "entity step\n Transform3D x=12 y=-.375\n Collider3D size_x=20 size_y=1.25 size_z=40\n"
      "entity wall\n Transform3D x=30 y=1.5\n Collider3D size_x=1 size_y=3 size_z=40\n" + camera_light;
    Runtime runtime;
    runtime.project.put("level.scene",level);
    CHECK(runtime.scenes.load("level.scene",runtime.error));
    const auto hero=runtime.world.find("hero");
    sdk::CharacterMove3D move;
    move.velocity={4,0,0};
    sdk::CharacterStep3D step;
    // A 0.25 step is within step_height, so the capsule climbs it and keeps walking instead of
    // stopping at its face, and ends up standing on the higher floor.
    CHECK(runtime.scene.move_and_slide(hero,move,1.0f,step));
    CHECK(step.stepped_up);
    CHECK(near(step.position.x,4.0f,.001f));
    CHECK(near(step.position.y,0.25f,.001f));
    CHECK(step.grounded);
    CHECK(near(step.ground_normal.y,1.0f,.001f));
    // The entity's Transform3D holds where the character ended up, so the next render draws it there.
    CHECK(runtime.hero().x==step.position.x);
    CHECK(runtime.hero().y==step.position.y);
    // A ledge taller than step_height is a wall: the capsule's surface touches x=29.5, so its base
    // stops a radius short of it, and walking off the step settles it back on the floor.
    move.velocity={40,0,0};
    CHECK(runtime.scene.move_and_slide(hero,move,1.0f,step));
    CHECK(!step.stepped_up);
    CHECK(near(step.position.x,29.5f-0.35f,.001f));
    CHECK(near(step.position.y,0.0f,.001f));
    CHECK(step.grounded);
    CHECK(step.blocked_by>0);
    // The scene owns the fall: nothing is asked for, and the character drops from y=3 to the floor in
    // two calls, then stands still instead of sinking a hair each step.
    runtime.hero().x=0;
    runtime.hero().y=3;
    move.velocity={};
    CHECK(runtime.scene.move_and_slide(hero,move,0.25f,step));
    CHECK(near(step.position.y,1.875f,.001f));
    CHECK(!step.grounded);
    CHECK(runtime.scene.move_and_slide(hero,move,0.25f,step));
    CHECK(near(step.position.y,0.0f,.001f));
    CHECK(step.grounded);
    const auto resting=runtime.hero().y;
    for(unsigned index=0;index<5;++index) {
      CHECK(runtime.scene.move_and_slide(hero,move,0.25f,step));
      CHECK(step.grounded);
      CHECK(runtime.hero().y==resting);
    }
    // A jump leaves the ground for the distance the step covers, and gravity brings it back.
    move.jump_speed=6;
    CHECK(runtime.scene.move_and_slide(hero,move,0.25f,step));
    CHECK(!step.grounded);
    CHECK(near(step.position.y,0.375f,.001f));
    move.jump_speed=0;
    CHECK(runtime.scene.move_and_slide(hero,move,0.25f,step));
    CHECK(near(step.position.y,0.0f,.001f));
    CHECK(step.grounded);
    // apply_gravity=false hands the vertical speed to the game: with nothing asked for the character
    // holds its height, which is what a hover, or a game with its own fall rules, needs.
    move.apply_gravity=false;
    move.velocity={0,6,0};
    CHECK(runtime.scene.move_and_slide(hero,move,0.25f,step));
    CHECK(near(step.position.y,1.5f,.001f));
    move.velocity={};
    CHECK(runtime.scene.move_and_slide(hero,move,0.25f,step));
    CHECK(near(step.position.y,1.5f,.001f));
    // A controller that does not describe a capsule is refused, as is an entity with none, an invalid
    // handle, and one that has gone away.
    auto *controller=runtime.world.get<sdk::CharacterController3D>(hero);
    controller->height=0.7f;
    CHECK(!runtime.scene.move_and_slide(hero,move,0.25f,step));
    controller->height=1.6f;
    CHECK(runtime.scene.move_and_slide(hero,move,0.25f,step));
    CHECK(!runtime.scene.move_and_slide(runtime.world.find("floor"),move,0.25f,step));
    CHECK(!runtime.scene.move_and_slide({},move,0.25f,step));
    CHECK(runtime.world.destroy(hero));
    CHECK(!runtime.scene.move_and_slide(hero,move,0.25f,step));
  }
  const std::string trigger_scene =
    "scene 1 Triggers\nentity player\n Transform3D x=-3\n"
    " Collider3D size_x=.6 size_y=1.6 size_z=.6 category=1\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    "entity door\n Transform3D\n TriggerVolume3D half_x=1 half_y=1 half_z=1 collision_mask=6\n"
    "entity hazard\n Transform3D\n TriggerVolume3D half_x=1 half_y=1 half_z=1 collision_mask=4\n"
    "entity wall\n Transform3D x=14\n Collider3D size_x=1 size_y=3 size_z=3 category=8\n" + camera_light;
  void trigger_volumes_report_each_change_once_and_cost_nothing_to_stay_in() {
    Runtime runtime;
    runtime.project.put("doors.scene",trigger_scene);
    runtime.project.put("plain.scene",authored());
    CHECK(runtime.scenes.load("doors.scene",runtime.error));
    CHECK(runtime.scene.stats().triggers==2);
    CHECK(runtime.scene.stats().colliders==2);
    const auto same=entity_equal;
    const auto player=runtime.world.find("player");
    const auto door=runtime.world.find("door");
    const auto hazard=runtime.world.find("hazard");
    auto *player_pose=runtime.world.get<sdk::Transform3D>(player);
    auto *door_pose=runtime.world.get<sdk::Transform3D>(door);
    CHECK(player_pose);
    CHECK(door_pose);
    // Short of the volume: the player's collider spans -3.3..-2.7 and the door's spans -1..1.
    runtime.step();
    CHECK(runtime.scene.trigger_events().empty());
    CHECK(runtime.scene.stats().trigger_events==0);
    // Walking in reports one Enter, and only for the volumes whose mask names the category: the
    // hazard reports category 2, and the player is category 1.
    player_pose->x=-1;
    runtime.step();
    CHECK(runtime.scene.trigger_events().size()==1);
    CHECK(same(runtime.scene.trigger_events()[0].trigger,door));
    CHECK(same(runtime.scene.trigger_events()[0].other,player));
    CHECK(runtime.scene.trigger_events()[0].entered);
    // Staying in reports nothing and allocates nothing: the pass compares one word per collider.
    const auto allocations=test_support::allocations;
    runtime.step(4);
    CHECK(runtime.scene.trigger_events().empty());
    CHECK(runtime.scene.stats().trigger_events==0);
    CHECK(test_support::allocations==allocations);
    // Widening a mask is a live edit, and it drops that volume's baseline, so the overlap that has
    // been there all along is reported as an Enter.
    runtime.world.get<sdk::TriggerVolume3D>(hazard)->collision_mask=2;
    runtime.step();
    CHECK(runtime.scene.trigger_events().size()==1);
    CHECK(same(runtime.scene.trigger_events()[0].trigger,hazard));
    CHECK(runtime.scene.trigger_events()[0].entered);
    // Walking out ends both, once each.
    player_pose->x=6;
    runtime.step();
    CHECK(runtime.scene.trigger_events().size()==2);
    for(const auto &event:runtime.scene.trigger_events()) {
      CHECK(!event.entered);
      CHECK(same(event.other,player));
    }
    runtime.step();
    CHECK(runtime.scene.trigger_events().empty());
    // Moving the volume ends the overlap too: an Exit follows the volume, not only the mover.
    player_pose->x=0;
    runtime.step();
    CHECK(runtime.scene.trigger_events().size()==2);
    door_pose->x=12;
    runtime.step();
    CHECK(runtime.scene.trigger_events().size()==1);
    CHECK(same(runtime.scene.trigger_events()[0].trigger,door));
    CHECK(!runtime.scene.trigger_events()[0].entered);
    // A volume that stops watching reports nothing at all, and its return is a fresh Enter rather
    // than a carry-over of whatever it had been reporting.
    runtime.world.get<sdk::TriggerVolume3D>(hazard)->enabled=false;
    runtime.step();
    CHECK(runtime.scene.trigger_events().empty());
    runtime.world.get<sdk::TriggerVolume3D>(hazard)->enabled=true;
    runtime.step();
    CHECK(runtime.scene.trigger_events().size()==1);
    CHECK(same(runtime.scene.trigger_events()[0].trigger,hazard));
    CHECK(runtime.scene.trigger_events()[0].entered);
    // Re-categorising the entity inside is live, so it ends and restarts the overlaps without a
    // reload: the entity that walks out of the mask gets the same Exit as the one that walks out of
    // the volume.
    // Only the hazard is watching here: the door was moved away earlier, so one Exit follows.
    runtime.world.get<sdk::Collider3D>(player)->category=16;
    runtime.step();
    CHECK(runtime.scene.trigger_events().size()==1);
    CHECK(same(runtime.scene.trigger_events()[0].trigger,hazard));
    CHECK(!runtime.scene.trigger_events()[0].entered);
    CHECK(same(runtime.scene.trigger_events()[0].other,player));
    runtime.step();
    CHECK(runtime.scene.trigger_events().empty());
    runtime.world.get<sdk::Collider3D>(player)->category=1;
    runtime.step();
    CHECK(runtime.scene.trigger_events().size()==1);
    CHECK(same(runtime.scene.trigger_events()[0].trigger,hazard));
    CHECK(runtime.scene.trigger_events()[0].entered);
    // Losing or destroying the entity is a restructure the scene refuses to step over - the collider
    // it was tracking has to be released, which is a reload's job - so no event is invented for it.
    // That is why an Exit can name a handle the game has to recheck with World::alive.
    CHECK(runtime.world.destroy(player));
    runtime.time+=10;
    runtime.scene.update(runtime.time);
    CHECK(runtime.scene.stats().last_update_steps==0);
    CHECK(runtime.scene.stats().refresh_required);
    CHECK(runtime.scene.trigger_events().empty());
    // A scene with no TriggerVolume3D reports nothing at all. One 3D session is live per process, so
    // this is a second scene loaded into the same runtime rather than a second runtime.
    CHECK(runtime.scenes.load("plain.scene",runtime.error));
    CHECK(runtime.scene.stats().triggers==0);
    CHECK(runtime.scene.stats().colliders==0);
    runtime.step(3);
    CHECK(runtime.scene.trigger_events().empty());
  }
  void world_to_screen_and_pick_agree_on_where_an_entity_is() {
    const std::string aimed =
      "scene 1 Aim\nentity camera\n Transform3D y=1 z=4\n Camera3D far_plane=50\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity target\n Transform3D\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n";
    Runtime runtime;
    runtime.project.put("aim.scene",aimed);
    CHECK(runtime.scenes.load("aim.scene",runtime.error));
    const auto width=sdk::Renderer3D::screen_width();
    const auto height=sdk::Renderer3D::screen_height();
    sdk::ProjectPoint3D point;
    // The pairing every HUD pin needs: the scene's own camera with the screen it drew into, so a
    // guard-band build still lands the marker on the thing it labels.
    CHECK(runtime.scene.world_to_screen({0,0,0},point));
    CHECK(near(point.depth,4.0f,.0005f));
    CHECK(point.in_frame<=1.0f);
    CHECK(point.screen_x==width/2);
    CHECK(point.screen_x==int(point.x+.5f));
    CHECK(point.screen_y>=0&&point.screen_y<height);
    // Off to the side and above, the point slides out of frame without being mirrored; at the eye
    // plane and behind it there is no screen position at all.
    CHECK(runtime.scene.world_to_screen({8,1,0},point));
    CHECK(point.in_frame>1.0f);
    CHECK(runtime.scene.world_to_screen({0,6,0},point));
    CHECK(point.in_frame>1.0f);
    CHECK(!runtime.scene.world_to_screen({0,1,4},point));
    CHECK(!runtime.scene.world_to_screen({0,1,8},point));
    CHECK(!runtime.scene.world_to_screen({NAN,0,0},point));
    // Projecting the entity and then picking the pixel the marker was drawn at lands on that entity:
    // the round trip a lock-on reticle or a health bar depends on.
    CHECK(runtime.scene.world_to_screen({0,0,0},point));
    sdk::Camera3DValue camera;
    camera.position={0,1,4};camera.target={0,1,3};camera.up={0,1,0};camera.far_plane=50;
    sdk::ScenePick3D picked;
    sdk::Error3D error;
    CHECK(runtime.scene.pick(camera,float(point.screen_x),float(point.screen_y),width,height,picked,error));
    CHECK(entity_equal(picked.entity,runtime.world.find("target")));
    CHECK(picked.distance>0);
    // A view with no prepared scene cannot answer, so a marker cannot drift on stale numbers.
    Runtime empty;
    CHECK(!empty.scene.world_to_screen({0,0,0},point));
  }
  const std::string sun_light =
    "entity sun\n Transform3D\n Light3D intensity=1\n";
  const std::string rig_scene =
    "scene 1 View\nentity camera\n Transform3D z=-20\n Camera3D far_plane=50\n"
    " CameraRig3D target=@hero smoothing=0 eye_height=1.4\n"
    "entity hero\n Transform3D z=2\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    "entity other\n Transform3D x=8 z=2\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n" + sun_light;
  void camera_rig_aims_the_view_and_pulls_in_to_a_wall_without_any_game_code() {
    Runtime runtime;
    runtime.project.put("view.scene",rig_scene);
    CHECK(runtime.scenes.load("view.scene",runtime.error));
    const auto camera=runtime.world.find("camera");
    const auto hero=runtime.world.find("hero");
    auto *view=runtime.world.get<sdk::Transform3D>(camera);
    // The authored camera pose is replaced the first step: the rig, not the level, owns where the view
    // stands. smoothing=0 means it snaps, which is what a first-person view wants.
    CHECK(near(view->z,-20.0f,0.0f));
    runtime.step();
    CHECK(near(view->x,0.0f,.0005f));
    CHECK(near(view->y,1.4f,.0005f));
    CHECK(near(view->z,2.0f,.0005f));
    CHECK(near(view->rotation_w,1.0f,.0005f));
    CHECK(near(view->rotation_x,0.0f,.0005f));
    CHECK(near(view->rotation_y,0.0f,.0005f));
    // The character is not the thing that moved: a step where nothing else happened left it alone.
    CHECK(near(runtime.world.get<sdk::Transform3D>(hero)->z,2.0f,0.0f));
    // Yaw and pitch are live every frame, which is the whole point: a game writes input into the rig
    // rather than building a quaternion. The eye does not move in FirstPerson, only the aim.
    auto *rig=runtime.world.get<sdk::CameraRig3D>(camera);
    rig->yaw=90;
    rig->pitch=30;
    runtime.step();
    CHECK(near(view->z,2.0f,.0005f));
    CHECK(near(view->y,1.4f,.0005f));
    // The quaternion is yaw 90 about Y then pitch 30 about the camera's own X, by hand: half-angles
    // 45 and 15 give w=cos45*cos15=.683013, y=sin45*cos15=.683013, x=cos45*sin15=.183013 and
    // z=-sin45*sin15=-.183013. A level-driven view and a rig must agree to the last digit, or a HUD
    // marker computed from the camera lands off the thing it labels.
    CHECK(near(view->rotation_x,.183013f,.0005f));
    CHECK(near(view->rotation_y,.683013f,.0005f));
    CHECK(near(view->rotation_z,-.183013f,.0005f));
    CHECK(near(view->rotation_w,.683013f,.0005f));
    // The view follows the character wherever it goes, including a character driven by Motion3D.
    rig->yaw=0;rig->pitch=0;
    runtime.hero().z=6;
    runtime.step();
    CHECK(near(view->z,6.0f,.0005f));
    // A rig with smoothing eases rather than snapping: seeded on its first step, then closing part of
    // the gap, so a hand-off or a jolt does not whip the view across the level.
    rig->smoothing=12;
    runtime.hero().z=10;
    runtime.step();
    CHECK(view->z>6.0f&&view->z<10.0f);
    const auto eased=view->z;
    // 12/s over a 10 ms step closes 11.3% of the gap, so it takes the better part of a second to
    // settle. The approach is monotonic, which is what a follow camera must be.
    CHECK(view->z<7.0f);
    for(unsigned index=0;index<60;++index) runtime.step();
    CHECK(near(view->z,10.0f,.01f));
    CHECK(view->z>eased);
    // Handing the view to another character is a live edit, and it re-seeds rather than swinging the
    // eye the length of the level.
    rig->target=runtime.world.find("other");
    runtime.step();
    CHECK(near(view->x,8.0f,.0005f));
    CHECK(near(view->z,2.0f,.0005f));
    // Turning the orbit off leaves the camera exactly where the author put it, which is how a level
    // holds a fixed shot without deleting the component.
    rig->enabled=false;
    rig->smoothing=0;
    const auto parked=*view;
    runtime.hero().z=-4;
    runtime.step();
    runtime.step();
    CHECK(view->x==parked.x&&view->y==parked.y&&view->z==parked.z);
    // A crossed pitch window cannot be aimed at, so the poll refuses it and no step runs: the view
    // stays where it was rather than being driven by numbers that have no meaning.
    const auto held=*view;
    rig->min_pitch=40;
    rig->max_pitch=-40;
    runtime.time+=10;
    runtime.scene.update(runtime.time);
    CHECK(runtime.scene.stats().last_update_steps==0);
    CHECK(view->x==held.x&&view->y==held.y&&view->z==held.z);
  }
  void a_flat_camera_sees_the_same_from_any_distance() {
    Runtime runtime;
    runtime.project.put("flat.scene",
      "scene 1 Flat\nentity camera\n Transform3D z=6\n Camera3D far_plane=60 projection=1 view_height=8\n"
      "entity hero\n Transform3D x=-1\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      " Lod3D dist_1=20 dist_2=30 mesh_1=assets/tetra.mesh.json\n"
      "entity lamp\n Transform3D x=2 y=1 z=1\n Light3D kind=1 range=3\n LightBeam3D\n" + sun_light);
    CHECK(runtime.scenes.load("flat.scene",runtime.error));
    Frame frame;
    auto *view=runtime.world.get<sdk::Transform3D>(runtime.world.find("camera"));
    auto *lens=runtime.world.get<sdk::Camera3D>(runtime.world.find("camera"));
    const auto close=frame.capture(runtime.scene);
    CHECK(channels(close).red>0);
    view->z=40;
    CHECK(frame.capture(runtime.scene)==close);
    // A wider view shows everything smaller, and that is what chooses a simpler mesh.
    lens->view_height=40;
    const auto wide=frame.capture(runtime.scene);
    CHECK(wide!=close);
    runtime.world.get<sdk::Lod3D>(runtime.world.find("hero"))->dist_1=29;
    runtime.world.get<sdk::Lod3D>(runtime.world.find("hero"))->dist_2=50;
    lens->view_height=32;
    const auto before=frame.capture(runtime.scene);
    lens->view_height=40;
    CHECK(before!=wide && frame.capture(runtime.scene)==wide);
    sdk::Error3D error;
    lens->view_height=0;
    CHECK(!runtime.scene.render(frame.surface,error) && error!=sdk::Error3D::None);
    lens->view_height=8;
    CHECK(frame.capture(runtime.scene)!=wide);
  }

  // Every kind of effect layer shows, and as large from any distance.
  void a_flat_camera_sees_effects_the_same_from_any_distance() {
    for(const char *layer : {
          R"({"look":"soft","particles":{"rate":20,"lifetime_ms":[500,700],"speed":[1,1.5],"size":[0.2,0.3],"glow":1,"color":[255,120,40,255]}})",
          R"({"mesh":"assets/quad.mesh.json","show":{"color":[255,80,0,150]}})",
          R"({"mesh":"assets/quad.mesh.json","show":{"color":[255,80,0,255]}})",
          R"({"beam":{"length":1.5,"width":0.5,"end_width":0.8,"color":[255,255,255,200]}})",
          R"({"light":{"range":6,"strength":2,"color":[120,255,120,255]}})",
          R"({"light":{"kind":"spot","range":6,"strength":2,"angle":60,"direction":[0,0,-1],"color":[120,255,120,255]}})"}) {
      Runtime runtime;
      runtime.project.put("assets/show.vfx3d.json",std::string(R"({"name":"Show","duration_ms":1000,"loop":true,"layers":[)")+layer+"]}");
      const std::string bare_scene=
        "scene 1 Show\nentity camera\n Transform3D z=6\n Camera3D far_plane=60 projection=1 view_height=8\n"
        "entity wall\n Transform3D z=-2 scale_x=3 scale_y=3\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n";
      runtime.project.put("bare.scene",bare_scene);
      runtime.project.put("show.scene",bare_scene+"entity show\n Transform3D\n Vfx3D asset=assets/show.vfx3d.json\n");
      CHECK(runtime.scenes.load("show.scene",runtime.error));
      Frame frame;
      runtime.step(30);
      const auto camera=runtime.world.find("camera");
      const auto close=frame.capture(runtime.scene);
      runtime.world.get<sdk::Transform3D>(camera)->z=40;
      const auto distant=frame.capture(runtime.scene);
      CHECK(runtime.scenes.load("bare.scene",runtime.error));
      const auto bare=frame.capture(runtime.scene);
      size_t shown=0,different=0;
      for(size_t i=0;i<bare.size();++i) {
        shown+=close[i]!=bare[i];
        const auto apart=[&](int shift,int mask) { return std::abs((close[i]>>shift&mask)-(distant[i]>>shift&mask)); };
        // Where a cloud fades in front of something, the steps of the depth buffer may round the other way.
        different+=apart(0,31)>1 || apart(5,63)>1 || apart(11,31)>1;
      }
      if(shown<=bare.size()/500 || different) std::fprintf(stderr,"%s: %zu shown, %zu different\n",layer,shown,different);
      CHECK(shown>bare.size()/500 && different==0);
    }
  }

  // No single place to look through a door from, so every room in view is drawn.
  void a_flat_camera_sees_into_every_room_in_view() {
    Runtime runtime;
    runtime.project.put("rooms.scene",
      "scene 1 Rooms\nentity camera\n Transform3D z=8\n Camera3D far_plane=60 projection=1 view_height=10\n"
      "entity room_a\n Transform3D z=6\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity room_b\n Transform3D z=-2\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity room_c\n Transform3D x=40 z=-2\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity door\n Transform3D z=1.5\n Portal3D zone_a=@room_a zone_b=@room_b width=2 height=2 open=false\n"
      "entity wall\n Transform3D z=3\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n");
    CHECK(runtime.scenes.load("rooms.scene",runtime.error));
    Frame frame;
    frame.capture(runtime.scene);
    CHECK(runtime.scene.zone_visible(runtime.world.find("room_a")) && runtime.scene.zone_visible(runtime.world.find("room_b")));
    CHECK(!runtime.scene.zone_visible(runtime.world.find("room_c")));
  }

  // On the screen, which a guard band crops from a larger picture and an output scale enlarges, the level moves by
  // whole rendered pixels and keeps its shape; the character it follows does not move at all.
  void a_flat_camera_moves_in_whole_pixels_and_keeps_the_character_steady() {
    const std::string quad=" MeshRenderer3D mesh=assets/quad.mesh.json lighting=0 material=assets/";
    const std::string hero="entity hero\n Transform3D scale_x=.25 scale_y=.25\n"+quad+"red.material.json\n"
      "entity post\n Transform3D x=1.5 y=1 z=-1 scale_x=.25 scale_y=.25\n"+quad+"green.material.json\n"+sun_light;
    const std::string lens=" Camera3D far_plane=50 projection=1 view_height=7.5\n";
    const std::string scenes[]={
      "scene 1 Rig\nentity camera\n Transform3D\n"+lens+" CameraRig3D target=@hero smoothing=0 eye_height=0 mode=1 orbit_distance=5\n"+hero,
      "scene 1 Carried\n"+hero+"entity pivot\n Transform3D\n Parent3D parent=@hero\n"
        "entity camera\n Transform3D z=20\n Parent3D parent=@pivot\n"+lens};
    const int width=sdk::Renderer3D::screen_width(),height=sdk::Renderer3D::screen_height(),scale=sdk::Renderer3D::output_scale();
    const float metre=float(height)/7.5f;
    for(const auto &source:scenes) {
      Runtime runtime;
      runtime.project.put("steady.scene",source);
      CHECK(runtime.scenes.load("steady.scene",runtime.error));
      std::vector<uint16_t> pixels(size_t(width)*size_t(height));
      blit::Surface screen(reinterpret_cast<uint8_t *>(pixels.data()),blit::PixelFormat::RGB565,blit::Size(width,height));
      sdk::Error3D error;
      runtime.step();
      std::vector<size_t> hero_at,post_at;
      size_t moved=0;
      for(unsigned index=0;index<60;++index) {
        CHECK(runtime.scene.render(screen,error));
        std::vector<size_t> red,green;
        for(size_t i=0;i<pixels.size();++i) {
          if(pixels[i]&31) red.push_back(i);
          else if(pixels[i]>>5&63) green.push_back(i);
        }
        // Half a metre wide and high, with the character in the middle of the screen.
        const auto column=[&](size_t at) { return int(at%size_t(width)); };
        const auto row=[&](size_t at) { return int(at/size_t(width)); };
        const int side=int(std::lround(metre*.5f));
        CHECK(red.size()==size_t(side)*size_t(side) && green.size()==red.size());
        CHECK(column(red.front())==(width-side)/2 && column(red.back())==(width+side)/2-1);
        CHECK(row(red.front())==(height-side)/2 && row(red.back())==(height+side)/2-1);
        // The projection that labels are placed with agrees with the picture.
        sdk::ProjectPoint3D corner;
        CHECK(runtime.scene.world_to_screen({1.25f,1.25f,-1},corner));
        CHECK(near(corner.x,float(column(green.front())),.01f) && near(corner.y,float(row(green.front())),.01f));
        if(index) {
          CHECK(red==hero_at && green.size()==post_at.size());
          const size_t left=post_at[0]-green[0];
          CHECK(left==0 || left==size_t(scale));
          for(size_t i=0;i<green.size();++i) CHECK(post_at[i]-green[i]==left);
          moved+=left!=0;
        }
        hero_at=red;
        post_at=green;
        runtime.hero().x+=.0071f;
        runtime.step();
      }
      CHECK(near(float(moved),60*.0071f*metre/float(scale),1.01f));
      const auto allocations=test_support::allocations;
      CHECK(runtime.scene.render(screen,error) && test_support::allocations==allocations);
    }
  }

  void third_person_camera_rig_pulls_in_to_a_wall_and_refuses_bad_authoring() {
    const std::string orbit =
      "scene 1 Orbit\nentity camera\n Transform3D\n Camera3D far_plane=50\n"
      " CameraRig3D target=@hero smoothing=0 eye_height=1.4 mode=1 orbit_distance=3.5\n"
      "entity hero\n Transform3D z=2\n Collider3D size_x=.6 size_y=1.6 size_z=.6\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      "entity wall\n Transform3D z=8\n Collider3D size_x=6 size_y=3 size_z=1\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n" + sun_light;
    Runtime third;
    third.project.put("orbit.scene",orbit);
    CHECK(third.scenes.load("orbit.scene",third.error));
    auto *orbit_view=third.world.get<sdk::Transform3D>(third.world.find("camera"));
    third.step();
    // Nothing in the way: the eye sits orbit_distance behind, along +Z for a view looking down -Z.
    CHECK(near(orbit_view->z,5.5f,.0005f));
    CHECK(near(orbit_view->y,1.4f,.0005f));
    CHECK(near(orbit_view->rotation_w,1.0f,.0005f));
    // Move the wall into the orbit: its near face lands at z=2.5, so the grown face at z=2.3 is met
    // 0.3 from the focus and the eye is held there, .2 clear of the surface.
    auto *wall_pose=third.world.get<sdk::Transform3D>(third.world.find("wall"));
    wall_pose->z=3.0f;
    third.step();
    CHECK(near(orbit_view->z,2.3f,.0005f));
    // A flat camera sees the same from its full distance, and a wall would only cut more of it away.
    auto *lens=third.world.get<sdk::Camera3D>(third.world.find("camera"));
    lens->projection=sdk::Projection3D::Flat;
    third.step();
    CHECK(near(orbit_view->z,5.5f,.0005f));
    lens->projection=sdk::Projection3D::Perspective;
    // The character it follows is not a wall to its own camera, and neither is the camera's entity.
    wall_pose->z=-8;
    third.step();
    CHECK(near(orbit_view->z,5.5f,.0005f));
    // A rig with no Camera3D on the entity has no view to hold, and a target with no Transform3D has
    // no place to stand, so both are refused at load rather than ignored.
    const std::string no_view =
      "scene 1 Bad\nentity prop\n Transform3D\n CameraRig3D target=@hero\n"
      "entity hero\n Transform3D\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n" + sun_light;
    third.project.put("bad.scene",no_view);
    CHECK(!third.scenes.load("bad.scene",third.error));
    CHECK(std::strstr(third.error.message,"CameraRig3D requires a Camera3D")!=nullptr);
    const std::string bad_target =
      "scene 1 Bad\nentity camera\n Transform3D\n Camera3D\n CameraRig3D target=@prop\n"
      "entity prop\n" + sun_light;
    third.project.put("bad2.scene",bad_target);
    CHECK(!third.scenes.load("bad2.scene",third.error));
    CHECK(std::strstr(third.error.message,"CameraRig3D target needs a Transform3D entity")!=nullptr);
    // A refused load leaves the level that was drawing unchanged, so a bad authoring pass cannot blank
    // the screen.
    CHECK(third.scenes.load("orbit.scene",third.error));
    third.step();
    CHECK(near(third.world.get<sdk::Transform3D>(third.world.find("camera"))->z,5.5f,.0005f));
  }
  void spatial_query_inputs_are_refused_before_they_can_guess() {
    Runtime runtime;
    runtime.project.put("queries.scene",query_scene);
    CHECK(runtime.scenes.load("queries.scene",runtime.error));
    sdk::SceneQueryHit3D hit;
    hit.distance=7;
    CHECK(!runtime.scene.sphere_cast_3d({0,0,0},{1,0,0},-1,0,UINT32_MAX,hit));
    CHECK(!runtime.scene.sphere_cast_3d({0,0,0},{1,0,0},50,-1,UINT32_MAX,hit));
    CHECK(!runtime.scene.sphere_cast_3d({NAN,0,0},{1,0,0},50,0,UINT32_MAX,hit));
    CHECK(near(hit.distance,7.0f,0.0f));
    CHECK(runtime.scene.stats().colliders==6);
  }
  // A skinned quad 2 m wide standing at z=0, whose left half is weighted to bone 1 and right half
  // to bone 2. The normals point at the camera at z=5, and both halves stay lit in every pose the
  // tests below key, so a lit-pixel count is a real read of what was drawn rather than a guess.
  constexpr const char *skinned_mesh_json =
    "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[-1,1,0,0,0,1,0,0],"
    "[1,1,0,0,0,1,1,0],[1,-1,0,0,0,1,1,1]],"
    "\"colors\":[[255,0,0],[255,0,0],[96,0,0],[96,0,0]],"
    "\"skin\":[[1,255,1,0],[1,255,1,0],[2,255,2,0],[2,255,2,0]],"
    "\"primitives\":[{\"indices\":[1,2,0,2,3,0]}]}";
  // Three bones at the origin with identity binds, plus a walk clip that slides the right half of
  // the mesh 1 m toward the camera over 0.2 s, holds it to 0.3 s, then slides it back to the rest
  // pose by 0.8 s; and an idle clip that lifts the left half. Bone 2 is keyed by walk and bone 1 by
  // idle, so switching clip moves a different half of the mesh. The held window is what makes a
  // pose reached by two different clock routes comparable byte for byte: interpolating between two
  // identical key poses cannot be shifted by accumulated float error in the clip time.
  constexpr const char *skeleton_json =
    "{\"version\":1,\"bones\":[{\"name\":\"hips\"},{\"name\":\"leg_l\",\"parent\":0},"
    "{\"name\":\"leg_r\",\"parent\":0}]}";
  constexpr const char *animation_json =
    "{\"version\":1,\"clips\":["
    "{\"name\":\"walk\",\"duration\":1,\"tracks\":[{\"bone\":2,\"keys\":["
      "[0, 0,0,0, 0,0,0,1, 1,1,1],[0.2, 0,0,1, 0,0,0,1, 1,1,1],"
      "[0.3, 0,0,1, 0,0,0,1, 1,1,1],[0.8, 0,0,0, 0,0,0,1, 1,1,1],"
      "[1, 0,0,0, 0,0,0,1, 1,1,1]]}]},"
    "{\"name\":\"idle\",\"duration\":1,\"tracks\":[{\"bone\":1,\"keys\":["
      "[0, 0,0,0, 0,0,0,1, 1,1,1],[1, 0,1,0, 0,0,0,1, 1,1,1]]}]}]}";

  // A 0.5 m square facing the camera (+Z normals), centred on x and standing at z, so the
  // camera at z=5 sees it head on. Same footprint at every level: only which mesh is drawn
  // differs, so a frame difference or a pick distance cannot be explained by size or pose.
  std::string quad_mesh(float centre_x, float centre_z) {
    const auto x0 = std::to_string(centre_x - .25f), x1 = std::to_string(centre_x + .25f);
    const auto y0 = std::to_string(-.25f), y1 = std::to_string(.25f), z = std::to_string(centre_z);
    return "{\"version\":1,\"vertices\":[["+x0+","+y0+","+z+",0,0,1,0,1],["+x1+","+y0+","+z+
           ",0,0,1,1,1],["+x1+","+y1+","+z+",0,0,1,1,0],["+x0+","+y1+","+z+",0,0,1,0,0]],"+
           "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}";
  }

  void lod3d_levels_are_prepared_at_load_and_swap_without_reading_or_allocating() {
    // Two quads: the authored one 0.5 m wide at z=0, and a cheaper one the same size at z=2,
    // two metres nearer the camera. Only the mesh changes when a swap point moves, so a
    // different frame plus a pick that lands two metres nearer proves the level swapped -
    // and proves it swapped to the mesh the component named, not to something else.
    const std::string near_mesh = quad_mesh(0, 0), far_mesh = quad_mesh(0, 2), back_mesh = quad_mesh(0, -2);
    const std::string scene_body =
      "scene 1 Lod\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/near.mesh.json\n"
      " Lod3D dist_1=10 dist_2=30 mesh_1=assets/far.mesh.json\n";
    Runtime runtime;
    runtime.project.put("assets/near.mesh.json", near_mesh);
    runtime.project.put("assets/far.mesh.json", far_mesh);
    runtime.project.put("assets/back.mesh.json", back_mesh);
    runtime.project.put("lod.scene", scene_body);
    CHECK(runtime.scenes.load("lod.scene", runtime.error));
    Frame frame;
    sdk::ScenePick3D hit;
    sdk::Error3D failure;
    const auto width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    // 5 metres from a swap point at 10: the authored mesh is drawn and picking stops at it.
    const auto fine = frame.capture(runtime.scene);
    CHECK(lit_between(fine, 0, width - 1) > 0);
    CHECK(runtime.scene.pick(navigation(runtime), float(width) / 2, float(height) / 2, width, height, hit, failure));
    CHECK(hit.distance > 4.9f && hit.distance < 5.1f);
    // Pull the swap point past the camera's distance: the cheaper mesh takes over, and a pick
    // follows it, so a hit lands where the player can actually see geometry.
    auto *lod = runtime.world.get<sdk::Lod3D>(runtime.world.find("hero"));
    CHECK(lod && lod->dist_1 == 10 && lod->dist_2 == 30);
    const auto reads = runtime.assets->stats().read_count;
    const auto decodes = runtime.assets->stats().decode_count;
    const auto allocations = test_support::allocations;
    lod->dist_1 = 3;
    runtime.step();
    CHECK(test_support::allocations == allocations);
    const auto coarse = frame.capture(runtime.scene);
    CHECK(coarse != fine);
    CHECK(runtime.scene.pick(navigation(runtime), float(width) / 2, float(height) / 2, width, height, hit, failure));
    CHECK(hit.distance > 2.9f && hit.distance < 3.1f);
    // Swapping either way reads no file and allocates nothing: the meshes were prepared with
    // the scene, which is the whole point of preparing them there. The captures stay outside
    // the counted window, because capture returns a pixel vector of its own.
    lod->dist_1 = 10;
    runtime.step();
    CHECK(frame.capture(runtime.scene) == fine);
    lod->dist_1 = 3;
    CHECK(frame.capture(runtime.scene) == coarse);
    CHECK(runtime.assets->stats().read_count == reads);
    CHECK(runtime.assets->stats().decode_count == decodes);
    const auto swap_allocations = test_support::allocations;
    lod->dist_1 = 10;
    runtime.step();
    lod->dist_1 = 3;
    runtime.step();
    CHECK(test_support::allocations == swap_allocations);
    CHECK(frame.capture(runtime.scene) == coarse);
    // Which level is drawn, proven on pixels rather than on distance: three level meshes cover
    // the left, middle and right thirds of the screen, so the third that is lit is the level.
    runtime.project.put("thirds.scene",
      "scene 1 Thirds\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/left.mesh.json\n"
      " Lod3D dist_1=3 dist_2=30 mesh_1=assets/middle.mesh.json mesh_2=assets/right.mesh.json\n");
    runtime.project.put("assets/left.mesh.json", quad_mesh(-2, 0));
    runtime.project.put("assets/middle.mesh.json", quad_mesh(0, 0));
    runtime.project.put("assets/right.mesh.json", quad_mesh(2, 0));
    CHECK(runtime.scenes.load("thirds.scene", runtime.error));
    const auto first = width / 3, second = (width * 2) / 3;
    auto level_of = [&](const std::vector<uint16_t> &pixels) {
      const auto left = lit_between(pixels, 0, first - 1);
      const auto middle = lit_between(pixels, first, second - 1);
      const auto right = lit_between(pixels, second, width - 1);
      return middle > 0 && !left && !right ? 1 : right > 0 && !left && !middle ? 2 : left > 0 && !middle && !right ? 0 : -1;
    };
    CHECK(level_of(frame.capture(runtime.scene)) == 1);
    lod = runtime.world.get<sdk::Lod3D>(runtime.world.find("hero"));
    lod->dist_2 = 4;
    CHECK(level_of(frame.capture(runtime.scene)) == 2);
    // Both swap points move together, because an unordered pair that names two meshes is the
    // authoring error the validator refuses, not a state the scene has to tolerate.
    lod->dist_1 = 20;
    lod->dist_2 = 30;
    CHECK(level_of(frame.capture(runtime.scene)) == 0);
    lod->dist_1 = 3;
    lod->dist_2 = 4;
    CHECK(level_of(frame.capture(runtime.scene)) == 2);
    // Reordering the swap points is refused live, for the same reason it is refused authored.
    lod->dist_1 = 40;
    CHECK(!runtime.scene.render(frame.surface, failure));
    CHECK(std::strstr(runtime.scene.last_error().message, "not be closer"));
    lod->dist_1 = 3;
  }

  // Levels are instances, so they are accounted for the way every other draw is, and a level
  // that would draw what the level below already draws is not created at all. Both facts are
  // proved through the draw budget: a scene that needs one draw loads, one that needs two does
  // not, and the single-draw frame is the same at every distance.
  void lod3d_levels_share_the_scene_draw_budget() {
    const std::string near_mesh = quad_mesh(0, 0), far_mesh = quad_mesh(0, 2);
    sdk::Scene3DConfig single = config();
    single.max_draws = 1;
    // No Lod3D at all, as the control for what one draw buys.
    std::vector<uint16_t> plain;
    {
      Runtime control(single);
      control.project.put("assets/near.mesh.json", near_mesh);
      control.project.put("plain.scene",
        "scene 1 Plain\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
        "entity sun\n Transform3D\n Light3D intensity=1\n"
        "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/near.mesh.json\n");
      CHECK(control.scenes.load("plain.scene", control.error));
      Frame frame;
      plain = frame.capture(control.scene);
      CHECK(lit_between(plain, 0, sdk::Renderer3D::render_width() - 1) > 0);
    }
    // A level that names the mesh the level below already draws is dropped at prepare rather
    // than uploaded twice to draw the same thing, so this scene still needs one draw.
    {
      Runtime same(single);
      same.project.put("assets/near.mesh.json", near_mesh);
      same.project.put("lod.scene",
        "scene 1 Same\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
        "entity sun\n Transform3D\n Light3D intensity=1\n"
        "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/near.mesh.json\n"
        " Lod3D dist_1=3 mesh_1=assets/near.mesh.json\n");
      CHECK(same.scenes.load("lod.scene", same.error));
      Frame frame;
      CHECK(frame.capture(same.scene) == plain);
      auto *lod = same.world.get<sdk::Lod3D>(same.world.find("hero"));
      lod->dist_1 = 40;
      CHECK(frame.capture(same.scene) == plain);
    }
    // A level that does name another mesh is a second instance and spends a second draw.
    {
      Runtime small(single);
      small.project.put("assets/near.mesh.json", near_mesh);
      small.project.put("assets/far.mesh.json", far_mesh);
      small.project.put("lod.scene",
        "scene 1 Lod\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
        "entity sun\n Transform3D\n Light3D intensity=1\n"
        "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/near.mesh.json\n"
        " Lod3D dist_1=3 mesh_1=assets/far.mesh.json\n");
      CHECK(!small.scenes.load("lod.scene", small.error));
      CHECK(std::strstr(small.error.message, "draw budget"));
    }
    // A missing level mesh fails the load instead of leaving the player a hole at forty metres.
    {
      Runtime missing;
      missing.project.put("assets/near.mesh.json", near_mesh);
      missing.project.put("lod.scene",
        "scene 1 Missing\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
        "entity sun\n Transform3D\n Light3D intensity=1\n"
        "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/near.mesh.json\n"
        " Lod3D mesh_1=assets/nope.mesh.json\n");
      CHECK(!missing.scenes.load("lod.scene", missing.error));
    }
  }

  // A validator has to refuse an authored value the scene cannot swap between, and the scene
  // has to refuse a component with no mesh to be a level of.
  // Animator3D moves the mesh the renderer already draws: the pose the clip names at time 0 is on
  // screen before the scene is stepped at all, the clip plays off the simulation clock, speed,
  // direction, loop and enabled are read live, and the whole pass allocates nothing because prepare
  // sized every buffer. Walk holds its fully forward pose across the 0.2 s to 0.3 s window, so a
  // pose reached by two different clock routes is comparable byte for byte.
  void animator3d_skinned_mesh_poses_off_the_simulation_clock_without_allocating() {
    Runtime runtime;
    runtime.project.put("assets/actor.mesh.json", skinned_mesh_json);
    runtime.project.put("assets/actor.skel.json", skeleton_json);
    runtime.project.put("assets/actor.anim3d.json", animation_json);
    const std::string actor =
      "scene 1 Actor\nentity hero\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json material=assets/red.material.json vertex_colors=true\n"
      " Animator3D skeleton=assets/actor.skel.json animations=assets/actor.anim3d.json clip=walk\n";
    runtime.project.put("actor.scene", actor + camera_light);
    if(!runtime.scenes.load("actor.scene", runtime.error))
      std::fprintf(stderr, "actor load: %s:%u: %s\n", runtime.error.file, runtime.error.line, runtime.error.message);
    CHECK(runtime.scenes.load("actor.scene", runtime.error));
    Frame frame;
    const auto width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    // The box of lit pixels. A pose that moves a vertex in z shows as a wider column span, a pose
    // that lifts one edge as a taller one, so the assertions are about geometry that moved and not
    // about how it was shaded.
    const auto box = [width, height](const std::vector<uint16_t> &pixels) {
      unsigned left = width, right = 0, top = height, bottom = 0;
      for(unsigned column = 0; column < width; ++column)
        for(unsigned row = 0; row < height; ++row)
          if(pixels[size_t(row) * width + column]) {
            left = std::min(left, column); right = std::max(right, column);
            top = std::min(top, row); bottom = std::max(bottom, row);
          }
      return std::array{left, right, top, bottom};
    };
    // Prepare wrote the pose time 0 names, so the character is already posed on the very first
    // frame: a scene that is loaded but never stepped still has to draw something.
    const auto rest = frame.capture(runtime.scene);
    CHECK(runtime.scene.stats().skinned_vertices == 4);
    CHECK(lit_between(rest, 0, width - 1) > 0);
    auto *animator = runtime.world.get<sdk::Animator3D>(runtime.world.find("hero"));
    CHECK(animator && std::strcmp(animator->clip, "walk") == 0);
    // render() alone never advances a clip: the clock belongs to update().
    CHECK(frame.capture(runtime.scene) == rest);
    // 25 steps of 10 ms is 0.25 s, inside the window where walk holds its fully forward pose, so
    // the right half of the mesh stands 1 m nearer the camera.
    runtime.step(25);
    const auto swung = frame.capture(runtime.scene);
    CHECK(swung != rest);
    // The blend moved only the half weighted to bone 2: the outline's left edge is exactly where it
    // was, its right edge reaches further right, and the nearer half also covers more rows.
    CHECK(box(swung)[0] == box(rest)[0]);
    CHECK(box(swung)[1] > box(rest)[1]);
    CHECK(box(swung)[2] < box(rest)[2] && box(swung)[3] > box(rest)[3]);
    CHECK(runtime.scene.stats().skinned_vertices == 4);
    // One step on and the held window is behind it, so the pose changes again.
    runtime.step(15);
    CHECK(frame.capture(runtime.scene) != swung);
    // 0.9 s is past the last key: walk's tail keys both hold the rest pose, so the character is
    // back where it started.
    runtime.step(50);
    CHECK(frame.capture(runtime.scene) == rest);
    // Rewinding plays the clip backwards. 0.9 s back 65 steps is 0.25 s - the same pose the forward
    // pass reached there, which also proves the sampler's scan hints were repointed when the clock
    // ran backwards instead of being left pointing past the end.
    animator->speed = -1;
    runtime.step(65);
    CHECK(frame.capture(runtime.scene) == swung);
    animator->speed = 1;
    // A looping clip that runs off the end wraps: 0.25 s plus 0.75 s is exactly the clip length, so
    // the wrapped time is 0 and the rest pose is on screen.
    runtime.step(75);
    CHECK(frame.capture(runtime.scene) == rest);
    // A non-looping clip holds at its end instead of wrapping or running off.
    animator->loop = false;
    runtime.step(120);
    const auto held = frame.capture(runtime.scene);
    CHECK(held == rest);
    runtime.step(100);
    CHECK(frame.capture(runtime.scene) == held);
    CHECK(runtime.scene.stats().skinned_vertices == 0);
    // Pause, live and free: speed 0 advances nothing, so a frozen character stops paying its
    // skinning bill rather than paying its full price to stand still, and it keeps drawing the
    // pose it was given. enabled=false stops the pass outright the same way.
    animator->loop = true;
    animator->speed = 0;
    runtime.step(30);
    CHECK(frame.capture(runtime.scene) == rest);
    CHECK(runtime.scene.stats().skinned_vertices == 0);
    animator->speed = 1;
    animator->enabled = false;
    runtime.step(40);
    CHECK(frame.capture(runtime.scene) == rest);
    CHECK(runtime.scene.stats().skinned_vertices == 0);
    animator->enabled = true;
    runtime.step(2);
    // Several steps between two frames cost one skinning pass, paid by the frame that shows them.
    CHECK(runtime.scene.stats().skinned_vertices == 0);
    CHECK(frame.capture(runtime.scene) != rest);
    CHECK(runtime.scene.stats().skinned_vertices == 4);
    // Switching clip restarts that clip's clock and moves the other half of the mesh: idle keys
    // bone 1, the left edge, and lifts it, so the outline grows upward while its columns stay put.
    std::strcpy(animator->clip, "idle");
    runtime.step(50);
    const auto idled = frame.capture(runtime.scene);
    CHECK(idled != rest);
    CHECK(box(idled)[2] < box(rest)[2]);
    CHECK(box(idled)[0] == box(rest)[0] && box(idled)[1] == box(rest)[1]);
    // A name the file does not have is refused live, and the rig keeps playing what it was rather
    // than going quiet on the way to reporting the mistake.
    const auto before_failure = frame.capture(runtime.scene);
    std::strcpy(animator->clip, "missing");
    sdk::Error3D failure;
    CHECK(!runtime.scene.render(frame.surface, failure) && failure == sdk::Error3D::InvalidTransform);
    CHECK(std::strstr(runtime.scene.last_error().message, "clips in the named"));
    // Naming walk again while the clip edit is refused does not disturb idle; correcting the name
    // resumes it, so a misnamed clip never silences a character.
    std::strcpy(animator->clip, "idle");
    runtime.step(25);
    CHECK(frame.capture(runtime.scene) != before_failure);
    // An empty clip holds the rest pose, and holding it costs nothing after the first write: the
    // pose never changes, so the guard skips the palette, the blend and the rewrite every step.
    std::strcpy(animator->clip, "");
    runtime.step(1);
    const auto held_rest = frame.capture(runtime.scene);
    CHECK(lit_between(held_rest, 0, width - 1) > 0);
    runtime.step(20);
    CHECK(runtime.scene.stats().skinned_vertices == 0);
    CHECK(frame.capture(runtime.scene) == held_rest);
    // A skinned mesh drawn as authored - same vertices, same pose, no rig at all - produces those
    // exact pixels. This is the row every skinned mesh has to agree with at rest.
    runtime.project.put("plain.scene",
      "scene 1 Plain\nentity hero\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json material=assets/red.material.json vertex_colors=true\n" + camera_light);
    CHECK(runtime.scenes.load("plain.scene", runtime.error));
    CHECK(runtime.scene.stats().skinned_vertices == 0);
    CHECK(frame.capture(runtime.scene) == held_rest);
    // Live edits read no file and allocate nothing: every clip in the named .anim3d.json had its
    // key times flattened at prepare, and switching between them is a pointer swap plus a hint
    // reset. Captures stay outside the counted window because each returns a pixel vector.
    runtime.project.put("actor.scene", actor + camera_light);
    CHECK(runtime.scenes.load("actor.scene", runtime.error));
    animator = runtime.world.get<sdk::Animator3D>(runtime.world.find("hero"));
    const auto reads = runtime.assets->stats().read_count;
    const auto allocations = test_support::allocations;
    std::strcpy(animator->clip, "idle");
    runtime.step(30);
    std::strcpy(animator->clip, "");
    runtime.step(10);
    std::strcpy(animator->clip, "walk");
    runtime.step(40);
    animator->speed = 3;
    runtime.step(10);
    animator->speed = -2;
    runtime.step(10);
    animator->speed = 1;
    animator->loop = false;
    runtime.step(60);
    animator->enabled = false;
    runtime.step(10);
    animator->enabled = true;
    runtime.step(10);
    animator->speed = 1;
    animator->loop = true;
    runtime.step(25);
    CHECK(runtime.scene.render(frame.surface, failure));
    CHECK(runtime.scene.stats().skinned_vertices == 4);
    CHECK(test_support::allocations == allocations);
    CHECK(runtime.assets->stats().read_count == reads);
    // Wrapping back into the held window draws the frame this rig drew before the scene was
    // reloaded: a pose is a function of the clip and its time, not of which rig computed it.
    CHECK(frame.capture(runtime.scene) == swung);
    // Destroying the entity that carries a rig is a reload, not a silent release of the meshes its
    // draws still point at.
    runtime.world.destroy(runtime.world.find("hero"));
    CHECK(!runtime.scene.render(frame.surface, failure));
    CHECK(std::strstr(runtime.scene.last_error().message, "prepared rig"));
  }

  struct LitBox { unsigned left, right, top, bottom; };
  LitBox lit_box(const std::vector<uint16_t> &pixels, unsigned first_column = 0) {
    const unsigned width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    LitBox box{width, 0, height, 0};
    for(unsigned row = 0; row < height; ++row)
      for(unsigned column = first_column; column < width; ++column)
        if(pixels[size_t(row) * width + column]) {
          box.left = std::min(box.left, column); box.right = std::max(box.right, column);
          box.top = std::min(box.top, row); box.bottom = std::max(box.bottom, row);
        }
    return box;
  }

  std::vector<uint16_t> recorded_frame(Runtime &runtime, Frame &frame) {
    sdk::ScenePacket3D packet;
    sdk::Error3D error;
    CHECK(runtime.scene.record(packet, error) && runtime.scene.execute(packet, frame.surface, nullptr, error));
    return {frame.storage.begin() + Frame::guards, frame.storage.end() - Frame::guards};
  }
  void open_actor(Runtime &runtime, const std::string &animator, const std::string &mesh = "") {
    runtime.project.put("assets/actor.mesh.json", skinned_mesh_json);
    runtime.project.put("assets/actor.skel.json", skeleton_json);
    runtime.project.put("assets/actor.anim3d.json", animation_json);
    runtime.project.put("actor.scene",
      "scene 1 Actor\nentity hero\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json material=assets/red.material.json" + mesh + "\n"
      " Animator3D skeleton=assets/actor.skel.json animations=assets/actor.anim3d.json" + animator + "\n" + camera_light);
    runtime.scenes.load("actor.scene", runtime.error);
  }

  // The maths of a fade is checked with the skeleton. Here the component has to start, interrupt and
  // finish one, and the picture must not jump where a clip changes.
  void animator3d_fades_between_clips_without_a_jump_or_an_allocation() {
    std::vector<uint16_t> cut;
    {
      Runtime plain;
      open_actor(plain, " clip=walk");
      plain.step(25);
      std::strcpy(plain.world.get<sdk::Animator3D>(plain.world.find("hero"))->clip, "idle");
      plain.step(40);
      Frame frame;
      cut = frame.capture(plain.scene);
    }
    Runtime runtime;
    open_actor(runtime, " clip=walk fade_seconds=0.2");
    Frame frame;
    auto *animator = runtime.world.get<sdk::Animator3D>(runtime.world.find("hero"));
    CHECK(animator && animator->fade_seconds == .2f);
    const auto hero = runtime.world.find("hero");
    sdk::AnimationState3D state;
    CHECK(runtime.scene.animation_state(hero, state) && state.body.playing && !state.body.fading && !state.upper.playing);
    runtime.step(25);
    const auto walking = frame.capture(runtime.scene);
    std::strcpy(animator->clip, "idle");
    CHECK(frame.capture(runtime.scene) == walking);
    runtime.step(10);
    const auto halfway = frame.capture(runtime.scene);
    CHECK(halfway != walking && recorded_frame(runtime, frame) == halfway);
    CHECK(runtime.scene.animation_state(hero, state) && state.body.fading && near(state.body.time, .1f, 1e-4f));
    runtime.step(30);
    // The fade is over, so the pose is the clip's alone and the clock ran from the change on.
    CHECK(frame.capture(runtime.scene) == cut);
    // Interrupted twice, once before any time has gone by: the picture carries on from where it is.
    std::strcpy(animator->clip, "walk");
    runtime.step(7);
    const auto between = frame.capture(runtime.scene);
    std::strcpy(animator->clip, "idle");
    CHECK(frame.capture(runtime.scene) == between);
    std::strcpy(animator->clip, "walk");
    CHECK(frame.capture(runtime.scene) == between);
    // A paused character's fade waits with it.
    animator->enabled = false;
    runtime.step(30);
    CHECK(frame.capture(runtime.scene) == between);
    animator->enabled = true;
    sdk::Error3D error;
    const auto allocations = test_support::allocations;
    for(unsigned change = 0; change < 6; ++change) {
      std::strcpy(animator->clip, change & 1 ? "walk" : change & 2 ? "" : "idle");
      runtime.step(8);
      CHECK(runtime.scene.render(frame.surface, error));
    }
    CHECK(runtime.scene.restart_animation(hero));
    runtime.step(5);
    CHECK(test_support::allocations == allocations);
    CHECK(runtime.scene.animation_state(hero, state) && near(state.body.time, .05f, 1e-4f));
  }

  // A suit of armour mirrors by the pose it is drawn in, also between two clips.
  void metal_follows_a_fading_animation() {
    const auto play = [](Runtime &runtime, unsigned steps) {
      runtime.step(25);
      std::strcpy(runtime.world.get<sdk::Animator3D>(runtime.world.find("hero"))->clip, "idle");
      runtime.step(steps);
    };
    std::vector<uint16_t> cut;
    {
      Runtime plain;
      open_actor(plain, " clip=walk", " reflection=2");
      play(plain, 40);
      Frame frame;
      cut = frame.capture(plain.scene);
    }
    Runtime runtime;
    open_actor(runtime, " clip=walk fade_seconds=0.2", " reflection=2");
    Frame frame;
    play(runtime, 10);
    const auto halfway = frame.capture(runtime.scene);
    CHECK(halfway != cut && recorded_frame(runtime, frame) == halfway);
    auto *mesh = runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("hero"));
    mesh->reflection = sdk::ReflectionLook3D::None;
    CHECK(frame.capture(runtime.scene) != halfway);
    mesh->reflection = sdk::ReflectionLook3D::Chrome;
    sdk::Error3D error;
    const auto allocations = test_support::allocations;
    for(unsigned i = 0; i < 30; ++i) {
      runtime.step();
      CHECK(runtime.scene.render(frame.surface, error));
    }
    CHECK(test_support::allocations == allocations);
    CHECK(frame.capture(runtime.scene) == cut);
  }

  void animator3d_plays_an_upper_body_clip_over_the_body() {
    std::vector<uint16_t> walking;
    {
      Runtime plain;
      open_actor(plain, " clip=walk");
      plain.step(25);
      Frame frame;
      walking = frame.capture(plain.scene);
    }
    {
      // Nothing of a layer shows while only its bone is chosen.
      Runtime waiting;
      open_actor(waiting, " clip=walk upper_bone=leg_l");
      waiting.step(25);
      Frame frame;
      CHECK(frame.capture(waiting.scene) == walking);
    }
    Runtime runtime;
    open_actor(runtime, " clip=walk upper_bone=leg_l upper_clip=idle upper_loop=false");
    const auto hero = runtime.world.find("hero");
    auto *animator = runtime.world.get<sdk::Animator3D>(hero);
    Frame frame;
    runtime.step(25);
    const auto both = frame.capture(runtime.scene);
    // Walk swings the right half closer and idle lifts the left half, in one picture.
    const auto one = lit_box(walking), two = lit_box(both);
    CHECK(two.right == one.right && two.bottom == one.bottom && two.top <= one.top && both != walking);
    sdk::AnimationState3D state;
    unsigned ends = 0;
    for(unsigned step = 0; step < 100; ++step) {
      runtime.step();
      CHECK(runtime.scene.animation_state(hero, state));
      ends += state.upper.passed(state.upper.duration);
    }
    CHECK(ends == 1 && state.upper.finished && !state.body.finished);
    CHECK(runtime.scene.restart_animation(hero, sdk::AnimationPart3D::UpperBody));
    CHECK(runtime.scene.animation_state(hero, state) && !state.upper.finished && state.upper.time == 0);
    // Naming no clip gives the upper body back to the body, over the same fade.
    animator->fade_seconds = .1f;
    animator->upper_clip[0] = '\0';
    // 225 steps in all, where walk holds the pose it had after 25.
    runtime.step(100);
    CHECK(runtime.scene.animation_state(hero, state) && !state.upper.playing && !state.upper.fading);
    CHECK(!runtime.scene.restart_animation(hero, sdk::AnimationPart3D::UpperBody));
    CHECK(frame.capture(runtime.scene) == walking);
    // Wrong names are refused while playing, and the character goes on.
    sdk::Error3D error;
    std::strcpy(animator->upper_clip, "missing");
    CHECK(!runtime.scene.render(frame.surface, error) && std::strstr(runtime.scene.last_error().message, "upper_clip"));
    animator->upper_clip[0] = '\0';
    std::strcpy(animator->upper_bone, "tail");
    CHECK(!runtime.scene.render(frame.surface, error) && std::strstr(runtime.scene.last_error().message, "upper_bone"));
    animator->upper_bone[0] = '\0';
    CHECK(frame.capture(runtime.scene) == walking);
    for(const char *bad : {" upper_clip=idle", " upper_clip=idle upper_bone=tail", " upper_clip=nope upper_bone=leg_l", " fade_seconds=-1"}) {
      open_actor(runtime, std::string(" clip=walk") + bad);
      CHECK(std::strstr(runtime.error.message, "Animator3D"));
    }
  }

  // The floor is 4 wide and stops at x = 2, with a step 1 high on its left half. Everything looks down
  // at it from the front.
  std::string shadow_scene(const std::string &hero, const std::string &extra = "") {
    const std::string plate = " MeshRenderer3D mesh=assets/plate.mesh.json lighting=0\n";
    return "scene 1 Shadow\nentity camera\n Transform3D y=5 z=5 rotation_x=-0.3826834 rotation_w=0.9238795\n Camera3D far_plane=30\n"
           "entity floor\n Transform3D x=1 scale_z=2\n Collider3D size_x=2 size_y=0.2 size_z=2 offset_y=-0.1\n" + plate +
           "entity step\n Transform3D x=-1 y=1 scale_z=2\n Collider3D size_x=2 size_y=0.2 size_z=2 offset_y=-0.1\n" + plate +
           "entity hero\n Transform3D " + hero + extra;
  }
  void open_shadow(Runtime &runtime, const std::string &hero, const std::string &extra = "") {
    runtime.project.put("assets/plate.mesh.json",
      "{\"version\":1,\"vertices\":[[-1,0,-1,0,1,0,0,0],[1,0,-1,0,1,0,1,0],[1,0,1,0,1,0,1,1],[-1,0,1,0,1,0,0,1]],"
      "\"primitives\":[{\"indices\":[0,2,1,0,3,2]}]}");
    runtime.project.put("shadow.scene", shadow_scene(hero, extra));
    runtime.scenes.load("shadow.scene", runtime.error);
  }
  unsigned changed_pixels(const std::vector<uint16_t> &a, const std::vector<uint16_t> &b) {
    unsigned count = 0;
    for(size_t index = 0; index < a.size(); ++index) count += a[index] != b[index];
    return count;
  }

  void round_shadow_finds_the_ground_below_its_entity() {
    std::vector<uint16_t> bare;
    {
      Runtime plain;
      open_shadow(plain, "x=1\n");
      CHECK(plain.scene.active());
      Frame frame;
      bare = frame.capture(plain.scene);
    }
    Runtime runtime;
    // A collider of its own and a hit box around it must not catch the shadow.
    open_shadow(runtime, "x=1\n Collider3D size_x=0.5 size_y=1 size_z=0.5 offset_y=0.5\n RoundShadow3D radius=0.6 opacity=0.9 max_height=3\n",
      "entity hitbox\n Transform3D\n Parent3D parent=@hero\n Collider3D size_x=1 size_y=2 size_z=1\n");
    if(!runtime.scene.active()) std::fprintf(stderr, "shadow: %s\n", runtime.error.message);
    CHECK(runtime.scene.active());
    Frame frame;
    auto *shadow = runtime.world.get<sdk::RoundShadow3D>(runtime.world.find("hero"));
    const auto place = [&](float x, float y) {
      runtime.hero().x = x;
      runtime.hero().y = y;
      const auto pixels = frame.capture(runtime.scene);
      CHECK(recorded_frame(runtime, frame) == pixels);
      return pixels;
    };
    const auto darkness = [&](const std::vector<uint16_t> &pixels) {
      unsigned sum = 0;
      for(size_t index = 0; index < bare.size(); ++index) sum += (bare[index] & 31) - (pixels[index] & 31);
      return sum;
    };
    const auto standing = place(1, 0), jumping = place(1, 1.5f), on_step = place(-1, 1);
    CHECK(changed_pixels(standing, bare) > 30 && changed_pixels(on_step, bare) > 30);
    // Half as dark halfway up, in the same place. The step carries its own.
    CHECK(std::fabs(float(darkness(jumping)) / float(darkness(standing)) - .5f) < .1f);
    CHECK(place(1, 3) == bare);
    // At the edge of the step it is cut off; past it, it lies on the floor below and is paler.
    const unsigned edge = changed_pixels(place(-.1f, 1), bare);
    CHECK(edge > changed_pixels(on_step, bare) / 3 && edge < changed_pixels(on_step, bare) * 3 / 4);
    CHECK(place(.9f, 1) != bare && darkness(place(.9f, 1)) < darkness(standing));
    // Beyond the floor there is nothing to lie on.
    CHECK(place(2.5f, 0) == bare);
    place(1, 0);
    shadow->visible = false;
    CHECK(frame.capture(runtime.scene) == bare);
    shadow->visible = true;
    shadow->collision_mask = 2;
    CHECK(frame.capture(runtime.scene) == bare);
    shadow->collision_mask = UINT32_MAX;
    // An entity around its own middle: the feet are half a metre lower.
    shadow->feet_y = -.5f;
    CHECK(place(1, .5f) == standing);
    shadow->feet_y = 0;
    sdk::Error3D error;
    runtime.hero().y = 0;
    CHECK(runtime.scene.render(frame.surface, error));
    const auto allocations = test_support::allocations;
    for(unsigned step = 0; step < 20; ++step) {
      runtime.hero().x -= .1f;
      runtime.step();
      CHECK(runtime.scene.render(frame.surface, error));
    }
    CHECK(test_support::allocations == allocations);
    shadow->radius = 0;
    CHECK(!runtime.scene.render(frame.surface, error) && std::strstr(runtime.scene.last_error().message, "radius"));
    shadow->radius = .6f;
    CHECK(runtime.world.add<sdk::RoundShadow3D>(runtime.world.find("floor")));
    CHECK(!runtime.scene.render(frame.surface, error) && error == sdk::Error3D::InvalidHandle);
  }

  void round_shadow_is_checked_at_load() {
    auto limits = config();
    limits.renderer.max_round_shadows = 1;
    Runtime runtime(limits);
    for(const char *bad : {"x=1\n RoundShadow3D opacity=2\n", "x=1\n RoundShadow3D max_height=0\n",
                           "x=1\n RoundShadow3D\nentity ghost\n RoundShadow3D\n",
                           "x=1\n RoundShadow3D\nentity two\n Transform3D\n RoundShadow3D\n"}) {
      open_shadow(runtime, bad);
      CHECK(!runtime.scene.active() && std::strstr(runtime.error.message, "RoundShadow3D"));
    }
    open_shadow(runtime, "x=1\n RoundShadow3D\n");
    CHECK(runtime.scene.active());
  }

  // A small person for ragdolls: a motion root, hips, a twist bone of no length, chest, head, two
  // arms and two legs. Each bone carries a slim box around the line to its end, so what is drawn
  // is where the bones are.
  struct PersonBone { int parent; float x, y, z, end_x, end_y, end_z; };
  constexpr PersonBone person[] = {
    {-1, 0, 0, 0, 0, 0, 0}, {0, 0, .5f, 0, 0, .12f, 0}, {1, 0, 0, 0, 0, 0, 0}, {2, 0, .25f, 0, 0, .05f, 0},
    {3, 0, .06f, 0, 0, .15f, 0}, {3, .1f, 0, 0, .14f, 0, 0}, {5, .14f, 0, .01f, .14f, 0, 0},
    {3, -.1f, 0, 0, -.14f, 0, 0}, {7, -.14f, 0, .01f, -.14f, 0, 0}, {1, .06f, -.03f, 0, 0, -.2f, .02f},
    {9, 0, -.2f, .02f, 0, -.2f, 0}, {1, -.06f, -.03f, 0, 0, -.2f, .02f}, {11, 0, -.2f, .02f, 0, -.2f, 0}};
  void put_person(TemporaryProject &project) {
    std::string vertices, skin, indices, bones;
    float at[std::size(person)][3] = {};
    unsigned count = 0;
    for(size_t bone = 0; bone < std::size(person); ++bone) {
      const auto &part = person[bone];
      const float place[3] = {part.x, part.y, part.z}, end[3] = {part.end_x, part.end_y, part.end_z};
      for(int axis = 0; axis < 3; ++axis) at[bone][axis] = place[axis] + (part.parent < 0 ? 0 : at[part.parent][axis]);
      bones += (bone ? "," : "") + std::string("{\"parent\":") + std::to_string(part.parent) + ",\"rest\":[" +
               std::to_string(part.x) + "," + std::to_string(part.y) + "," + std::to_string(part.z) + ",0,0,0,1,1,1,1]}";
      if(!part.end_x && !part.end_y) continue;
      for(unsigned corner = 0; corner < 8; ++corner) {
        std::string position;
        for(int axis = 0; axis < 3; ++axis) {
          const float low = std::min(0.0f, end[axis]) - .02f, high = std::max(0.0f, end[axis]) + .02f;
          position += std::to_string(at[bone][axis] + (corner & (1u << axis) ? high : low)) + ",";
        }
        vertices += (count ? ",[" : "[") + position + "0,0,1,0,0]";
        skin += (count ? ",[" : "[") + std::to_string(bone) + ",255," + std::to_string(bone) + ",0]";
        ++count;
      }
      for(const unsigned corner : {0u,1u,3u,0u,3u,2u, 4u,5u,7u,4u,7u,6u, 0u,1u,5u,0u,5u,4u, 2u,3u,7u,2u,7u,6u, 0u,2u,6u,0u,6u,4u, 1u,3u,7u,1u,7u,5u})
        indices += (indices.empty() ? "" : ",") + std::to_string(count - 8 + corner);
    }
    project.put("assets/person.mesh.json", "{\"version\":1,\"vertices\":[" + vertices + "],\"skin\":[" + skin +
                "],\"primitives\":[{\"indices\":[" + indices + "]}]}");
    project.put("assets/person.skel.json", "{\"version\":1,\"bones\":[" + bones + "]}");
    // The clip swings one arm, so a resumed animation is visible and a stopped one is too.
    project.put("assets/person.anim3d.json",
      "{\"version\":1,\"clips\":[{\"name\":\"wave\",\"duration\":1,\"tracks\":[{\"bone\":5,\"keys\":["
      "[0,0.1,0,0,0,0,0,1,1,1,1],[1,0.1,0,0,0,0,0.7071068,0.7071068,1,1,1]]}]}]}");
  }
  std::string person_scene(const char *extra = "", const char *hero_extra = "") {
    const std::string draw =
      " MeshRenderer3D mesh=assets/person.mesh.json material=assets/red.material.json lighting=2\n"
      " Animator3D skeleton=assets/person.skel.json animations=assets/person.anim3d.json clip=wave";
    return "scene 1 Person\n"
           // Level with the floor and looking along it: the floor is the middle row of the screen,
           // and the wall's face at x = 1 is straight ahead of the second camera position.
           "entity camera\n Transform3D x=1 y=0 z=5\n Camera3D far_plane=30\n"
           "entity floor\n Transform3D y=-0.5\n Collider3D size_x=20 size_y=1 size_z=20\n"
           "entity wall\n Transform3D x=1.5\n Collider3D size_x=1 size_y=4 size_z=20\n"
           // Turned, scaled and off the origin, so a mix-up of body and world space cannot pass.
           "entity hero\n Transform3D x=0.3 y=0.14 z=0.5 rotation_y=0.3826834 rotation_w=0.9238795 scale_x=1.5 scale_y=1.5 scale_z=1.5\n" +
           draw + "\n" + hero_extra +
           "entity other\n Transform3D x=-2 y=0.2\n" + draw + " speed=0\n" + extra;
  }
  sdk::Ragdoll3DSettings shove(float x, float z) {
    sdk::Ragdoll3DSettings settings;
    settings.impulse = {x, 1, z};
    settings.impulse_point = {.3f, 1.2f, .5f};
    settings.impulse_radius = 1.5f;
    return settings;
  }
  void ragdoll_falls_onto_the_scene_colliders_and_rests() {
    Runtime runtime;
    put_person(runtime.project);
    runtime.project.put("person.scene", person_scene());
    if(!runtime.scenes.load("person.scene", runtime.error)) std::fprintf(stderr, "person: %s\n", runtime.error.message);
    CHECK(runtime.scene.active());
    Frame frame;
    const auto hero = runtime.world.find("hero"), other = runtime.world.find("other");
    const unsigned width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    // The standing bystander is everything left of this column.
    const unsigned split = width * 3 / 10;
    runtime.step(20);
    const auto standing = frame.capture(runtime.scene);
    CHECK(runtime.scene.ragdoll_state(hero) == sdk::RagdollState3D::None);
    CHECK(runtime.scene.start_ragdoll(hero, shove(4, 0)));
    CHECK(!runtime.scene.start_ragdoll(hero));
    CHECK(runtime.scene.ragdoll_state(hero) == sdk::RagdollState3D::Moving);
    // Letting go changes nothing by itself.
    CHECK(frame.capture(runtime.scene) == standing);
    sdk::Error3D error;
    const auto allocations = test_support::allocations;
    unsigned steps = 0;
    for(; runtime.scene.ragdoll_state(hero) == sdk::RagdollState3D::Moving; ++steps) {
      CHECK(steps < 800);
      runtime.step();
      CHECK(runtime.scene.stats().moving_ragdolls == 1);
      if(steps % 20 == 0) CHECK(runtime.scene.render(frame.surface, error));
    }
    CHECK(test_support::allocations == allocations);
    CHECK(steps < 700);
    const auto fallen = frame.capture(runtime.scene);
    const auto before = lit_box(standing, split), after = lit_box(fallen, split);
    CHECK(after.right > after.left && after.bottom > after.top);
    // It is lying down, on the floor and not in it, and on this side of the wall. The skin is a
    // little thicker than the spheres inside it, which is worth a few pixels at this distance.
    CHECK(height / 2 - after.top < (height / 2 - before.top) / 2);
    CHECK(after.bottom < height / 2 + height / 40);
    CHECK(after.bottom > height / 2 - height / 15);
    CHECK(after.right < width / 2 + width / 40);
    // The other rig of the same character kept its own pose.
    for(unsigned row = 0; row < height; ++row)
      for(unsigned column = 0; column < split; ++column)
        CHECK(fallen[size_t(row) * width + column] == standing[size_t(row) * width + column]);
    CHECK(runtime.scene.ragdoll_state(other) == sdk::RagdollState3D::None);
    // At rest it is free: nothing is stepped and no vertex is written.
    runtime.step(3);
    CHECK(runtime.scene.stats().moving_ragdolls == 0 && runtime.scene.stats().skinned_vertices == 0);
    CHECK(frame.capture(runtime.scene) == fallen);
  }

  // The body lives in the world, the mesh in the entity. Moving the entity under a resting body has
  // to rewrite the mesh and leave the picture alone, which also proves the mesh's bounds follow the
  // body: here it lies 40 units from the entity that draws it.
  void ragdoll_stays_put_when_its_entity_is_moved() {
    Runtime runtime;
    put_person(runtime.project);
    runtime.project.put("person.scene", person_scene());
    CHECK(runtime.scenes.load("person.scene", runtime.error));
    Frame frame;
    const auto hero = runtime.world.find("hero");
    CHECK(runtime.scene.start_ragdoll(hero, shove(0, -2)));
    while(runtime.scene.ragdoll_state(hero) != sdk::RagdollState3D::Resting) runtime.step();
    const auto fallen = lit_box(frame.capture(runtime.scene), sdk::Renderer3D::render_width() * 3 / 10);
    runtime.hero().x += 40;
    runtime.step();
    const auto moved = lit_box(frame.capture(runtime.scene), sdk::Renderer3D::render_width() * 3 / 10);
    CHECK(moved.right > moved.left);
    for(const auto &[a, b] : {std::pair{fallen.left, moved.left}, std::pair{fallen.right, moved.right},
                              std::pair{fallen.top, moved.top}, std::pair{fallen.bottom, moved.bottom}})
      CHECK(std::abs(int(a) - int(b)) <= 1);
  }

  void stopping_a_ragdoll_resumes_the_clip_where_it_stood() {
    Runtime runtime;
    put_person(runtime.project);
    runtime.project.put("person.scene", person_scene());
    CHECK(runtime.scenes.load("person.scene", runtime.error));
    Frame frame;
    const auto hero = runtime.world.find("hero");
    runtime.step(30);
    const auto posed = frame.capture(runtime.scene);
    runtime.step(10);
    const auto later = frame.capture(runtime.scene);
    CHECK(posed != later);
    CHECK(!runtime.scene.stop_ragdoll(hero));
    CHECK(runtime.scene.start_ragdoll(hero, shove(0, 3)));
    runtime.step(50);
    CHECK(frame.capture(runtime.scene) != later);
    CHECK(runtime.scene.stop_ragdoll(hero));
    CHECK(runtime.scene.ragdoll_state(hero) == sdk::RagdollState3D::None);
    CHECK(frame.capture(runtime.scene) == later);
    runtime.step(10);
    CHECK(frame.capture(runtime.scene) != later);
    // A load gives the character back to its animation too.
    CHECK(runtime.scene.start_ragdoll(hero));
    runtime.step(20);
    CHECK(runtime.scenes.load("person.scene", runtime.error));
    CHECK(runtime.scene.ragdoll_state(runtime.world.find("hero")) == sdk::RagdollState3D::None);
    runtime.step(30);
    CHECK(frame.capture(runtime.scene) == posed);
  }

  void ragdolls_are_refused_beyond_their_budget_and_without_a_rig() {
    auto limits = config();
    limits.max_ragdolls = 1;
    Runtime runtime(limits);
    put_person(runtime.project);
    runtime.project.put("person.scene", person_scene());
    CHECK(runtime.scenes.load("person.scene", runtime.error));
    const auto hero = runtime.world.find("hero"), other = runtime.world.find("other");
    CHECK(!runtime.scene.start_ragdoll(runtime.world.find("floor")));
    CHECK(!runtime.scene.start_ragdoll({}));
    CHECK(runtime.scene.start_ragdoll(hero));
    CHECK(!runtime.scene.start_ragdoll(other));
    CHECK(runtime.scene.stop_ragdoll(hero));
    CHECK(runtime.scene.start_ragdoll(other));
  }

  constexpr const char *tuned_ragdoll = " Ragdoll3D gravity=6 damping=0.3 friction=0.4 radius=0.03 impulse_radius=1.5\n";
  sdk::Ragdoll3DSettings tuned_settings() {
    sdk::Ragdoll3DSettings settings;
    settings.gravity = 6;
    settings.damping = .3f;
    settings.friction = .4f;
    settings.radius = .03f;
    settings.impulse_radius = 1.5f;
    return settings;
  }
  void open_person(Runtime &runtime, const std::string &scene) {
    put_person(runtime.project);
    runtime.project.put("person.scene", scene);
    if(!runtime.scenes.load("person.scene", runtime.error)) std::fprintf(stderr, "person: %s\n", runtime.error.message);
    CHECK(runtime.scene.active());
  }
  // Going limp in the middle of a fade: the body starts from the blended pose on show, and its speed
  // is that of the blended limbs, so an arm that swings up keeps going instead of stopping dead.
  void ragdoll_starts_from_the_middle_of_a_fade() {
    Runtime runtime;
    open_person(runtime, person_scene("", " RoundShadow3D\n"));
    Frame frame;
    const auto hero = runtime.world.find("hero");
    auto *animator = runtime.world.get<sdk::Animator3D>(hero);
    runtime.step(40);
    animator->fade_seconds = .3f;
    animator->clip[0] = '\0';
    runtime.step(12);
    const auto fading = frame.capture(runtime.scene);
    sdk::AnimationState3D state;
    CHECK(runtime.scene.animation_state(hero, state) && state.body.fading);
    const auto allocations = test_support::allocations;
    CHECK(runtime.scene.start_ragdoll(hero));
    sdk::Error3D error;
    CHECK(runtime.scene.render(frame.surface, error));
    CHECK(std::equal(fading.begin(), fading.end(), frame.storage.begin() + Frame::guards));
    runtime.step(50);
    CHECK(runtime.scene.render(frame.surface, error));
    // A clip named while limp is simply there when the character stands up: nobody saw the one before.
    std::strcpy(animator->clip, "wave");
    animator->speed = 0;
    runtime.step(1);
    CHECK(runtime.scene.stop_ragdoll(hero));
    CHECK(runtime.scene.animation_state(hero, state) && !state.body.fading && state.body.time == 0);
    CHECK(runtime.scene.render(frame.surface, error));
    CHECK(test_support::allocations == allocations);
    const auto stood_up = frame.capture(runtime.scene);
    CHECK(runtime.scenes.load("person.scene", runtime.error));
    CHECK(frame.capture(runtime.scene) == stood_up);
  }

  sdk::Ragdoll3D &ragdoll_of(Runtime &runtime, const char *name) {
    auto *value = runtime.world.get<sdk::Ragdoll3D>(runtime.world.find(name));
    CHECK(value);
    return *value;
  }

  // What a fall with settings written out in code looks like after 0.6 seconds. Only one renderer can
  // be alive, so this runs before the scene it is compared with.
  std::vector<uint16_t> code_fall(const sdk::Ragdoll3DSettings &settings) {
    Runtime runtime;
    open_person(runtime, person_scene());
    runtime.step(20);
    CHECK(runtime.scene.start_ragdoll(runtime.world.find("hero"), settings));
    runtime.step(60);
    Frame frame;
    return frame.capture(runtime.scene);
  }

  // The field alone has to give the same fall as code that spells out the same numbers, and give the
  // character back to the exact pose its clip stood in.
  void limp_field_drops_with_the_authored_tuning_and_stands_up_again() {
    const auto expected = code_fall(tuned_settings());
    CHECK(expected != code_fall({}));
    Runtime field;
    open_person(field, person_scene("", tuned_ragdoll));
    Frame field_frame;
    field.step(20);
    const auto standing = field_frame.capture(field.scene);
    const auto hero = field.world.find("hero");
    const auto allocations = test_support::allocations;
    ragdoll_of(field, "hero").limp = true;
    field.step(60);
    CHECK(test_support::allocations == allocations);
    CHECK(field.scene.ragdoll_state(hero) == sdk::RagdollState3D::Moving);
    CHECK(field_frame.capture(field.scene) == expected);
    ragdoll_of(field, "hero").limp = false;
    // Hold the clip so the step that stands the character up does not also move its arm on.
    field.world.get<sdk::Animator3D>(hero)->speed = 0;
    field.step();
    CHECK(field.scene.ragdoll_state(hero) == sdk::RagdollState3D::None);
    CHECK(field_frame.capture(field.scene) == standing);
    CHECK(field.scene.ragdoll_problem() == nullptr);
  }

  void code_started_ragdolls_agree_with_the_limp_field() {
    auto settings = tuned_settings();
    const sdk::Ragdoll3DHit hit = shove(4, 0);
    settings.impulse = hit.impulse;
    settings.impulse_point = hit.impulse_point;
    const auto expected = code_fall(settings);
    Runtime tuned;
    open_person(tuned, person_scene("", tuned_ragdoll));
    Frame tuned_frame;
    const auto hero = tuned.world.find("hero");
    tuned.step(20);
    CHECK(tuned.scene.start_ragdoll(hero, hit));
    CHECK(ragdoll_of(tuned, "hero").limp);
    tuned.step(60);
    CHECK(tuned.scene.ragdoll_state(hero) == sdk::RagdollState3D::Moving);
    CHECK(tuned_frame.capture(tuned.scene) == expected);
    // Stopped by code, it must not drop again because the field still says limp.
    CHECK(tuned.scene.stop_ragdoll(hero));
    CHECK(!ragdoll_of(tuned, "hero").limp);
    tuned.step(5);
    CHECK(tuned.scene.ragdoll_state(hero) == sdk::RagdollState3D::None);
    // Settings written out in code win over the component, and the field still follows.
    CHECK(tuned.scene.start_ragdoll(hero, sdk::Ragdoll3DSettings{}));
    CHECK(ragdoll_of(tuned, "hero").limp);
    ragdoll_of(tuned, "hero").limp = false;
    tuned.step();
    CHECK(tuned.scene.ragdoll_state(hero) == sdk::RagdollState3D::None);
  }

  void limp_in_a_loaded_scene_falls_on_the_first_step() {
    Runtime runtime;
    open_person(runtime, person_scene("", " Ragdoll3D limp=true\n"));
    CHECK(runtime.scene.ragdoll_state(runtime.world.find("hero")) == sdk::RagdollState3D::None);
    runtime.step();
    CHECK(runtime.scene.ragdoll_state(runtime.world.find("hero")) == sdk::RagdollState3D::Moving);
    ragdoll_of(runtime, "hero").gravity = 3;
    char snapshot[16384];
    const auto length = runtime.scenes.save(snapshot, sizeof(snapshot));
    CHECK(length > 0);
    CHECK(runtime.scenes.restore({snapshot, size_t(length)}, runtime.error));
    CHECK(ragdoll_of(runtime, "hero").limp && ragdoll_of(runtime, "hero").gravity == 3);
    runtime.step();
    CHECK(runtime.scene.ragdoll_state(runtime.world.find("hero")) == sdk::RagdollState3D::Moving);
  }

  void limp_waits_for_a_free_body_while_the_clip_plays_on() {
    auto limits = config();
    limits.max_ragdolls = 1;
    Runtime runtime(limits);
    open_person(runtime, person_scene(" Ragdoll3D limp=true\n", " Ragdoll3D\n"));
    Frame frame;
    const auto hero = runtime.world.find("hero"), other = runtime.world.find("other");
    runtime.step();
    CHECK(runtime.scene.ragdoll_state(other) == sdk::RagdollState3D::Moving);
    CHECK(runtime.scene.ragdoll_problem() == nullptr);
    ragdoll_of(runtime, "hero").limp = true;
    runtime.step();
    const char *problem = runtime.scene.ragdoll_problem();
    CHECK(problem && std::strstr(problem, "max_ragdolls"));
    while(runtime.scene.ragdoll_state(other) != sdk::RagdollState3D::Resting) runtime.step();
    // A resting body still holds its place. The hero keeps waving, and the report does not change.
    const auto waiting = frame.capture(runtime.scene);
    runtime.step(10);
    CHECK(frame.capture(runtime.scene) != waiting);
    CHECK(runtime.scene.ragdoll_state(hero) == sdk::RagdollState3D::None);
    CHECK(runtime.scene.ragdoll_problem() == problem && ragdoll_of(runtime, "hero").limp);
    // stop_ragdoll also withdraws a request that is still waiting.
    CHECK(!runtime.scene.stop_ragdoll(hero));
    runtime.step();
    CHECK(runtime.scene.ragdoll_problem() == nullptr);
    ragdoll_of(runtime, "hero").limp = true;
    ragdoll_of(runtime, "other").limp = false;
    // Hero is earlier in the scene than the character that frees the body, so it falls a step later.
    runtime.step(2);
    CHECK(runtime.scene.ragdoll_state(hero) == sdk::RagdollState3D::Moving);
    CHECK(runtime.scene.ragdoll_state(other) == sdk::RagdollState3D::None);
    CHECK(runtime.scene.ragdoll_problem() == nullptr);
  }

  void ragdoll3d_is_checked_at_load_and_while_playing() {
    CHECK(!sdk::validate_ragdoll3d({}));
    const struct { float sdk::Ragdoll3D::*field; float value; const char *name; } bad[] = {
      {&sdk::Ragdoll3D::gravity, std::numeric_limits<float>::infinity(), "gravity"},
      {&sdk::Ragdoll3D::damping, -1, "damping"}, {&sdk::Ragdoll3D::friction, -.1f, "friction"},
      {&sdk::Ragdoll3D::radius, std::numeric_limits<float>::quiet_NaN(), "radius"},
      {&sdk::Ragdoll3D::rest_speed, -1, "rest_speed"}, {&sdk::Ragdoll3D::max_seconds, 0, "max_seconds"},
      {&sdk::Ragdoll3D::impulse_radius, -1, "impulse_radius"}};
    for(const auto &entry : bad) {
      sdk::Ragdoll3D value;
      value.*entry.field = entry.value;
      const char *message = sdk::validate_ragdoll3d(value);
      CHECK(message && std::strstr(message, entry.name));
    }
    Runtime runtime;
    open_person(runtime, person_scene("", " Ragdoll3D\n"));
    for(const auto &[line, message] : {std::pair{" Ragdoll3D max_seconds=0\n", "max_seconds"}}) {
      runtime.project.put("bad.scene", person_scene("", line));
      CHECK(!runtime.scenes.load("bad.scene", runtime.error));
      CHECK(std::strstr(runtime.error.message, message));
    }
    runtime.project.put("bad.scene", person_scene("entity rock\n Transform3D\n Ragdoll3D\n"));
    CHECK(!runtime.scenes.load("bad.scene", runtime.error));
    CHECK(std::strstr(runtime.error.message, "Animator3D"));
    Frame frame;
    sdk::Error3D error;
    ragdoll_of(runtime, "hero").friction = -1;
    CHECK(!runtime.scene.render(frame.surface, error));
    CHECK(std::strstr(runtime.scene.last_error().message, "friction"));
    ragdoll_of(runtime, "hero").friction = 1;
    CHECK(runtime.scene.render(frame.surface, error));
    // The scene prepared no Ragdoll3D for this character, and has to say so instead of ignoring it.
    CHECK(runtime.world.add<sdk::Ragdoll3D>(runtime.world.find("other")));
    CHECK(!runtime.scene.render(frame.surface, error));
    CHECK(runtime.world.remove<sdk::Ragdoll3D>(runtime.world.find("other")));
    CHECK(runtime.scene.render(frame.surface, error));
    CHECK(runtime.world.remove<sdk::Ragdoll3D>(runtime.world.find("hero")));
    CHECK(!runtime.scene.render(frame.surface, error));
  }

  // A scene stores only what was authored, and what it leaves out falls like code without settings.
  void ragdoll3d_round_trips_and_defaults_to_the_code_settings() {
    sdk::SceneDocument document(sdk::SceneLimits{});
    sdk::SceneError error;
    CHECK(sdk::read_scene(document, "scene 1 Limp\nentity tuned\n Ragdoll3D limp=true friction=0.25 collision_mask=9\n"
                                    "entity plain\n Ragdoll3D\n", "limp.scene", {}, error));
    char text[1024];
    const int length = sdk::write_scene(document, text, sizeof(text));
    CHECK(length > 0);
    sdk::SceneDocument again(sdk::SceneLimits{});
    CHECK(sdk::read_scene(again, {text, size_t(length)}, "limp.scene", {}, error));
    sdk::Ragdoll3D tuned, plain;
    bool present = false;
    CHECK(again.decode(again.objects()[0], tuned, present, error) && present);
    CHECK(tuned.limp && tuned.friction == .25f && tuned.collision_mask == 9 && tuned.max_seconds == plain.max_seconds);
    CHECK(again.decode(again.objects()[1], plain, present, error) && present && !plain.limp);
    const auto authored = sdk::ragdoll_settings(plain);
    const sdk::Ragdoll3DSettings code;
    CHECK(authored.gravity == code.gravity && authored.damping == code.damping && authored.friction == code.friction);
    CHECK(authored.radius == code.radius && authored.rest_speed == code.rest_speed && authored.max_seconds == code.max_seconds);
    CHECK(authored.collision_mask == code.collision_mask && authored.impulse_radius == code.impulse_radius);
  }

  void animator3d_rigid_primitives_share_geometry_and_record_independent_poses() {
    const std::string mesh = " MeshRenderer3D mesh=assets/rigid.mesh.json material=assets/red.material.json\n";
    const std::string animator =
      " Animator3D skeleton=assets/rigid.skel.json animations=assets/rigid.anim3d.json clip=stretch loop=false";
    const std::string left = "entity left\n Transform3D x=.125\n Parent3D parent=@root\n";
    const std::string right = "entity right\n Transform3D x=1.25\n";
    const std::string root = "entity root\n Transform3D x=-1.375 scale_x=2\n";
    Frame frame;
    std::vector<uint16_t> posed;
    {
    auto limits = config();
    limits.renderer.max_meshes = 1;
    limits.max_skinned_vertices = 0;
    Runtime runtime(limits);
    // The unused vertex would erase the small quad if it set the primitive's quantization extent.
    runtime.project.put("assets/rigid.mesh.json",
      "{\"version\":1,\"vertices\":[[-0.25,-0.375,0.25,1,0,1,0,1],[0.25,-0.375,-0.25,1,0,1,1,1],"
      "[0.25,0.375,-0.25,1,0,1,1,0],[-0.25,0.375,0.25,1,0,1,0,0],[100000,0,0,0,0,1,0,0]],"
      "\"skin\":[[1,255,0,0],[0,0,1,255],[1,255,1,0],[1,255,0,0],[0,255,0,0]],"
      "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
    runtime.project.put("assets/rigid.skel.json",
      "{\"version\":1,\"bones\":[{}, {\"parent\":0,\"rest\":[0.25,0,0,0,0,0,1,1,1,1]}]}");
    runtime.project.put("assets/rigid.anim3d.json",
      "{\"version\":1,\"clips\":[{\"name\":\"stretch\",\"duration\":1,\"tracks\":[{\"bone\":1,\"keys\":["
      "[0,0.25,0,0,0,0,0,1,1,1,1],[1,0.75,0.125,0,0,0,0,1,2,1,1]]}]}]}");
    runtime.project.put("rigid.scene", "scene 1 Rigid\n" + left + mesh + animator + " speed=100\n" +
                        right + mesh + animator + " speed=0\n" + root + camera_light);
    CHECK(runtime.scenes.load("rigid.scene", runtime.error));
    const auto rest = frame.capture(runtime.scene);
    sdk::ScenePacket3D recorded;
    sdk::Error3D error;
    CHECK(runtime.scene.record(recorded, error));
    const auto allocations = test_support::allocations;
    runtime.step();
    CHECK(runtime.scene.render(frame.surface, error));
    CHECK(test_support::allocations == allocations);
    CHECK(runtime.scene.stats().skinned_vertices == 0);
    posed = frame.capture(runtime.scene);
    CHECK(posed != rest);
    // The packet keeps the old pose even after a later update and draw of the same handles.
    CHECK(runtime.scene.execute(recorded, frame.surface, nullptr, error));
    CHECK(std::equal(rest.begin(), rest.end(), frame.storage.begin() + Frame::guards));
    runtime.step();
    CHECK(frame.capture(runtime.scene) == posed);

    auto *live = runtime.world.get<sdk::Animator3D>(runtime.world.find("left"));
    CHECK(live);
    live->speed = 0;
    runtime.step();
    CHECK(frame.capture(runtime.scene) == posed);
    live->clip[0] = '\0';
    runtime.step();
    CHECK(frame.capture(runtime.scene) == rest);

    }

    Runtime reference;
    reference.project.put("assets/posed.mesh.json",
      "{\"version\":1,\"vertices\":[[-0.25,-0.25,0.25,0.5,0,1,0,1],[0.75,-0.25,-0.25,0.5,0,1,1,1],"
      "[0.75,0.5,-0.25,0.5,0,1,1,0],[-0.25,0.5,0.25,0.5,0,1,0,0]],"
      "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
    reference.project.put("assets/rigid.mesh.json",
      "{\"version\":1,\"vertices\":[[-0.25,-0.375,0.25,1,0,1,0,1],[0.25,-0.375,-0.25,1,0,1,1,1],"
      "[0.25,0.375,-0.25,1,0,1,1,0],[-0.25,0.375,0.25,1,0,1,0,0]],"
      "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
    reference.project.put("posed.scene", "scene 1 Posed\n" + left +
      " MeshRenderer3D mesh=assets/posed.mesh.json material=assets/red.material.json\n" + right + mesh + root + camera_light);
    CHECK(reference.scenes.load("posed.scene", reference.error));
    const auto authored = frame.capture(reference.scene);
    // Baking first uses a different position lattice and quantizes a different normal. Allow
    // rounding on color and at edges without accepting a misplaced quad or wrong normal math.
    size_t lit = 0, different = 0;
    for(size_t i = 0; i < posed.size(); ++i) {
      if(!posed[i] && !authored[i]) continue;
      ++lit;
      if(!posed[i] || !authored[i] || std::abs(int(posed[i] & 31u) - int(authored[i] & 31u)) > 2) ++different;
    }
    CHECK(lit > 100 && different * 20 < lit);
  }

  void animator3d_skips_skinning_when_hidden_and_catches_up_when_shown() {
    Runtime runtime;
    std::string weighted_mesh = skinned_mesh_json;
    constexpr std::string_view full_weight = "[2,255,2,0]";
    weighted_mesh.replace(weighted_mesh.find(full_weight), full_weight.size(), "[2,192,1,63]");
    runtime.project.put("assets/actor.mesh.json", weighted_mesh);
    runtime.project.put("assets/actor.skel.json", skeleton_json);
    runtime.project.put("assets/actor.anim3d.json", animation_json);
    const std::string text =
      "scene 1 HiddenRig\n"
      "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity actor\n Transform3D\n"
      " MeshRenderer3D mesh=assets/actor.mesh.json visible=false\n"
      " Animator3D skeleton=assets/actor.skel.json animations=assets/actor.anim3d.json clip=walk\n";
    runtime.project.put("hidden.scene", text);
    CHECK(runtime.scenes.load("hidden.scene", runtime.error));
    // Advance while hidden: the animation clock ticks, but dynamic vertex skinning is skipped.
    runtime.step();
    CHECK(runtime.scene.stats().skinned_vertices == 0);
    // Unhide the mesh and render: render() catches up the pending rig pose before drawing.
    auto *mesh = runtime.world.get<sdk::MeshRenderer3D>(runtime.world.find("actor"));
    CHECK(mesh != nullptr);
    mesh->visible = true;
    Frame frame;
    const auto pixels = frame.capture(runtime.scene);
    CHECK(runtime.scene.stats().skinned_vertices == 4);
    size_t lit = 0;
    for(uint16_t p : pixels) if(p) ++lit;
    CHECK(lit > 100);
  }

  void unchanged_bands_are_reused_only_when_the_scene_asks() {
    const std::string actor =
      "scene 1 Still\nentity hero\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json material=assets/red.material.json\n"
      " Animator3D skeleton=assets/actor.skel.json animations=assets/actor.anim3d.json clip=walk\n";
    std::vector<uint16_t> posed;
    for(const bool reuse : {false, true}) {
      auto limits = config();
      limits.reuse_unchanged_bands = reuse;
      Runtime runtime(limits);
      runtime.project.put("assets/actor.mesh.json", skinned_mesh_json);
      runtime.project.put("assets/actor.skel.json", skeleton_json);
      runtime.project.put("assets/actor.anim3d.json", animation_json);
      runtime.project.put("still.scene", actor + camera_light);
      CHECK(runtime.scenes.load("still.scene", runtime.error));
      Frame frame;
      const auto still = frame.capture(runtime.scene);
      // A new view takes three frames to be recognised as still and kept, and is copied from the fourth.
      for(int repeat = 0; repeat < 3; ++repeat) CHECK(frame.capture(runtime.scene) == still);
      CHECK((runtime.scene.stats().session.reused_bands > 0) == reuse);
      // A character that moves is drawn again at once.
      runtime.step(25);
      const auto moved = frame.capture(runtime.scene);
      CHECK(moved != still);
      if(reuse) CHECK(moved == posed);
      else posed = moved;
    }
  }

  // What Animator3D refuses at load: an over-budget rig, a skin naming a bone the skeleton does
  // not have, and the authoring mistakes that would leave a rig with no files or a component with
  // no mesh to deform. A skinned mesh with no Animator3D is legal and stays exactly as authored.
  void animator3d_refuses_rigs_it_cannot_afford_or_resolve() {
    sdk::Scene3DConfig tight;
    tight.renderer = {8, 8, 8, 64 * 1024, {0, 0, 0}};
    tight.max_objects = 16;
    tight.max_draws = 8;
    // Each fixture quad is 4 skinned vertices, so two of them are over this budget and one is not.
    tight.max_skinned_vertices = 6;
    Runtime runtime(tight);
    std::string weighted_mesh = skinned_mesh_json;
    constexpr std::string_view full_weight = "[2,255,2,0]";
    weighted_mesh.replace(weighted_mesh.find(full_weight), full_weight.size(), "[2,192,1,63]");
    runtime.project.put("assets/actor.mesh.json", weighted_mesh);
    runtime.project.put("assets/actor.skel.json", skeleton_json);
    runtime.project.put("assets/actor.anim3d.json", animation_json);
    runtime.project.put("assets/boned.mesh.json",
      "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[-1,1,0,0,0,1,0,0],"
      "[1,1,0,0,0,1,1,0],[1,-1,0,0,0,1,1,1]],\"skin\":[[0,255,0,0],[7,255,7,0],[0,255,0,0],[0,255,0,0]],"
      "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
    const std::string head =
      "scene 1 Rig\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n";
    const auto actor = [](const char *name) {
      return std::string("entity ") + name +
             "\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json material=assets/red.material.json\n"
             " Animator3D skeleton=assets/actor.skel.json animations=assets/actor.anim3d.json clip=walk\n";
    };
    struct Case { std::string source; const char *reason; bool loads; };
    const Case cases[]{
      // Two genuinely weighted quads do not fit, even though either one fits alone.
      {head + actor("hero") + actor("second"), "exceed the configured budget", false},
      // A skin row naming bone 7 of a 3-bone skeleton would index past the end of the palette.
      {head + "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/boned.mesh.json\n"
       " Animator3D skeleton=assets/actor.skel.json animations=assets/actor.anim3d.json clip=walk\n",
       "bone the skeleton does not have", false},
      {head + "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json\n"
       " Animator3D animations=assets/actor.anim3d.json clip=walk\n", "skeleton must be", false},
      {head + "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json\n"
       " Animator3D skeleton=assets/actor.skel.json clip=walk\n", "animations must be", false},
      // Animator3D is an option on a mesh, not a second way to draw one.
      {head + "entity marker\n Transform3D\n Animator3D skeleton=assets/actor.skel.json "
       "animations=assets/actor.anim3d.json\n", "requires a MeshRenderer3D", false},
      // A clip the file does not have is refused at load rather than quietly holding the rest pose.
      {head + "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json\n"
       " Animator3D skeleton=assets/actor.skel.json animations=assets/actor.anim3d.json clip=run\n",
       "clip is not one of the clips", false},
      // One rig fits the same budget, and it is the same quad drawn by the static path when no
      // Animator3D names it at all.
      {head + actor("hero"), "", true},
      {head + "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/actor.mesh.json material=assets/red.material.json\n",
       "", true},
    };
    for(size_t index = 0; index < sizeof(cases) / sizeof(*cases); ++index) {
      const std::string name = "rig-" + std::to_string(index) + ".scene";
      runtime.project.put(name.c_str(), cases[index].source);
      if(cases[index].loads) { CHECK(runtime.scenes.load(name.c_str(), runtime.error)); continue; }
      CHECK(!runtime.scenes.load(name.c_str(), runtime.error));
      CHECK(std::strstr(runtime.error.message, cases[index].reason));
    }
    // The last load was the unskinned one, and it prepares no rig at all: a static mesh is still
    // the cheaper path, so skinned cost is exactly what an Animator3D asked for.
    CHECK(runtime.scene.stats().skinned_vertices == 0);

    // A skinned mesh drawn without a rig is drawn as authored: same pixels, no skinned vertices.
    Frame frame;
    const auto authored_rest = frame.capture(runtime.scene);
    CHECK(lit_between(authored_rest, 0, sdk::Renderer3D::render_width() - 1) > 0);
    runtime.project.put("rest.scene", head + "entity hero\n Transform3D\n"
      " MeshRenderer3D mesh=assets/actor.mesh.json material=assets/red.material.json\n"
      " Animator3D skeleton=assets/actor.skel.json animations=assets/actor.anim3d.json\n");
    CHECK(runtime.scenes.load("rest.scene", runtime.error));
    CHECK(runtime.scene.stats().skinned_vertices == 4);
    CHECK(frame.capture(runtime.scene) == authored_rest);

    // Live edits: a Path field change is a reload, a non-finite speed is refused, and losing the
    // component is a restructure because the rig holds renderer handles.
    runtime.project.put("actor.scene", head + actor("hero"));
    CHECK(runtime.scenes.load("actor.scene", runtime.error));
    auto *animator = runtime.world.get<sdk::Animator3D>(runtime.world.find("hero"));
    CHECK(animator);
    const auto reads = runtime.assets->stats().read_count;
    sdk::Error3D failure;
    std::strcpy(animator->skeleton, "assets/boned.mesh.json");
    CHECK(!runtime.scene.render(frame.surface, failure));
    CHECK(std::strstr(runtime.scene.last_error().message, "asset path changed"));
    CHECK(runtime.assets->stats().read_count == reads);
    std::strcpy(animator->skeleton, "assets/actor.skel.json");
    animator->speed = std::numeric_limits<float>::infinity();
    CHECK(!runtime.scene.render(frame.surface, failure));
    CHECK(std::strstr(runtime.scene.last_error().message, "finite multiplier"));
    animator->speed = 1;
    // The refused edit left the rig where it was: two frames of an unstepped scene are identical.
    const auto stable = frame.capture(runtime.scene);
    CHECK(frame.capture(runtime.scene) == stable);
    CHECK(runtime.world.remove<sdk::Animator3D>(runtime.world.find("hero")));
    CHECK(!runtime.scene.render(frame.surface, failure));
    CHECK(std::strstr(runtime.scene.last_error().message, "reload or restore"));
    // Gaining the component later is the same restructure: prepare is what loads a rig.
    CHECK(runtime.world.add<sdk::Animator3D>(runtime.world.find("hero")));
    CHECK(!runtime.scene.render(frame.surface, failure));
    CHECK(std::strstr(runtime.scene.last_error().message, "reload or restore"));
  }

  // The validator has to refuse what the runtime cannot use: no rig files, a clip name that does
  // not terminate, and a speed the clip clock cannot carry.
  void animator3d_validator_bounds_the_component() {
    sdk::Animator3D animator;
    // The default component names no rig, which is what an entity with no Animator3D looks like;
    // a component with the fields present has to name both files.
    CHECK(sdk::validate_animator3d(animator) != nullptr);
    std::memcpy(animator.skeleton, "a.skel.json", 11);
    CHECK(sdk::validate_animator3d(animator) != nullptr);
    std::memcpy(animator.animations, "a.anim3d.json", 14);
    CHECK(!sdk::validate_animator3d(animator));
    // An empty clip is legal and means hold the rest pose; a speed of 0 or a negative speed is a
    // pause or a rewind, both of which the clock handles.
    std::memcpy(animator.clip, "walk", 4);
    CHECK(!sdk::validate_animator3d(animator));
    animator.speed = 0;
    CHECK(!sdk::validate_animator3d(animator));
    animator.speed = -1;
    CHECK(!sdk::validate_animator3d(animator));
    animator.speed = std::numeric_limits<float>::infinity();
    CHECK(sdk::validate_animator3d(animator) != nullptr);
    animator.speed = 1;
    CHECK(!sdk::validate_animator3d(animator));
    // A Path field has to be project-relative, so a rig cannot name a file outside the project.
    std::memcpy(animator.skeleton, "/absolute.skel.json", 17);
    CHECK(sdk::validate_animator3d(animator) != nullptr);
  }

  void lod3d_rejects_authored_values_it_cannot_swap_between() {
    Runtime runtime;
    runtime.project.put("assets/far.mesh.json",
      "{\"version\":1,\"vertices\":[[-1,-1,1,0,0,1,0,1],[1,-1,1,0,0,1,1,1],"
      "[1,1,1,0,0,1,1,0],[-1,1,1,0,0,1,0,0]],\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
    const std::string base = "scene 1 BadLod\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity hero\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n";
    struct Case { const char *tail; const char *reason; };
    const Case cases[]{
      {" Lod3D\n", "at least one of mesh_1 or mesh_2"},
      {" Lod3D mesh_1=assets/far.mesh.json dist_1=-1\n", "non-negative distances"},
      {" Lod3D mesh_1=/absolute.mesh.json\n", "project-relative"},
      {" Lod3D mesh_1=assets/far.mesh.json dist_1=40 dist_2=10 mesh_2=assets/near.mesh.json\n", "not be closer"},
      {" Lod3D mesh_1=assets/far.mesh.json\n", ""},
    };
    for(size_t index = 0; index < sizeof(cases) / sizeof(*cases); ++index) {
      const std::string name = "bad-lod-" + std::to_string(index) + ".scene";
      runtime.project.put(name.c_str(), base + cases[index].tail);
      // The last row is the minimum useful authoring: one level, both distances defaulted.
      if(index + 1 == sizeof(cases) / sizeof(*cases)) { CHECK(runtime.scenes.load(name.c_str(), runtime.error)); continue; }
      CHECK(!runtime.scenes.load(name.c_str(), runtime.error));
      CHECK(std::strstr(runtime.error.message, cases[index].reason));
    }
    // Lod3D on an entity with no mesh has nothing whose levels could swap.
    runtime.project.put("orphan_lod.scene",
      "scene 1 Orphan\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity marker\n Transform3D\n Lod3D mesh_1=assets/far.mesh.json\n");
    CHECK(!runtime.scenes.load("orphan_lod.scene", runtime.error));
    CHECK(std::strstr(runtime.error.message, "requires a MeshRenderer3D"));
    sdk::Lod3D lod;
    CHECK(sdk::validate_lod3d(lod));
    std::memcpy(lod.mesh_1, "a.mesh.json", 12);
    CHECK(!sdk::validate_lod3d(lod));
    // dist_2 only has to sit beyond dist_1 when it selects a mesh of its own.
    lod.dist_2 = 1;
    CHECK(!sdk::validate_lod3d(lod));
    std::memcpy(lod.mesh_2, "b.mesh.json", 12);
    CHECK(sdk::validate_lod3d(lod));
    lod.dist_2 = 60;
    CHECK(!sdk::validate_lod3d(lod));
  }


  // A decal is an RGBA image, so the test PNG carries a real alpha channel: the left half opaque,
  // the right half transparent. That split is what proves coverage reaches the quad - a decal drawn
  // as opaque white would fill the whole square instead of half of it.
  std::string split_alpha_png(unsigned size) {
    return test_support::rgba_png(size, size, [=](unsigned x, unsigned) { return std::array<int, 4>{255, 255, 255, x < size / 2 ? 255 : 0}; });
  }

  void scene_post_effects_grade_the_frame_and_spread_highlights_without_allocating() {
    Runtime runtime;
    runtime.project.put("effects.scene", "scene 1 Effects\nentity settings\n PostFx3D enabled=false\n"
      "entity panel\n Transform3D scale_x=.2 scale_y=.2\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json lighting=0\n" + camera_light);
    CHECK(runtime.scenes.load("effects.scene",runtime.error));
    Frame frame;
    sdk::Error3D error;
    const auto bare=frame.capture(runtime.scene);
    auto *fx=runtime.world.get<sdk::PostFx3D>(runtime.world.find("settings"));
    CHECK(fx);
    fx->enabled=true;
    CHECK(frame.capture(runtime.scene)==bare);
    fx->tint_g=0;fx->tint_b=0;fx->exposure=.5f;
    const auto graded=frame.capture(runtime.scene);
    CHECK(graded!=bare);
    CHECK(centre(frame).r==16 && !centre(frame).g && !centre(frame).b);
    sdk::ScenePacket3D packet;
    CHECK(runtime.scene.record(packet,error));
    fx->enabled=false;fx->bloom_enabled=true;fx->exposure=1;fx->tint_g=fx->tint_b=255;
    CHECK(frame.capture(runtime.scene)==bare);
    CHECK(runtime.scene.execute(packet,frame.surface,nullptr,error));
    CHECK(std::equal(graded.begin(),graded.end(),frame.storage.begin()+Frame::guards));
    fx->enabled=true;
    const auto allocations=test_support::allocations;
    CHECK(runtime.scene.render(frame.surface,error));
    CHECK(test_support::allocations==allocations);
    bool halo=false;
    for(size_t i=0;i<bare.size();++i) if(!bare[i] && frame.storage[Frame::guards+i]) { halo=true;break; }
    CHECK(halo);
    fx->bloom_threshold=1;
    CHECK(frame.capture(runtime.scene)==bare);
    fx->vignette=std::numeric_limits<float>::quiet_NaN();
    CHECK(!runtime.scene.render(frame.surface,error) && error==sdk::Error3D::InvalidRenderOptions);
    runtime.project.put("duplicate.scene", "scene 1 Effects\nentity a\n PostFx3D\nentity b\n PostFx3D\n"+camera_light);
    CHECK(!runtime.scenes.load("duplicate.scene",runtime.error));
    CHECK(std::strstr(runtime.error.message,"Only one root PostFx3D"));
  }

  void uv_scroll_wraps_on_the_simulation_clock_without_touching_shared_art() {
    Runtime runtime;
    runtime.project.put("assets/tiles.png", test_support::rgba_png(4, 4, [](unsigned x, unsigned y) {
      return std::array<int, 4>{x < 2 ? 255 : 0, y < 2 ? 255 : 0, 0, 255};
    }));
    runtime.project.put("scroll.scene", "scene 1 Scroll\nentity water\n Transform3D x=-1.25\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json texture=assets/tiles.png lighting=0\n"
      " UvScroll3D scroll_u=50\nentity static\n Transform3D x=1.25\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json texture=assets/tiles.png lighting=0\n" + camera_light);
    CHECK(runtime.scenes.load("scroll.scene", runtime.error));
    auto *scroll=runtime.world.get<sdk::UvScroll3D>(runtime.world.find("water"));
    CHECK(scroll);
    Frame frame;
    const auto rest=frame.capture(runtime.scene);
    sdk::ScenePacket3D recorded;
    recorded.instances.reserve(2);
    sdk::Error3D error;
    CHECK(runtime.scene.record(recorded,error));
    const auto reads=runtime.assets->stats().read_count;
    const auto allocations=test_support::allocations;
    runtime.step();
    CHECK(runtime.scene.render(frame.surface,error));
    CHECK(test_support::allocations==allocations);
    CHECK(runtime.assets->stats().read_count==reads);
    const auto shifted=frame.capture(runtime.scene);
    CHECK(shifted!=rest);
    const auto width=sdk::Renderer3D::render_width();
    for(size_t row=0; row<sdk::Renderer3D::render_height(); ++row) {
      const auto mid=row*width+width/2;
      CHECK(std::equal(rest.begin()+mid,rest.begin()+(row+1)*width,shifted.begin()+mid));
    }
    // Executing the older packet must draw the old phase even after a newer direct render.
    CHECK(runtime.scene.execute(recorded,frame.surface,nullptr,error));
    CHECK(std::equal(rest.begin(),rest.end(),frame.storage.begin()+Frame::guards));
    CHECK(frame.capture(runtime.scene)==shifted);
    scroll->scroll_u=-50;
    runtime.step();
    CHECK(frame.capture(runtime.scene)==rest);
    scroll->scroll_u=0;
    scroll->scroll_v=-50;
    runtime.step();
    const auto vertical=frame.capture(runtime.scene);
    CHECK(vertical!=rest && vertical!=shifted);
    scroll->scroll_v=0;
    runtime.step();
    CHECK(frame.capture(runtime.scene)==vertical);
    scroll->scroll_v=std::numeric_limits<float>::infinity();
    CHECK(!runtime.scene.render(frame.surface,error));
    CHECK(error==sdk::Error3D::InvalidRenderOptions);
    scroll->scroll_v=50;
    runtime.step();
    CHECK(frame.capture(runtime.scene)==rest);
    runtime.project.put("orphan.scene", "scene 1 Orphan\nentity water\n Transform3D\n UvScroll3D\n" + camera_light);
    CHECK(!runtime.scenes.load("orphan.scene",runtime.error));
    CHECK(std::strstr(runtime.error.message,"UvScroll3D requires a MeshRenderer3D"));
    CHECK(frame.capture(runtime.scene)==rest);
  }

  void the_day_runs_on_the_simulation_clock_and_follows_live_edits() {
    Runtime runtime;
    runtime.project.put("day.scene", "scene 1 Day\nentity sky\n Sky3D time=23.99 day_seconds=86400 clouds=0\n" + camera_light);
    CHECK(runtime.scenes.load("day.scene", runtime.error));
    auto *sky = runtime.world.get<sdk::Sky3D>(runtime.world.find("sky"));
    CHECK(sky);
    // A real-time day: one step is less than a float can add to 23.99 hours without drifting.
    runtime.step(1000);
    CHECK(std::fabs(sky->time - (23.99f + 10 / 3600.0f)) < .0001f);
    runtime.step(3000);
    CHECK(sky->time >= 0 && sky->time < .01f);
    sky->day_seconds = 0;
    sky->time = 12;
    runtime.step(10);
    CHECK(sky->time == 12);
    Frame frame;
    const auto noon = frame.capture(runtime.scene);
    sky->time = 0;
    const auto night = frame.capture(runtime.scene);
    CHECK(night != noon);
    sky->time = 12;
    CHECK(frame.capture(runtime.scene) == noon);
    sky->time = 25;
    sdk::Error3D error;
    CHECK(!runtime.scene.render(frame.surface, error));
    CHECK(error == sdk::Error3D::InvalidRenderOptions);
    for(const char *extra : {"entity two\n Sky3D\n", "entity child\n Transform3D\n Parent3D parent=sky\n Fog3D\n", "entity pond\n Water3D\n",
                             "entity haze\n Fog3D start=5 end=5\n"}) {
      runtime.project.put("bad.scene", "scene 1 Bad\nentity sky\n Transform3D\n Sky3D\n" + std::string(extra) + camera_light);
      CHECK(!runtime.scenes.load("bad.scene", runtime.error));
    }
  }

  sdk::Camera3DValue looking(sdk::Vec3D from, sdk::Vec3D to, sdk::Vec3D up = {0, 1, 0}) {
    sdk::Camera3DValue camera;
    camera.position = from;
    camera.target = to;
    camera.up = up;
    camera.far_plane = 40;
    return camera;
  }
  // The picture a recorded frame gives.
  std::vector<uint16_t> replayed(Runtime &runtime, Frame &frame, const sdk::Camera3DValue &camera) {
    sdk::ScenePacket3D packet;
    sdk::Error3D error;
    CHECK(runtime.scene.record(packet, error, &camera));
    std::fill(frame.storage.begin() + Frame::guards, frame.storage.end() - Frame::guards, uint16_t(0xbeef));
    CHECK(runtime.scene.execute(packet, frame.surface, nullptr, error));
    return {frame.storage.begin() + Frame::guards, frame.storage.end() - Frame::guards};
  }
  // Left of its middle the picture is red and right of it green, and its lower half is blue.
  std::string halves_png(unsigned width, unsigned height, bool ground = true) {
    return test_support::rgba_png(width, height, [=](unsigned x, unsigned y) {
      if(ground && y >= height / 2) return std::array<int, 4>{0, 0, 255, 255};
      return x < width / 2 ? std::array<int, 4>{255, 0, 0, 255} : std::array<int, 4>{0, 255, 0, 255};
    });
  }
  void a_painted_sky_surrounds_the_camera() {
    auto roomy = config();
    roomy.renderer.resource_budget_bytes = 256 * 1024;
    Runtime runtime(roomy);
    auto &project = runtime.project;
    project.put("assets/sky.png", halves_png(128, 64));
    project.put("assets/upper.png", halves_png(128, 32, false));
    project.put("assets/square.png", solid_png(64, 0, 0, 255));
    const std::string camera = "scene 1 Painted\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\nentity sky\n Sky3D ";
    const auto load = [&](const std::string &text) {
      project.put("painted.scene", camera + text);
      return runtime.scenes.load("painted.scene", runtime.error);
    };
    const auto live = [&] { return runtime.world.get<sdk::Sky3D>(runtime.world.find("sky")); };
    Frame frame;
    const int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    const auto at = [&](const std::vector<uint16_t> &pixels, int x, int y) { return pixels[size_t(y) * size_t(width) + size_t(x)]; };
    constexpr uint16_t red = 31, green = 63 << 5, blue = 31 << 11;
    const auto ahead = looking({0, 0, 5}, {0, 0, 0});

    CHECK(load("picture=assets/sky.png\n"));
    const auto picture = frame.capture(runtime.scene, &ahead);
    CHECK(at(picture, 2, 2) == red && at(picture, width - 3, 2) == green && at(picture, 2, height - 3) == blue);
    CHECK(replayed(runtime, frame, ahead) == picture);
    // It never comes nearer, and the far plane does not cut it.
    auto away = looking({900, 250, 5}, {900, 250, 0});
    away.far_plane = 1;
    CHECK(frame.capture(runtime.scene, &away) == picture);
    // A quarter turn to the left brings what was on the right to the middle.
    sdk::Error3D error;
    const auto allocations = test_support::allocations;
    live()->picture_yaw = 90;
    CHECK(runtime.scene.render(frame.surface, error, &ahead));
    CHECK(frame.storage[Frame::guards + size_t(height / 4) * size_t(width) + 2] == green);
    live()->picture_yaw = 0;
    live()->picture_speed = 90;
    runtime.step(100);
    CHECK(runtime.scene.render(frame.surface, error, &ahead));
    CHECK(frame.storage[Frame::guards + size_t(height / 4) * size_t(width) + 2] == green);
    live()->picture_smooth = true;
    CHECK(runtime.scene.render(frame.surface, error, &ahead));
    CHECK(test_support::allocations == allocations);

    // Only the upper half: below the horizon its colours fade into their average.
    CHECK(load("picture=assets/upper.png\n"));
    const auto upper = frame.capture(runtime.scene, &ahead);
    // No line at the horizon: just below it the colour has hardly changed.
    CHECK(at(upper, 2, 2) == red && (at(upper, 2, height / 2 + 1) & 31) >= 28);
    const auto down = looking({0, 0, 5}, {0, -4, 4});
    const auto ground = frame.capture(runtime.scene, &down);
    const auto middle = at(ground, width / 2, height / 2);
    CHECK((middle & 31) >= 15 && (middle & 31) <= 16 && (middle >> 5 & 63) >= 31 && (middle >> 5 & 63) <= 32 && middle >> 11 == 0);

    // Another picture has to be loaded first.
    std::strcpy(live()->picture, "assets/sky.png");
    CHECK(!runtime.scene.render(frame.surface, error, &ahead) && error == sdk::Error3D::InvalidTexture);
    CHECK(std::strstr(runtime.scene.last_error().message, "preload_sky_picture"));
    CHECK(runtime.scene.preload_sky_picture("assets/sky.png", runtime.error));
    CHECK(frame.capture(runtime.scene, &ahead) == picture);
    *live()->picture = 0;
    CHECK(frame.capture(runtime.scene, &ahead) != picture);

    CHECK(!load("picture=assets/gone.png\n") && std::strstr(runtime.error.file, "gone.png"));
    CHECK(!load("picture=assets/square.png\n") && std::strstr(runtime.error.message, "twice as wide as high"));
    CHECK(!load("picture=assets/sky.png sky_g=256\n"));
  }

  void clouds_drift_over_a_painted_sky_when_asked() {
    Runtime runtime;
    runtime.project.put("assets/sky.png", halves_png(128, 64));
    const std::string text = "scene 1 Drift\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\nentity sky\n Sky3D picture=assets/sky.png clouds=";
    runtime.project.put("drift.scene", text + ".6 cloud_speed=40\n");
    runtime.project.put("still.scene", text + "0\n");
    const auto up = looking({0, 0, 5}, {0, 1, 0});
    Frame frame;
    CHECK(runtime.scenes.load("still.scene", runtime.error));
    const auto bare = frame.capture(runtime.scene, &up);
    CHECK(runtime.scenes.load("drift.scene", runtime.error));
    CHECK(frame.capture(runtime.scene, &up) == bare);
    runtime.step(20);
    CHECK(frame.capture(runtime.scene, &up) == bare);
    auto *sky = runtime.world.get<sdk::Sky3D>(runtime.world.find("sky"));
    sky->picture_clouds = true;
    const auto first = frame.capture(runtime.scene, &up);
    runtime.step(20);
    const auto second = frame.capture(runtime.scene, &up);
    CHECK(replayed(runtime, frame, up) == second);
    const size_t half = bare.size() / 2;
    size_t covered = 0, moved = 0, below = 0;
    for(size_t i = 0; i < bare.size(); ++i) {
      covered += first[i] != bare[i];
      moved += second[i] != first[i];
      // The horizon is in the lower half of this view; only the picture is below it.
      below += bare[i] == 31 << 11 && (i < half || first[i] != bare[i] || second[i] != bare[i]);
    }
    CHECK(covered > bare.size() / 8 && moved > bare.size() / 16 && below == 0);
  }

  void clouds_take_a_style_and_a_shape() {
    auto roomy = config();
    roomy.renderer.resource_budget_bytes = 256 * 1024;
    Runtime runtime(roomy);
    runtime.project.put("assets/dots.png", test_support::rgba_png(32, 32, [](unsigned x, unsigned y) {
      const int dx = int(x) - 16, dy = int(y) - 16, grey = dx * dx + dy * dy < 90 ? 255 : 0;
      return std::array<int, 4>{grey, grey, grey, 255};
    }));
    runtime.project.put("assets/odd.png", test_support::rgba_png(3, 3, [](unsigned, unsigned) { return std::array<int, 4>{255, 255, 255, 255}; }));
    const auto up = looking({0, 0, 5}, {0, 2, 0});
    Frame frame;
    const auto picture = [&](const std::string &style) {
      runtime.project.put("style.scene", "scene 1 Style\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\nentity sky\n Sky3D time=12 clouds=.5" + style + "\n");
      CHECK(runtime.scenes.load("style.scene", runtime.error));
      return frame.capture(runtime.scene, &up);
    };
    const auto usual = picture("");
    CHECK(picture(" cloud_softness=1 cloud_detail=.5 cloud_size=1 cloud_shade_r=255 cloud_shade_g=255 cloud_shade_b=255") == usual);
    for(const char *style : {" cloud_softness=0", " cloud_detail=0", " cloud_size=.5", " cloud_shade_g=0", " cloud_picture=assets/dots.png"})
      CHECK(picture(style) != usual);
    auto *sky = runtime.world.get<sdk::Sky3D>(runtime.world.find("sky"));
    sdk::Error3D error;
    std::strcpy(sky->cloud_picture, "assets/new.png");
    CHECK(!runtime.scene.render(frame.surface, error, &up) && error == sdk::Error3D::InvalidTexture);
    runtime.project.put("assets/new.png", solid_png(8, 0, 0, 0));
    CHECK(runtime.scene.preload_cloud_picture("assets/new.png", runtime.error));
    CHECK(runtime.scene.render(frame.surface, error, &up));
    sky->cloud_size = 0;
    CHECK(!runtime.scene.render(frame.surface, error, &up) && error == sdk::Error3D::InvalidRenderOptions);
    for(const char *image : {"gone", "odd"}) {
      runtime.project.put("bad.scene", std::string("scene 1 Bad\nentity sky\n Sky3D cloud_picture=assets/") + image + ".png\n" + camera_light);
      CHECK(!runtime.scenes.load("bad.scene", runtime.error) && std::strstr(runtime.error.file, image));
    }
  }

  void fog_and_metal_take_the_skys_colours() {
    auto roomy = config();
    roomy.renderer.resource_budget_bytes = 256 * 1024;
    Runtime runtime(roomy);
    runtime.project.put("assets/blue.png", test_support::rgba_png(64, 32, [](unsigned, unsigned) { return std::array<int, 4>{0, 0, 255, 255}; }));
    runtime.project.put("assets/white.material.json", "{\"version\":1,\"color\":[255,255,255]}");
    Frame frame;
    const auto colour = [&](const std::string &card, const std::string &sky) {
      runtime.project.put("taken.scene", "scene 1 Taken\nentity hero\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json lighting=0 "
        "material=assets/white.material.json" + card + "entity sky\n Sky3D time=12 clouds=0" + sky + "\n" + camera_light);
      CHECK(runtime.scenes.load("taken.scene", runtime.error));
      sdk::Error3D error;
      CHECK(runtime.scene.render(frame.surface, error));
      return centre(frame);
    };
    const std::string fog = "\nentity fog\n Fog3D start=.1 end=.2\n", metal = " reflection=6\n";
    for(const auto &card : {fog, metal}) {
      const auto plain = colour(card, ""), white = colour(card, " horizon_r=255 sky_g=255 cloud_b=255 ground_r=255");
      CHECK(same(plain, white) && plain.b > plain.r && plain.r > 15);
      const auto red = colour(card, " horizon_r=255 horizon_g=0 horizon_b=0 ground_g=0 ground_b=0 sky_g=0 sky_b=0");
      CHECK(red.r > 24 && red.g <= 1 && red.b <= 1);
      const auto painted = colour(card, " picture=assets/blue.png");
      CHECK(painted.r <= 1 && painted.g <= 1 && painted.b >= 30);
    }
  }

  void light_beam3d_turns_about_its_axis_and_fades_along_it() {
    Runtime runtime;
    // One hangs down, the other leans to the side by 60 degrees.
    runtime.project.put("beams.scene", "scene 1 Beams\nentity down\n Transform3D x=-1.5 y=1.5\n LightBeam3D strength=1\n"
      "entity leaning\n Transform3D x=.5 y=1.2 rotation_z=.5 rotation_w=.8660254\n LightBeam3D length=2 start_width=.2 end_width=.8 strength=1\n"
      "entity torch\n Transform3D y=-1 rotation_y=.5 rotation_w=.8660254\n LightBeam3D length=2 strength=1 forward=true\n" + camera_light);
    CHECK(runtime.scenes.load("beams.scene", runtime.error));
    CHECK(runtime.scene.has_geometry());
    Frame frame;
    for(const auto &camera : {looking({0, 0, 5}, {0, 0, 0}), looking({4, 2, 3}, {0, 0, 0}), looking({-3, -2, 2}, {0, .5f, 0}), looking({1, .5f, -6}, {0, 0, 0})}) {
      const auto picture = frame.capture(runtime.scene, &camera);
      CHECK(channels(picture).red > 0);
      CHECK(replayed(runtime, frame, camera) == picture);
      for(const char *name : {"down", "leaning", "torch"}) {
        const auto index = runtime.document_index(runtime.world.find(name));
        const auto &beam = *runtime.world.get<sdk::LightBeam3D>(runtime.world.find(name));
        sdk::Vec3D corner[4];
        sdk::Affine3D world;
        CHECK(runtime.scene.billboard_corners(index, sdk::SceneBillboardKind3D::Beam, camera, corner));
        CHECK(!runtime.scene.billboard_corners(index, sdk::SceneBillboardKind3D::Decal, camera, corner));
        CHECK(runtime.scene.world_transform(index, world));
        const auto lamp = sdk::affine3d_point(world, {0, 0, 0}), end = sdk::affine3d_point(world, beam.forward ? sdk::Vec3D{0, 0, -beam.length} : sdk::Vec3D{0, -beam.length, 0});
        const auto middle = [&](int a, int b) { return sdk::Vec3D{(corner[a].x + corner[b].x) / 2, (corner[a].y + corner[b].y) / 2, (corner[a].z + corner[b].z) / 2}; };
        CHECK(near(middle(2, 3).x, lamp.x) && near(middle(2, 3).y, lamp.y) && near(middle(2, 3).z, lamp.z));
        CHECK(near(middle(0, 1).x, end.x) && near(middle(0, 1).y, end.y) && near(middle(0, 1).z, end.z));
        const auto across = sdk::vec3d_subtract(corner[1], corner[0]), to_eye = sdk::vec3d_subtract(camera.position, lamp);
        CHECK(std::fabs(sdk::vec3d_dot(across, to_eye)) < 1e-4);
        CHECK(near(float(std::sqrt(sdk::vec3d_dot(across, across))), beam.end_width));
      }
    }
    // Along the axis there is nothing to see, and nothing fails.
    auto *leaning = runtime.world.get<sdk::LightBeam3D>(runtime.world.find("leaning"));
    leaning->visible = false;
    runtime.world.get<sdk::LightBeam3D>(runtime.world.find("torch"))->visible = false;
    for(const float height : {6.f, 1.5f, 0.f, -5.f}) {
      const auto camera = looking({-1.5f, height, 0}, {-1.5f, height - 1, 0}, {0, 0, -1});
      const auto picture = frame.capture(runtime.scene, &camera);
      CHECK(std::all_of(picture.begin(), picture.end(), [&](uint16_t pixel) { return pixel == picture.front(); }));
      CHECK(replayed(runtime, frame, camera) == picture);
      sdk::Vec3D corner[4];
      CHECK(runtime.scene.billboard_corners(runtime.document_index(runtime.world.find("down")), sdk::SceneBillboardKind3D::Beam, camera, corner));
    }
  }
  void light_beam3d_takes_live_values_without_allocating() {
    Runtime runtime;
    const auto text = [](const char *fields) {
      return std::string("scene 1 Beam\nentity beam\n Transform3D y=1.5\n LightBeam3D strength=1") + fields + "\n" + camera_light;
    };
    runtime.project.put("thin.scene", text(""));
    runtime.project.put("wide.scene", text(" start_width=1.5 end_width=.5"));
    runtime.project.put("large.scene", text(" start_width=.6 end_width=2"));
    runtime.project.put("none.scene", text(" start_width=0 end_width=0"));
    Frame frame;
    std::vector<uint16_t> expected[3];
    const char *const names[] = {"wide.scene", "large.scene", "thin.scene"};
    for(int i = 0; i < 3; ++i) {
      CHECK(runtime.scenes.load(names[i], runtime.error));
      expected[i] = frame.capture(runtime.scene);
    }
    CHECK(expected[0] != expected[1] && expected[1] != expected[2] && expected[0] != expected[2]);
    auto *beam = runtime.world.get<sdk::LightBeam3D>(runtime.world.find("beam"));
    const sdk::LightBeam3D thin = *beam;
    const auto camera = looking({0, 0, 5}, {0, 0, 0});
    sdk::ScenePacket3D packet;
    sdk::Error3D error;
    CHECK(runtime.scene.record(packet, error, &camera));
    const float widths[3][2] = {{1.5f, .5f}, {.6f, 2}, {thin.start_width, thin.end_width}};
    for(const bool recorded : {false, true})
      for(int i = 0; i < 3; ++i) {
        beam->start_width = widths[i][0];
        beam->end_width = widths[i][1];
        const auto allocations = test_support::allocations;
        runtime.step();
        if(recorded) CHECK(runtime.scene.record(packet, error) && runtime.scene.execute(packet, frame.surface, nullptr, error));
        else CHECK(runtime.scene.render(frame.surface, error));
        CHECK(test_support::allocations == allocations);
        CHECK(std::equal(expected[i].begin(), expected[i].end(), frame.storage.begin() + Frame::guards));
      }
    beam->strength = 0;
    const auto dark = frame.capture(runtime.scene);
    CHECK(channels(dark).red == 0);
    *beam = thin;
    beam->visible = false;
    CHECK(frame.capture(runtime.scene) == dark);
    *beam = thin;
    beam->r = beam->g = 0;
    const auto blue = channels(frame.capture(runtime.scene));
    CHECK(blue.blue > 0 && blue.red == 0 && blue.green == 0);
    beam->length = 0;
    CHECK(!runtime.scene.render(frame.surface, error) && error == sdk::Error3D::InvalidRenderOptions);
    *beam = thin;
    CHECK(frame.capture(runtime.scene) == expected[2]);
    CHECK(!runtime.scenes.load("none.scene", runtime.error));
    // Beams count as draws.
    std::string many = "scene 1 Many\n" + camera_light;
    for(int i = 0; i < 9; ++i) many += "entity beam" + std::to_string(i) + "\n Transform3D\n LightBeam3D\n";
    runtime.project.put("many.scene", many);
    CHECK(!runtime.scenes.load("many.scene", runtime.error));
    CHECK(frame.capture(runtime.scene) == expected[2]);
  }
  void light_beam3d_is_hidden_by_walls_rooms_and_fog() {
    Runtime runtime;
    const std::string beam = "entity beam\n Transform3D y=1.5\n LightBeam3D strength=1\n",
      wall = "entity wall\n Transform3D x=-1 z=1\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n",
      haze = "entity haze\n Fog3D use_sky_color=false r=0 g=0 b=0 start=";
    const auto draw = [&](const std::string &text) {
      runtime.project.put("hidden.scene", "scene 1 Hidden\n" + text + camera_light);
      CHECK(runtime.scenes.load("hidden.scene", runtime.error));
      Frame frame;
      return frame.capture(runtime.scene);
    };
    const auto open = draw(beam), blocked = draw(beam + wall), bare = draw(wall);
    unsigned covered = 0;
    for(size_t i = 0; i < bare.size(); ++i) {
      if(bare[i]) { CHECK(blocked[i] == bare[i]); covered += open[i] != 0; }
      else CHECK(blocked[i] == open[i]);
    }
    CHECK(covered > 20);
    const auto hazy = channels(draw(beam + haze + "2 end=8\n")), thick = channels(draw(beam + haze + "1 end=4\n"));
    CHECK(hazy.green > 0 && hazy.green < channels(open).green * 3 / 4);
    CHECK(thick.green == 0);

    Frame frame;
    draw("entity near\n Transform3D z=5\n Zone3D half_x=4 half_y=3 half_z=3\nentity far\n Transform3D z=-2\n Zone3D half_x=4 half_y=3 half_z=3\n"
         "entity door\n Transform3D z=1.5\n Portal3D zone_a=@near zone_b=@far width=4 height=4\n"
         "entity beam\n Transform3D y=1 z=-2\n LightBeam3D strength=1\n" + wall);
    const auto through = frame.capture(runtime.scene);
    CHECK(channels(through).green > 0);
    runtime.world.get<sdk::Portal3D>(runtime.world.find("door"))->open = false;
    runtime.step();
    CHECK(channels(frame.capture(runtime.scene)).green == 0);
  }
  void beams_and_water_can_be_picked_where_they_show() {
    Runtime runtime;
    runtime.project.put("assets/panel.ui.json","{\"width\":16,\"height\":16,\"initial_focus\":\"go\",\"widgets\":["
      "{\"id\":\"go\",\"kind\":\"button\",\"x\":0,\"y\":0,\"w\":16,\"h\":16,\"text\":\"\"}]}");
    runtime.project.put("pick.scene", "scene 1 Pick\nentity beam\n Transform3D y=1.5\n LightBeam3D strength=1\n"
      "entity pond\n Transform3D x=6 rotation_y=.38268343 rotation_w=.92387953\n Water3D size_x=4 size_z=2\n"
      "entity screen\n Transform3D z=-1\n Ui3D asset=assets/panel.ui.json width=2 height=2\n" + camera_light);
    CHECK(runtime.scenes.load("pick.scene", runtime.error));
    const auto name_at = [&](const sdk::Camera3DValue &camera, float x, float y) {
      sdk::ScenePick3D hit;
      sdk::Error3D error;
      const bool found = runtime.scene.pick(camera, x, y, 200, 200, hit, error);
      CHECK(error == sdk::Error3D::None);
      if(!found) return std::string();
      for(const char *name : {"beam", "pond", "screen"})
        if(hit.document_index == runtime.document_index(runtime.world.find(name))) return std::string(name);
      return std::string("other");
    };
    const auto ahead = looking({0, 0, 5}, {0, 0, 0});
    CHECK(name_at(ahead, 100, 85) == "beam");
    // Past its faint edge, and beside everything.
    CHECK(name_at(ahead, 118, 85) == "screen");
    CHECK(name_at(ahead, 180, 85).empty());
    // The button behind the beam still works.
    sdk::Error3D error;
    runtime.scene.pointer(ahead, 100, 85, 200, 200, true, error);
    CHECK(runtime.scene.pointer(ahead, 100, 85, 200, 200, false, error).id == "go");

    const auto index = runtime.document_index(runtime.world.find("pond"));
    const auto above = looking({6, 6, .01f}, {6, 0, 0}), below = looking({6, -6, .01f}, {6, 0, 0});
    sdk::Vec3D corner[4];
    CHECK(runtime.scene.billboard_corners(index, sdk::SceneBillboardKind3D::Water, above, corner));
    CHECK(!runtime.scene.billboard_corners(index, sdk::SceneBillboardKind3D::Beam, above, corner));
    auto *pond = runtime.world.get<sdk::Water3D>(runtime.world.find("pond"));
    for(const bool round : {false, true}) {
      pond->round = round;
      for(const auto &point : corner) {
        // Just inside a corner; round water does not reach there.
        sdk::ProjectPoint3D screen;
        const sdk::Vec3D inside{6 + (point.x - 6) * .95f, 0, point.z * .95f}, outside{6 + (point.x - 6) * 1.05f, 0, point.z * 1.05f};
        CHECK(sdk::project_point3d(inside, above, 200, 200, screen));
        CHECK(name_at(above, screen.x, screen.y) == (round ? "" : "pond"));
        CHECK(sdk::project_point3d(outside, above, 200, 200, screen));
        CHECK(name_at(above, screen.x, screen.y).empty());
      }
      CHECK(name_at(above, 100, 100) == "pond");
      CHECK(name_at(below, 100, 100).empty());
    }
    pond->visible = false;
    CHECK(name_at(above, 100, 100).empty());
  }
  void water3d_is_level_and_shares_depth_with_the_scene() {
    Runtime runtime;
    const std::string floor = "entity floor\n Transform3D y=-1 rotation_x=-.70710678 rotation_w=.70710678 scale_x=2 scale_y=2\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n",
      // The same place and size as the floor; the parent tilts it, which water ignores.
      pond = "entity stand\n Transform3D y=-1 rotation_x=.1 rotation_w=.99498744\nentity pond\n Transform3D\n Parent3D parent=@stand\n Water3D size_x=4 size_z=4\n";
    runtime.project.put("floor.scene", "scene 1 Floor\n" + floor + camera_light);
    runtime.project.put("pond.scene", "scene 1 Pond\n" + pond + camera_light);
    sdk::Error3D error;
    CHECK(runtime.scene.set_depth_capture(true, error));
    Frame frame;
    const auto depth = [&](const char *scene) {
      CHECK(runtime.scenes.load(scene, runtime.error));
      const auto camera = looking({0, 1, 5}, {0, -1, 0});
      const auto picture = frame.capture(runtime.scene, &camera);
      const auto *captured = runtime.scene.depth_capture();
      std::vector<uint16_t> result(captured, captured + picture.size());
      CHECK(replayed(runtime, frame, camera) == picture);
      return result;
    };
    const auto mesh = depth("floor.scene"), water = depth("pond.scene");
    const int width = sdk::Renderer3D::render_width();
    int compared = 0;
    for(size_t i = size_t(width); i + size_t(width) < mesh.size(); ++i) {
      if(!mesh[i] || !mesh[i - 1] || !mesh[i + 1] || !mesh[i - size_t(width)] || !mesh[i + size_t(width)]) continue;
      CHECK(std::abs(int(mesh[i]) - int(water[i])) <= 1);
      ++compared;
    }
    CHECK(compared > 1000);
  }

  void decal3d_paints_a_placed_quad_with_the_image_alpha_as_coverage() {
    Runtime runtime;
    runtime.project.put("assets/split.png", split_alpha_png(4));
    // Floor at z=0 faces +z toward the camera at z=5. The decal is 2x2 world units centred on the
    // view, and its image is opaque on the left half only - so the paint must cover the left half of
    // that square and nothing on the right.
    const std::string source =
      "scene 1 Paint\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity floor\n Transform3D scale_x=6 scale_y=6\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      "entity mark\n Transform3D\n Decal3D texture=assets/split.png width=2 height=2 depth_bias=0.02\n";
    runtime.project.put("paint.scene", source);
    CHECK(runtime.scenes.load("paint.scene", runtime.error));
    Frame frame;
    const auto painted = frame.capture(runtime.scene);
    const auto width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    // An unlit white decal over the red floor: red material pixels read as (31,0,0) so blue is 0,
    // while painted texels read as white with blue at 31. Counting blue-full pixels per column
    // separates "a quad is there" from "the image's alpha decided where it is": the left column
    // sits over the image's opaque half, the right column over its transparent half.
    const auto painted_column = [&](unsigned column) {
      unsigned lit = 0;
      for(unsigned row = height / 2 - 8; row < height / 2 + 8; ++row)
        if((painted[size_t(row) * width + column] & 31u) == 31u) ++lit;
      return lit;
    };
    CHECK(painted_column(width / 2 - 12) == 16);
    CHECK(painted_column(width / 2 + 12) == 0);

    // Toggling visibility and opacity is live and costs nothing to allocate: a game fading a
    // scorch mark out is one field write per frame, not a reload.
    auto *decal = runtime.world.get<sdk::Decal3D>(runtime.world.find("mark"));
    CHECK(decal);
    decal->visible = false;
    runtime.step();
    const auto hidden = frame.capture(runtime.scene);
    CHECK(hidden != painted);
    unsigned hidden_lit = 0;
    for(unsigned row = height / 2 - 8; row < height / 2 + 8; ++row)
      if((hidden[size_t(row) * width + width / 2 - 12] & 31u) == 31u) ++hidden_lit;
    CHECK(hidden_lit == 0);
    decal->opacity = 0;
    decal->visible = true;
    runtime.step();
    CHECK(frame.capture(runtime.scene) == hidden);
    // Turning the mark back on is one field write and one step, with nothing allocated on the way.
    decal->opacity = 255;
    const auto allocations = test_support::allocations;
    runtime.step();
    CHECK(test_support::allocations == allocations);
    CHECK(frame.capture(runtime.scene) == painted);

    // An image the scene never loaded is refused at prepare, with the scene left as it was.
    runtime.project.put("missing.scene",
      "scene 1 Missing\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity mark\n Transform3D\n Decal3D texture=assets/gone.png\n");
    CHECK(!runtime.scenes.load("missing.scene", runtime.error));
    CHECK(std::strstr(runtime.error.file, "assets/gone.png"));
    CHECK(std::strstr(runtime.error.message, "missing"));
    CHECK(frame.capture(runtime.scene) == painted);
    CHECK(runtime.world.alive(runtime.world.find("mark")));

    // Picking reads the same alpha the renderer did. Project a point on each half of the decal's
    // quad, then pick the pixel a marker was drawn at: the opaque half answers mark, the
    // transparent half answers the floor behind it.
    sdk::Camera3DValue camera;
    camera.position = {0, 0, 5}; camera.target = {0, 0, 0}; camera.far_plane = 20;
    sdk::ProjectPoint3D point;
    sdk::ScenePick3D picked;
    sdk::Error3D failure;
    const auto w = sdk::Renderer3D::screen_width(), h = sdk::Renderer3D::screen_height();
    CHECK(runtime.scene.world_to_screen({-0.5f, 0.0f, 0.02f}, point));
    CHECK(runtime.scene.pick(camera, float(point.screen_x), float(point.screen_y), w, h, picked, failure));
    CHECK(entity_equal(picked.entity, runtime.world.find("mark")));
    CHECK(picked.distance > 0);
    CHECK(runtime.scene.world_to_screen({0.5f, 0.0f, 0}, point));
    CHECK(runtime.scene.pick(camera, float(point.screen_x), float(point.screen_y), w, h, picked, failure));
    CHECK(entity_equal(picked.entity, runtime.world.find("floor")));
  }

  void decal3d_is_declined_with_its_room_and_refuses_bad_authoring() {
    Runtime runtime;
    runtime.project.put("assets/split.png", split_alpha_png(4));
    // The same paint, but inside room_a. Closing the only door seals the room, and the decal has
    // to go with it - it is a draw like any other, bucketed by where it was authored.
    const std::string source =
      "scene 1 SealedPaint\nentity camera\n Transform3D z=8\n Camera3D far_plane=40\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity room_a\n Transform3D z=6\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity room_b\n Transform3D z=-2\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity door\n Transform3D z=1.5\n Portal3D zone_a=@room_a zone_b=@room_b width=2 height=2\n"
      "entity wall\n Transform3D x=-3 z=3 scale_x=.25 scale_y=.25\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
      "entity mark\n Transform3D z=-2\n Decal3D texture=assets/split.png width=1 height=1\n";
    runtime.project.put("sealed.scene", source);
    CHECK(runtime.scenes.load("sealed.scene", runtime.error));
    Frame frame;
    // The decal was authored inside room_b, so the shared zone pass takes it away with the room.
    const auto open = frame.capture(runtime.scene);
    CHECK(runtime.scene.zone_visible(runtime.world.find("room_b")));
    unsigned white_open = 0;
    for(const auto pixel : open) if((pixel & 31u) == 31u && ((pixel >> 5) & 63u) == 63u) ++white_open;
    CHECK(white_open > 0);

    auto *door = runtime.world.get<sdk::Portal3D>(runtime.world.find("door"));
    CHECK(door);
    const auto allocations = test_support::allocations;
    door->open = false;
    runtime.step();
    CHECK(test_support::allocations == allocations);
    const auto sealed = frame.capture(runtime.scene);
    CHECK(sealed != open);
    unsigned white_sealed = 0;
    for(const auto pixel : sealed) if((pixel & 31u) == 31u && ((pixel >> 5) & 63u) == 63u) ++white_sealed;
    CHECK(white_sealed == 0);
    door->open = true;
    runtime.step();
    CHECK(frame.capture(runtime.scene) == open);

    // Authored values the renderer could not draw are refused when the scene loads, and by the
    // validator as an author types them.
    struct { const char *fields; const char *reason; } cases[] {
      {"width=0", "Billboard dimensions must be finite, positive"},
      {"pivot_x=1.5", "Billboard pivots must be finite and within [0,1]"},
      {"alpha_cutoff=256", "Billboard opacity/cutoff must be 0..255"},
      {"blend=2", "Billboard opacity/cutoff must be 0..255"},
      {"filter=3", "Decal3D filter must be 0 (nearest) or 1 (pixel-art)"},
      {"depth_bias=-1", "Decal3D depth_bias must be a finite distance"},
      {"depth_bias=11", "Decal3D depth_bias must be a finite distance"},
      {"opacity=256", "Billboard opacity/cutoff must be 0..255"},
    };
    for(size_t index = 0; index < sizeof(cases) / sizeof(*cases); ++index) {
      const std::string name = "bad_decal_" + std::to_string(index) + ".scene";
      runtime.project.put(name.c_str(), std::string("scene 1 Bad\nentity camera\n Transform3D z=5\n"
        " Camera3D far_plane=20\nentity sun\n Transform3D\n Light3D intensity=1\nentity mark\n"
        " Transform3D\n Decal3D texture=assets/split.png ") + cases[index].fields + "\n");
      CHECK(!runtime.scenes.load(name.c_str(), runtime.error));
      CHECK(std::strstr(runtime.error.message, cases[index].reason));
    }
    sdk::Decal3D value;
    // An empty texture is legal: a pool entry waiting to be aimed at an image.
    CHECK(!sdk::validate_decal3d(value));
    std::strcpy(value.texture, "assets/split.png");
    CHECK(!sdk::validate_decal3d(value));
    // A path that escapes the project is the same refusal the other path fields give.
    std::strcpy(value.texture, "../outside.png");
    CHECK(sdk::validate_decal3d(value));
    std::strcpy(value.texture, "assets/split.png");
    value.depth_bias = 10;
    CHECK(!sdk::validate_decal3d(value));
    value.depth_bias = -1;
    CHECK(sdk::validate_decal3d(value));
  }

  void decal3d_swaps_live_values_without_a_reload_and_reports_structure_change() {
    Runtime runtime;
    runtime.project.put("assets/split.png", split_alpha_png(4));
    runtime.project.put("assets/red2.png", solid_png(2, 255, 0, 0));
    runtime.project.put("live.scene",
      "scene 1 Live\nentity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
      "entity sun\n Transform3D\n Light3D intensity=1\n"
      "entity mark\n Transform3D\n Decal3D texture=assets/split.png width=2 height=2\n");
    CHECK(runtime.scenes.load("live.scene", runtime.error));
    const auto mark = runtime.world.find("mark");
    auto *decal = runtime.world.get<sdk::Decal3D>(mark);
    CHECK(decal);
    Frame frame;
    const auto painted = frame.capture(runtime.scene);
    // Size, pivot, tint, cutoff and bias all reach the renderer without a reload and without
    // allocating, which is the whole point of pooling decals in a game.
    decal->width = 4; decal->pivot_x = 0; decal->r = 0; decal->alpha_cutoff = 200; decal->depth_bias = 1;
    const auto allocations = test_support::allocations;
    runtime.step();
    CHECK(test_support::allocations == allocations);
    const auto tuned = frame.capture(runtime.scene);
    CHECK(tuned != painted);
    // Choosing a different image is a structure change, not a live one: the GPU texture was picked
    // when the scene loaded.
    std::strcpy(decal->texture, "assets/red2.png");
    sdk::Error3D failure;
    CHECK(!runtime.scene.render(frame.surface, failure));
    CHECK(std::strstr(runtime.scene.last_error().message, "asset path changed"));
    // Restoring the path makes the scene renderable again with the texture it already prepared.
    std::strcpy(decal->texture, "assets/split.png");
    CHECK(frame.capture(runtime.scene) == tuned);
    // The depth_bias the author set floats the quad off the floor it shares with a mesh; the
    // corners the editor and picking read carry the same offset the renderer drew.
    sdk::Camera3DValue camera;
    camera.position = {0, 0, 5}; camera.target = {0, 0, 0};
    sdk::Vec3D corners[4];
    const auto index = runtime.document_index(mark);
    CHECK(runtime.scene.billboard_corners(index, sdk::SceneBillboardKind3D::Decal, camera, corners));
    CHECK(near(corners[0].z, 1.0f));
    CHECK(near(corners[1].x - corners[0].x, 4.0f));
    CHECK(!runtime.scene.billboard_corners(index, sdk::SceneBillboardKind3D::Sprite, camera, corners));
    CHECK(!runtime.scene.billboard_corners(index, sdk::SceneBillboardKind3D::Ui, camera, corners));
  }

int main() {
  a_flat_camera_sees_the_same_from_any_distance();
  a_flat_camera_sees_effects_the_same_from_any_distance();
  a_flat_camera_sees_into_every_room_in_view();
  a_flat_camera_moves_in_whole_pixels_and_keeps_the_character_steady();
  saved_mesh_options_reach_rendering_preview_and_picking();
  mesh_tint_texture_and_vertex_colours_switch_live_without_allocating();
  reflections_come_from_components_and_materials_and_switch_live();
  ambient_level_scales_lit_brightness();
  new_runtime_components_require_prepared_entities();
  scene_directional_shadows_reflect_parented_runtime_changes_and_restore();
  sprite_animation_uses_simulation_clock_and_rejects_unknown_clips();
  world_ui_ray_mapping_respects_cutout_black_flip_and_occlusion();
  billboard_bounds_keep_component_identity();
  retained_snapshot_reuses_validated_assets_only_in_the_same_generation();
  kinematic_snapshot_restores_published_velocity();
  restore_validates_prefabs_without_drawing_authored_placements();
  rollback_preserves_world_and_actual_render();
  combined_capacity_failure_releases_staged_instances();
  resource_budget_failure_preserves_published_resources();
  shared_views_render_only_their_instances_and_retire_owners();
  same_source_snapshot_stages_effective_asset_paths_and_rebinds();
  update_owns_motion_pause_step_and_bounded_debt();
  stationary_updates_observe_live_edits_and_reject_invalid_values();
  stationary_physics_updates_observe_live_targets_and_geometry();
  hierarchy_preserves_shear_in_queries_and_actual_render();
  invalid_hierarchies_are_transactional_and_runtime_cycles_recover();
  moved_ancestors_carry_their_unmoved_descendants();
  poses_recover_in_full_after_a_failed_refresh();
  physics_falls_rests_and_publishes_without_render_advancing();
  physics_impulses_publish_local_poses_and_velocity();
  kinematic_motion_reaches_physics_targets_in_parent_space();
  invalid_physics_loads_preserve_active_simulation_and_pending_force();
  physics_reset_restore_reload_rebinds_and_discards_old_world();
  authored_joints_hold_retarget_and_release_published_bodies();
  authored_rope_renders_and_simulation_moves_its_segments();
  rope_segments_follow_rope3d_options_not_the_mesh_renderer();
  zone_graph_decodes_and_edits_live_without_changing_a_frame();
  zone_graph_rejects_bad_authored_links();
  zone_pass_narrows_the_view_through_each_door();
  zone_pass_declines_a_sealed_room_and_restores_it();
  point_light_slots_take_more_than_four_and_choose_the_strongest();
  spot_lights_follow_their_entity_and_the_strongest_ones_shine();
  scenes_without_zones_are_unchanged_by_the_pass();
  lod3d_levels_are_prepared_at_load_and_swap_without_reading_or_allocating();
  animator3d_skinned_mesh_poses_off_the_simulation_clock_without_allocating();
  animator3d_fades_between_clips_without_a_jump_or_an_allocation();
  metal_follows_a_fading_animation();
  animator3d_plays_an_upper_body_clip_over_the_body();
  ragdoll_starts_from_the_middle_of_a_fade();
  round_shadow_finds_the_ground_below_its_entity();
  round_shadow_is_checked_at_load();
  ragdoll_falls_onto_the_scene_colliders_and_rests();
  ragdoll_stays_put_when_its_entity_is_moved();
  stopping_a_ragdoll_resumes_the_clip_where_it_stood();
  ragdolls_are_refused_beyond_their_budget_and_without_a_rig();
  limp_field_drops_with_the_authored_tuning_and_stands_up_again();
  code_started_ragdolls_agree_with_the_limp_field();
  limp_in_a_loaded_scene_falls_on_the_first_step();
  limp_waits_for_a_free_body_while_the_clip_plays_on();
  ragdoll3d_is_checked_at_load_and_while_playing();
  ragdoll3d_round_trips_and_defaults_to_the_code_settings();
  animator3d_rigid_primitives_share_geometry_and_record_independent_poses();
  animator3d_skips_skinning_when_hidden_and_catches_up_when_shown();
  unchanged_bands_are_reused_only_when_the_scene_asks();
  animator3d_refuses_rigs_it_cannot_afford_or_resolve();
  animator3d_validator_bounds_the_component();
  light_beam3d_turns_about_its_axis_and_fades_along_it();
  light_beam3d_takes_live_values_without_allocating();
  light_beam3d_is_hidden_by_walls_rooms_and_fog();
  beams_and_water_can_be_picked_where_they_show();
  water3d_is_level_and_shares_depth_with_the_scene();
  lod3d_levels_share_the_scene_draw_budget();
  lod3d_rejects_authored_values_it_cannot_swap_between();
  spatial_queries_answer_from_shapes_and_filter_by_category();
  turned_shapes_are_found_at_their_far_end();
  collider_masks_filter_bodies_and_the_entity_queries();
  category_and_pose_edits_change_query_answers_without_a_reload();
  character_controller_walks_climbs_falls_and_jumps_through_the_level();
  trigger_volumes_report_each_change_once_and_cost_nothing_to_stay_in();
  world_to_screen_and_pick_agree_on_where_an_entity_is();
  camera_rig_aims_the_view_and_pulls_in_to_a_wall_without_any_game_code();
  third_person_camera_rig_pulls_in_to_a_wall_and_refuses_bad_authoring();
  spatial_query_inputs_are_refused_before_they_can_guess();
  decal3d_paints_a_placed_quad_with_the_image_alpha_as_coverage();
  decal3d_is_declined_with_its_room_and_refuses_bad_authoring();
  decal3d_swaps_live_values_without_a_reload_and_reports_structure_change();
  uv_scroll_wraps_on_the_simulation_clock_without_touching_shared_art();
  scene_post_effects_grade_the_frame_and_spread_highlights_without_allocating();
  the_day_runs_on_the_simulation_clock_and_follows_live_edits();
  a_painted_sky_surrounds_the_camera();
  clouds_drift_over_a_painted_sky_when_asked();
  clouds_take_a_style_and_a_shape();
  fog_and_metal_take_the_skys_colours();
}
