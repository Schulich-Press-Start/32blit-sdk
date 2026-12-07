#include "../motion_interpolation.hpp"
#include "../../three_d/affine_3d.hpp"
#include "../../world/scene.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace {
  size_t allocations = 0;
  void *allocate(size_t size) {
    ++allocations;
    if(void *memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc();
  }
  [[noreturn]] void fail(const char *expression, int line) {
    std::fprintf(stderr, "motion_interpolation_test.cpp:%d: assertion failed: %s\n", line, expression);
    std::exit(EXIT_FAILURE);
  }
#define CHECK(expression) do { if(!(expression)) fail(#expression, __LINE__); } while(false)
  bool near(float a, float b) { return std::fabs(a - b) < .00001f; }
  constexpr double pi = 3.14159265358979323846;
}

void *operator new(size_t size) { return allocate(size); }
void *operator new[](size_t size) { return allocate(size); }
void *operator new(size_t size, const std::nothrow_t &) noexcept { try { return allocate(size); } catch(const std::bad_alloc &) { return nullptr; } }
void *operator new[](size_t size, const std::nothrow_t &) noexcept { try { return allocate(size); } catch(const std::bad_alloc &) { return nullptr; } }
void operator delete(void *memory) noexcept { std::free(memory); }
void operator delete[](void *memory) noexcept { std::free(memory); }
void operator delete(void *memory, size_t) noexcept { std::free(memory); }
void operator delete[](void *memory, size_t) noexcept { std::free(memory); }
void operator delete(void *memory, const std::nothrow_t &) noexcept { std::free(memory); }
void operator delete[](void *memory, const std::nothrow_t &) noexcept { std::free(memory); }

namespace {
  struct Fixture {
    sdk::World world{8};
    sdk::ComponentPool<sdk::Name> names{world, 8};
    sdk::ComponentPool<sdk::Transform2D> two_d{world, 8};
    sdk::ComponentPool<sdk::Transform3D> three_d{world, 8};
    sdk::ComponentPool<sdk::Parent3D> parents{world, 8};
    sdk::Entity actor = world.create("actor");
    sdk::detail::MotionInterpolation history{world};
    Fixture() {
      CHECK(actor);
      CHECK(world.add<sdk::Transform2D>(actor));
      CHECK(world.add<sdk::Transform3D>(actor));
      history.reset();
    }
  };

  void half_step_wrap_and_simulation_ownership() {
    Fixture f;
    auto &two = *f.world.get<sdk::Transform2D>(f.actor);
    auto &three = *f.world.get<sdk::Transform3D>(f.actor);
    two = {10, 20, float(170 * pi / 180)};
    three.x = 10; three.y = 20; three.z = 30;
    three.rotation_y = float(std::sin(170 * pi / 360) * 3);
    three.rotation_w = float(std::cos(170 * pi / 360) * 3);
    f.history.reset();
    two = {30, 40, float(-170 * pi / 180)};
    three.x = 30; three.y = 40; three.z = 50;
    three.scale_x = 3; three.scale_y = 5; three.scale_z = 7;
    three.rotation_y = float(std::sin(-170 * pi / 360) * 7);
    three.rotation_w = float(std::cos(-170 * pi / 360) * 7);
    f.history.commit();
    char before[4096], after[4096];
    const auto size = sdk::save_world(f.world, before, sizeof(before));
    CHECK(size > 0);
    sdk::Transform2D sampled_two;
    sdk::Transform3D sampled_three;
    CHECK(f.history.sample(f.actor, .5f, sampled_two));
    CHECK(near(sampled_two.x, 20) && near(sampled_two.y, 30));
    CHECK(near(std::fabs(sampled_two.rotation), float(pi)));
    CHECK(f.history.sample(f.actor, .5f, sampled_three));
    CHECK(near(sampled_three.x, 20) && near(sampled_three.y, 30) && near(sampled_three.z, 40));
    CHECK(near(sampled_three.scale_x, 2) && near(sampled_three.scale_y, 3) && near(sampled_three.scale_z, 4));
    CHECK(near(std::fabs(sampled_three.rotation_y), 1) && near(sampled_three.rotation_w, 0));
    const float norm = sampled_three.rotation_x * sampled_three.rotation_x + sampled_three.rotation_y * sampled_three.rotation_y +
                       sampled_three.rotation_z * sampled_three.rotation_z + sampled_three.rotation_w * sampled_three.rotation_w;
    CHECK(near(norm, 1));
    CHECK(sdk::save_world(f.world, after, sizeof(after)) == size);
    CHECK(std::memcmp(before, after, size_t(size)) == 0);
    CHECK(two.x == 30 && three.x == 30 && three.scale_x == 3);
    CHECK(f.history.sample(f.actor, 0, sampled_three) && near(sampled_three.x, 10));
    CHECK(f.history.sample(f.actor, 1, sampled_three) && near(sampled_three.x, 30));
    // Antipodal representations of the same rotation must never collapse to zero.
    f.history.reset();
    three.rotation_y = -three.rotation_y; three.rotation_w = -three.rotation_w;
    f.history.commit();
    CHECK(f.history.sample(f.actor, .5f, sampled_three));
    CHECK(near(std::fabs(sampled_three.rotation_y), float(std::sin(170 * pi / 360))));
  }

