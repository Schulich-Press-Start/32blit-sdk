// The editor's collision outlines against the running game: its physics bodies, its queries, its character movement and
// its triggers, each with an offset, a turn, a scale and a parent.
#include "../collision_shape_3d.hpp"
#include "../../libs/game_scene/project_assets.hpp"
#include "../../libs/game_scene/scene_3d.hpp"
#include "../../libs/world/three_d_components.hpp"
#include "check.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {
  using namespace editor;
  using namespace view3d;

  constexpr const char *wedge = R"({"version":1,"vertices":[[-0.6,-0.5,-0.4,0,1,0,0,0],[0.7,-0.5,-0.4,0,1,0,0,0],)"
    R"([-0.6,-0.5,0.8,0,1,0,0,0],[0.7,-0.5,0.8,0,1,0,0,0],[-0.6,0.5,-0.4,0,1,0,0,0],[0.7,0.5,-0.4,0,1,0,0,0]],)"
    R"("primitives":[{"indices":[0,1,2,1,3,2]}]})";

  // A loaded, running scene without a renderer pass.
  struct Game {
    test::TemporaryFolder folder{"blit-collision-shape"};
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::World world{16};
    sdk::ComponentPool<sdk::Name> names{world, 16};
    sdk::ComponentPool<sdk::Transform3D> transforms{world, 16};
    sdk::ComponentPool<sdk::Parent3D> parents{world, 16};
    sdk::ComponentPool<sdk::Camera3D> cameras{world, 16};
    sdk::ComponentPool<sdk::RigidBody3D> bodies{world, 16};
    sdk::ComponentPool<sdk::Collider3D> colliders{world, 16};
    sdk::ComponentPool<sdk::CharacterController3D> controllers{world, 16};
    sdk::ComponentPool<sdk::TriggerVolume3D> triggers{world, 16};
    sdk::Scene3D scene;
    sdk::SceneRuntime scenes;
    std::vector<std::shared_ptr<const std::string>> sources;
    uint32_t time = 1000;

    static sdk::Scene3DConfig config() {
      sdk::Scene3DConfig result;
      result.renderer = {8, 8, 8, 64 * 1024, {0, 0, 0}};
      result.max_objects = 16;
      result.max_draws = 8;
      return result;
    }
    explicit Game(const std::string &text) : scene(config()), scenes(world, {16, 160, 768, 4}, {this, read, finish, prepare, nullptr}) {
      std::filesystem::create_directory(folder.root / "assets");
      std::ofstream(folder.root / "assets/wedge.mesh.json") << wedge;
      std::ofstream(folder.root / "test.scene") << "scene 1 Test\nentity camera\n  Transform3D z=50\n  Camera3D\n" << text;
      assets = std::make_shared<sdk::ProjectAssets>(folder.root);
      sdk::SceneError error;
      if(!scenes.load("test.scene", error)) std::fprintf(stderr, "%s\n", error.message);
      CHECK(!*error.message);
    }
    static bool read(void *context, std::string_view path, std::string_view &text) {
      auto &self = *static_cast<Game *>(context);
      self.sources.push_back(self.assets->text(path));
      text = *self.sources.back();
      return true;
    }
    static bool prepare(void *context, const sdk::SceneDocument &document, sdk::SceneError &error) {
      auto &self = *static_cast<Game *>(context);
      return self.scene.prepare(document, self.assets, error);
    }
    static void finish(void *context, bool success) noexcept {
      auto &self = *static_cast<Game *>(context);
      self.scene.finish(success, success ? &self.scenes : nullptr);
      if(success) self.scene.reset_clock(self.time);
      self.sources.clear();
    }
    uint32_t index(const char *name) {
      const auto entity = world.find(name);
      for(uint32_t i = 0; i < scenes.object_binding_count(); ++i)
        if(scenes.object_binding(i).index() == entity.index() && scenes.object_binding(i).generation() == entity.generation()) return i;
      CHECK(false);
      return 0;
    }
    sdk::Affine3D pose(const char *name) { sdk::Affine3D result; CHECK(scene.world_transform(index(name), result)); return result; }
    sdk::Affine3D parent(const char *name) { sdk::Affine3D result; CHECK(scene.parent_transform(index(name), result)); return result; }

    // Whether the physics solver finds the subject's body at a point.
    bool solid_at(Vec point) {
      auto &physics = *scene.physics();
      sdk::PhysicsError3D error;
      sdk::PhysicsBodyDesc3D probe;
      probe.shape = sdk::PhysicsShape3D::Sphere;
      probe.radius = .004f;
      probe.pose.position = point;
      probe.gravity_scale = 0;
      probe.trigger = true;
      probe.can_sleep = false;
      const auto body = physics.create_body(probe, error);
      CHECK(body && physics.update(physics.fixed_step(), error));
      bool touched = false;
      for(uint16_t i = 0; i < physics.contact_count(); ++i) {
        sdk::PhysicsContact3D contact;
        touched |= physics.contact(i, contact) && contact.real;
      }
      CHECK(physics.destroy(body, error));
      return touched;
    }
  };

  Vec middle(const std::vector<Vec> &points) {
    Vec sum{};
    for(const Vec &p : points) sum = add(sum, p);
    return mul(sum, 1.f / float(points.size()));
  }
  bool near(float a, float b, float tolerance = .002f) { return std::fabs(a - b) <= tolerance; }

  constexpr const char *turned = " x=1 y=2 z=-3 rotation_x=0.2 rotation_y=0.4 rotation_z=-0.3 rotation_w=0.84261497";
  const std::string even_parent = "entity holder\n  Transform3D x=2 y=-1 z=1 rotation_y=0.6 rotation_w=0.8 scale_x=1.5 scale_y=1.5 scale_z=1.5\n";
  const std::string even_subject = even_parent + "entity subject\n  Parent3D parent=@holder\n  Transform3D" + turned +
                                   " scale_x=0.8 scale_y=0.8 scale_z=0.8\n  Collider3D offset_x=0.3 offset_y=-0.2 offset_z=0.5 ";

  // Every outline point lies on the surface of the physics body: just inside it is solid and just outside it is not.
  void check_solid(Game &game, const std::vector<Vec> &lines, Vec centre) {
    CHECK(!lines.empty());
    const size_t step = std::max<size_t>(1, lines.size() / 40);
    for(size_t i = 0; i < lines.size(); i += step) {
      const Vec arm = sub(lines[i], centre);
      CHECK(game.solid_at(add(centre, mul(arm, .97f))));
      CHECK(!game.solid_at(add(centre, mul(arm, 1.04f))));
    }
  }

  // A ray towards the centre stops exactly on the outline.
  void check_rays(Game &game, const std::vector<Vec> &lines, Vec centre) {
    for(const Vec &point : lines) {
      const Vec out = unit(sub(point, centre));
      sdk::SceneQueryHit3D hit;
      CHECK(game.scene.raycast_3d(add(point, out), mul(out, -1), 5, UINT32_MAX, hit));
      CHECK(near(hit.distance, 1));
    }
  }

  // The faces of the thin box are where rays stop.
  void check_query_box(Game &game, const std::vector<Vec> &lines) {
    CHECK(!lines.empty());
    Vec low = lines[0], high = lines[0];
    for(const Vec &p : lines) {
      low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
      high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const Vec centre = mul(add(low, high), .5f), half = mul(sub(high, low), .5f);
    for(const Vec axis : {Vec{1, 0, 0}, Vec{0, 1, 0}, Vec{0, 0, 1}}) for(const float side : {-1.f, 1.f}) {
      // Near a corner of the face, where a turned shape would not reach.
      const Vec rest{axis.x ? 0 : half.x * .98f, axis.y ? 0 : half.y * .98f, axis.z ? 0 : half.z * .98f};
      const Vec face = add(add(centre, rest), mul(axis, side * std::fabs(dot(half, axis))));
      sdk::SceneQueryHit3D hit;
      CHECK(game.scene.raycast_3d(add(face, mul(axis, side)), mul(axis, -side), 5, UINT32_MAX, hit));
      CHECK(near(hit.distance, 1));
    }
  }

  ConvexHull3D wedge_hull(Game &game) {
    std::vector<Vec> points;
    for(const auto &vertex : game.assets->mesh3d("assets/wedge.mesh.json")->vertices) points.push_back(vertex.position);
    return convex_hull3d(std::move(points));
  }

  CollisionOutline3D outline(Game &game) {
    CollisionOutline3D out;
    const auto hull = wedge_hull(game);
    collider_outline3d(*game.world.get<sdk::Collider3D>(game.world.find("subject")), ColliderBody3D::Static, hull, game.pose("subject"), out);
    CHECK(!out.refused);
    return out;
  }

  void box_sphere_and_capsule_are_the_solid_and_what_rays_hit() {
    for(const char *shape : {"shape=0 size_x=1.2 size_y=0.7 size_z=2", "shape=1 radius=0.6", "shape=2 radius=0.4 half_height=0.7"}) {
      Game game(even_subject + shape + "\n");
      const auto out = outline(game);
      CHECK(out.note_count == 0 && out.query_lines.empty());
      const Vec centre = sdk::affine3d_point(game.pose("subject"), {.3f, -.2f, .5f});
      check_solid(game, out.lines, centre);
      check_rays(game, out.lines, centre);
    }
  }

  void cylinder_and_convex_show_the_solid_and_the_box_that_rays_hit() {
    for(const char *shape : {"shape=3 radius=0.5 half_height=0.6", "shape=4 convex_mesh=assets/wedge.mesh.json"}) {
      Game game(even_subject + shape + "\n");
      const auto out = outline(game);
      CHECK(out.note_count == 1);
      check_solid(game, out.lines, middle(out.lines));
      check_query_box(game, out.query_lines);
    }
  }

  void a_box_stretches_with_each_axis() {
    Game game(std::string("entity subject\n  Transform3D") + turned + " scale_x=3 scale_y=0.5 scale_z=1.4\n  Collider3D size_y=2 offset_x=0.25 offset_z=-1\n");
    const auto out = outline(game);
    const Vec centre = sdk::affine3d_point(game.pose("subject"), {.25f, 0, -1});
    check_solid(game, out.lines, centre);
    check_rays(game, out.lines, centre);
  }

  void a_stretched_parent_skews_a_box_and_refuses_a_sphere() {
    const std::string parent = "entity holder\n  Transform3D scale_x=3\n";
    Game game(parent + "entity subject\n  Parent3D parent=@holder\n  Transform3D rotation_z=0.38268343 rotation_w=0.92387953\n  Collider3D size_y=0.5 offset_x=0.2\n");
    const auto out = outline(game);
    CHECK(out.note_count == 1);
    check_solid(game, out.lines, middle(out.lines));
    check_query_box(game, out.query_lines);
    sdk::Collider3D sphere;
    sphere.shape = sdk::PhysicsShape3D::Sphere;
    CollisionOutline3D refused;
    collider_outline3d(sphere, ColliderBody3D::Static, {}, game.pose("subject"), refused);
    CHECK(refused.refused && refused.lines.empty() && refused.note_count == 1);
    collider_outline3d(sphere, ColliderBody3D::Static, {}, game.pose("holder"), refused);
    CHECK(refused.refused && refused.note_count == 1);
  }

  void a_switched_off_body_is_not_solid_but_rays_hit_it() {
    Game game("entity subject\n  Transform3D\n  RigidBody3D enabled=false\n  Collider3D shape=3\n");
    CollisionOutline3D out;
    collider_outline3d(*game.world.get<sdk::Collider3D>(game.world.find("subject")), ColliderBody3D::Off, {}, game.pose("subject"), out);
    CHECK(out.lines.empty() && !game.scene.physics());
    check_query_box(game, out.query_lines);
  }

  // The walls stop the character where its outline touches them, although it has a parent, a scale and a tilt.
  void a_character_ignores_scale_tilt_and_parent() {
    Game game("entity holder\n  Transform3D x=3 y=0.5 scale_x=2 scale_y=2 scale_z=2\n"
              "entity wall\n  Transform3D x=4 y=3\n  Collider3D size_y=9 size_z=9\n"
              "entity ceiling\n  Transform3D y=5\n  Collider3D size_x=20 size_z=20\n"
              "entity subject\n  Parent3D parent=@holder\n  Transform3D x=1 y=1 rotation_x=0.6 rotation_w=0.8\n"
              "  CharacterController3D radius=0.4 height=1.5\n");
    const auto hero = game.world.find("subject");
    const auto extent = [&] {
      CollisionOutline3D out;
      character_outline3d(*game.world.get<sdk::CharacterController3D>(hero), game.pose("subject"), game.parent("subject"), out);
      CHECK(out.note_count == 2);
      Vec high = out.lines[0];
      for(const Vec &p : out.lines) high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
      return high;
    };
    CHECK(near(extent().x, 1.4f) && near(extent().y, 2.5f));
    sdk::CharacterMove3D move;
    move.apply_gravity = false;
    sdk::CharacterStep3D step;
    move.velocity = {8, 0, 0};
    for(int i = 0; i < 50; ++i) CHECK(game.scene.move_and_slide(hero, move, .01f, step));
    CHECK(near(extent().x, 3.5f, .01f));
    move.velocity = {0, 8, 0};
    for(int i = 0; i < 50; ++i) CHECK(game.scene.move_and_slide(hero, move, .01f, step));
    CHECK(near(extent().y, 4.5f, .01f));
  }

  void a_turned_trigger_is_the_box_around_it() {
    Game game(even_parent + "entity subject\n  Parent3D parent=@holder\n  Transform3D" + turned + " scale_x=2\n  TriggerVolume3D half_x=0.5 half_y=0.8 half_z=0.3\n"
              "entity probe\n  Transform3D x=100\n  RigidBody3D enabled=false\n  Collider3D shape=1 radius=0.001\n");
    CollisionOutline3D out;
    trigger_outline3d(*game.world.get<sdk::TriggerVolume3D>(game.world.find("subject")), game.pose("subject"), out);
    CHECK(out.note_count == 1 && !out.guide_lines.empty());
    const Vec centre = middle(out.lines);
    auto &probe = *game.world.get<sdk::Transform3D>(game.world.find("probe"));
    const auto events = [&](Vec point) {
      probe.x = point.x; probe.y = point.y; probe.z = point.z;
      game.time += 10;
      game.scene.update(game.time);
      return game.scene.trigger_events();
    };
    for(size_t i = 0; i < out.lines.size(); ++i) {
      const Vec arm = sub(out.lines[i], centre);
      const auto entered = events(add(centre, mul(arm, .99f)));
      CHECK(entered.size() == 1 && entered[0].entered);
      const auto left = events(add(centre, mul(arm, 1.01f)));
      CHECK(left.size() == 1 && !left[0].entered);
    }
  }

  void a_hull_has_only_the_edges_of_the_solid() {
    // A cube with every corner three times, as a mesh with hard edges stores it.
    std::vector<Vec> cube;
    for(int copy = 0; copy < 3; ++copy) for(unsigned i = 0; i < 8; ++i)
      cube.push_back({i & 1 ? 1.f : -1.f, i & 2 ? 1.f : -1.f, i & 4 ? 1.f : -1.f});
    CHECK(convex_hull3d(cube).edges.size() == 12);
    cube.push_back({0, 0, 1});
    cube.push_back({.2f, .1f, 0});
    CHECK(convex_hull3d(cube).edges.size() == 12);
    CHECK(convex_hull3d({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}).edges.size() == 6);
    CHECK(convex_hull3d(std::vector<Vec>(33)).edges.empty());
  }
}

int main() {
  a_hull_has_only_the_edges_of_the_solid();
  box_sphere_and_capsule_are_the_solid_and_what_rays_hit();
  cylinder_and_convex_show_the_solid_and_the_box_that_rays_hit();
  a_box_stretches_with_each_axis();
  a_stretched_parent_skews_a_box_and_refuses_a_sphere();
  a_switched_off_body_is_not_solid_but_rays_hit_it();
  a_character_ignores_scale_tilt_and_parent();
  a_turned_trigger_is_the_box_around_it();
  std::puts("Collision shape tests passed");
  return EXIT_SUCCESS;
}