  void committed_history_not_render_or_pre_update_state() {
    Fixture f;
    auto &position = *f.world.get<sdk::Transform2D>(f.actor);
    position.x = 10;
    f.history.reset();
    // Timer/tween edits before Update are not a replacement for the last commit.
    position.x = 40;
    sdk::Transform2D pose;
    CHECK(f.history.sample(f.actor, .9f, pose) && pose.x == 10);
    position.x = 100;
    f.history.commit();
    CHECK(f.history.sample(f.actor, .5f, pose) && pose.x == 55);
    CHECK(f.history.sample(f.actor, .1f, pose) && pose.x == 19);
    position.x = 140;
    f.history.commit();
    CHECK(f.history.sample(f.actor, .5f, pose) && pose.x == 120);
    position.x = 900;
    f.history.reset();
    CHECK(f.history.sample(f.actor, 0, pose) && pose.x == 900);
    CHECK(f.history.sample(f.actor, .5f, pose) && pose.x == 900);
    // A paused/no-motion update removes the old interval instead of replaying it.
    f.history.commit();
    CHECK(f.history.sample(f.actor, .2f, pose) && pose.x == 900);
  }

  void liveness_replacement_and_parent_discontinuities() {
    Fixture f;
    f.world.get<sdk::Transform3D>(f.actor)->x = 100;
    f.history.reset();
    const auto old = f.actor;
    CHECK(f.world.destroy(old));
    f.actor = f.world.create("replacement");
    CHECK(f.actor.index() == old.index() && f.actor.generation() != old.generation());
    CHECK(f.world.add<sdk::Transform3D>(f.actor));
    f.world.get<sdk::Transform3D>(f.actor)->x = 700;
    sdk::Transform3D output; output.x = -1;
    CHECK(!f.history.sample(old, .5f, output) && output.x == -1);
    CHECK(f.history.sample(f.actor, .5f, output) && output.x == 700);
    f.history.commit();
    CHECK(f.history.sample(f.actor, .5f, output) && output.x == 700);
    const auto parent = f.world.create("parent");
    CHECK(f.world.add<sdk::Transform3D>(parent));
    CHECK(f.world.add<sdk::Parent3D>(f.actor));
    f.world.get<sdk::Parent3D>(f.actor)->parent = parent;
    f.world.get<sdk::Transform3D>(f.actor)->x = 2;
    f.history.commit();
    CHECK(f.history.sample(f.actor, .5f, output) && output.x == 2);
    CHECK(f.world.remove<sdk::Transform3D>(f.actor));
    output.x = -2;
    CHECK(!f.history.sample(f.actor, .5f, output) && output.x == -2);
    sdk::World foreign{8};
    sdk::ComponentPool<sdk::Transform3D> foreign_transforms{foreign, 8};
    const auto foreign_entity = foreign.create();
    CHECK(foreign.add<sdk::Transform3D>(foreign_entity));
    CHECK(!f.history.sample(foreign_entity, .5f, output) && output.x == -2);
  }

  void local_hierarchy_camera_and_no_runtime_allocations() {
    Fixture f;
    const auto parent = f.world.create("parent");
    CHECK(f.world.add<sdk::Transform3D>(parent));
    auto &parent_pose = *f.world.get<sdk::Transform3D>(parent);
    auto &child = *f.world.get<sdk::Transform3D>(f.actor);
    CHECK(f.world.add<sdk::Parent3D>(f.actor));
    f.world.get<sdk::Parent3D>(f.actor)->parent = parent;
    parent_pose.x = 10; child.x = 2; child.z = 5;
    f.history.reset();
    parent_pose.x = 30; child.x = 4; child.z = 7;
    f.history.commit();
    sdk::Transform3D sampled_parent, sampled_child;
    CHECK(f.history.sample(parent, .5f, sampled_parent));
    CHECK(f.history.sample(f.actor, .5f, sampled_child));
    sdk::Transform3DValue parent_value, child_value;
    CHECK(!sdk::to_transform3d_value(sampled_parent, parent_value));
    CHECK(!sdk::to_transform3d_value(sampled_child, child_value));
    const auto world = sdk::affine3d_multiply(sdk::affine3d(parent_value), sdk::affine3d(child_value));
    CHECK(near(world.m[3], 23) && near(world.m[11], 6));
    sdk::Camera3DValue camera;
    CHECK(!sdk::to_camera3d_value(sampled_child, {}, camera));
    CHECK(near(camera.position.x, 3) && near(camera.position.z, 6) && near(camera.target.z, 5));
    const auto before = allocations;
    for(unsigned tick = 0; tick < 200; ++tick) {
      parent_pose.x += 1; child.x += .5f;
      f.history.commit();
      CHECK(f.history.sample(parent, .5f, sampled_parent));
      CHECK(f.history.sample(f.actor, .5f, sampled_child));
      CHECK(near(sampled_parent.x, parent_pose.x - .5f));
      CHECK(near(sampled_child.x, child.x - .25f));
    }
    f.history.reset();
    CHECK(f.history.sample(f.actor, .5f, sampled_child) && sampled_child.x == child.x);
    CHECK(allocations == before);
  }
}

int main() {
  half_step_wrap_and_simulation_ownership();
  committed_history_not_render_or_pre_update_state();
  liveness_replacement_and_parent_discontinuities();
  local_hierarchy_camera_and_no_runtime_allocations();
  std::puts("PASSED: committed render poses, liveness, hierarchy and allocation bounds");
}
