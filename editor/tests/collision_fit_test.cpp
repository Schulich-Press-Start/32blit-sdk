// Fitting a collision shape to a mesh or a sprite.
#include "../collision_box_2d.hpp"
#include "../collision_fit_3d.hpp"
#include "check.hpp"

#include <cmath>

namespace {
  using namespace editor;
  using view3d::Vec;

  bool near(float a, float b) { return std::fabs(a - b) < .0011f; }

  // Two metres wide, one high and half a metre deep, standing on the floor and half a metre to the right.
  std::vector<Vec> crate() {
    std::vector<Vec> points;
    for(unsigned i = 0; i < 8; ++i) points.push_back({i & 1 ? 1.5f : -.5f, i & 2 ? 1.f : 0.f, i & 4 ? .25f : -.25f});
    return points;
  }

  sdk::Collider3D fitted(sdk::PhysicsShape3D shape, const std::vector<Vec> &points) {
    sdk::Collider3D collider;
    collider.shape = shape;
    collider.category = 5;
    CHECK(fit_collider3d(points, "assets/crate.mesh.json", collider).empty());
    CHECK(collider.category == 5 && !sdk::validate_collider3d(collider));
    return collider;
  }

  void a_box_matches_the_mesh() {
    const auto box = fitted(sdk::PhysicsShape3D::Box, crate());
    CHECK(near(box.size_x, 2) && near(box.size_y, 1) && near(box.size_z, .5f));
    CHECK(near(box.offset_x, .5f) && near(box.offset_y, .5f) && box.offset_z == 0);
  }

  void round_shapes_hold_the_mesh() {
    const float around = std::hypot(1.f, .25f);
    const auto sphere = fitted(sdk::PhysicsShape3D::Sphere, crate());
    CHECK(near(sphere.radius, std::hypot(around, .5f)) && near(sphere.offset_x, .5f) && near(sphere.offset_y, .5f));
    const auto cylinder = fitted(sdk::PhysicsShape3D::Cylinder, crate());
    CHECK(near(cylinder.radius, around) && near(cylinder.half_height, .5f));
    // Wider than high: a capsule cannot be lower than its two caps.
    const auto wide = fitted(sdk::PhysicsShape3D::Capsule, crate());
    CHECK(near(wide.radius, around) && wide.half_height == 0);
    const auto pole = fitted(sdk::PhysicsShape3D::Capsule, {{.2f, 0, 0}, {-.2f, 0, 0}, {0, 3, .2f}, {0, 3, -.2f}});
    CHECK(near(pole.radius, .2f) && near(pole.half_height, 1.3f) && near(pole.offset_y, 1.5f));
  }

  void a_flat_mesh_gets_a_valid_shape() {
    const std::vector<Vec> floor{{-4, 0, -4}, {4, 0, -4}, {4, 0, 4}, {-4, 0, 4}};
    for(const auto shape : {sdk::PhysicsShape3D::Box, sdk::PhysicsShape3D::Cylinder, sdk::PhysicsShape3D::Capsule, sdk::PhysicsShape3D::Sphere}) fitted(shape, floor);
    CHECK(near(fitted(sdk::PhysicsShape3D::Box, floor).size_y, .01f));
  }

  void convex_takes_a_small_mesh_and_refuses_a_large_one() {
    sdk::Collider3D collider;
    collider.shape = sdk::PhysicsShape3D::Convex;
    collider.offset_x = 3;
    CHECK(fit_collider3d(crate(), "assets/crate.mesh.json", collider).empty());
    CHECK(std::string_view(collider.convex_mesh) == "assets/crate.mesh.json" && collider.offset_x == 0);
    const auto before = collider;
    const auto problem = fit_collider3d(std::vector<Vec>(33), "assets/big.mesh.json", collider);
    CHECK(problem.find("33 vertices") != problem.npos && std::string_view(collider.convex_mesh) == before.convex_mesh);
  }

  void a_character_is_measured_with_its_scale_but_not_by_its_arms() {
    // Arms stretched out: two metres wide, 0.4 deep, 1.8 high.
    const std::vector<Vec> body{{-1, 1.4f, 0}, {1, 1.4f, 0}, {0, 0, -.2f}, {0, 1.8f, .2f}};
    sdk::CharacterController3D controller;
    CHECK(fit_character3d(body, {}, controller).empty());
    CHECK(near(controller.height, 1.8f) && near(controller.radius, .45f) && controller.step_height == .3f);
    sdk::Affine3D small;
    small.m[0] = small.m[5] = small.m[10] = .1f;
    CHECK(fit_character3d(body, small, controller).empty());
    CHECK(near(controller.height, .18f) && !sdk::validate_character_controller3d(controller));
    CHECK(!fit_character3d({{0, -2, 0}, {1, -1, 0}}, {}, controller).empty());
  }

  void a_skinned_mesh_is_measured_in_its_rest_pose() {
    sdk::MeshAsset3D mesh;
    mesh.vertices.resize(2);
    mesh.vertices[1].position = {0, 1, 0};
    mesh.skin.resize(2);
    mesh.skin[1].bones[0] = mesh.skin[1].bones[1] = 1;
    sdk::SkeletonAsset3D skeleton;
    skeleton.bones.resize(2);
    skeleton.bones[1].parent = 0;
    // Bound one metre up, but resting two metres up.
    skeleton.bones[1].rest.position = {0, 2, 0};
    skeleton.bones[1].has_bind = true;
    skeleton.bones[1].bind[7] = -1;
    skeleton.bones[0].has_bind = true;
    CHECK(near(resting_points3d(mesh, &skeleton)[1].y, 2));
    CHECK(near(resting_points3d(mesh, nullptr)[1].y, 1));
  }

  void a_box_fits_the_visible_pixels_also_when_mirrored() {
    // Two frames of 4x3; the second one has pixels at (1,1) and (1,2).
    std::vector<uint8_t> image(8 * 3 * 4);
    for(const int y : {1, 2}) image[size_t(y * 8 + 5) * 4 + 3] = 1;
    const auto part = visible_pixels(image.data(), 8, {4, 0, 4, 3});
    CHECK(part && part->left == 1 && part->top == 1 && part->width == 1 && part->height == 2);
    CHECK(!visible_pixels(image.data(), 8, {0, 0, 4, 3}));
    sdk::Sprite sprite;
    sprite.offset_x = -2;
    sprite.offset_y = -3;
    sdk::BoxCollider2D box;
    box.category = 4;
    fit_box(sprite, 4, *part, box);
    CHECK(box.offset_x == -1 && box.offset_y == -2 && box.width == 1 && box.height == 2 && box.category == 4);
    sprite.flip_x = true;
    fit_box(sprite, 4, *part, box);
    CHECK(box.offset_x == 0);
  }
}

int main() {
  a_box_matches_the_mesh();
  round_shapes_hold_the_mesh();
  a_flat_mesh_gets_a_valid_shape();
  convex_takes_a_small_mesh_and_refuses_a_large_one();
  a_character_is_measured_with_its_scale_but_not_by_its_arms();
  a_skinned_mesh_is_measured_in_its_rest_pose();
  a_box_fits_the_visible_pixels_also_when_mirrored();
  std::puts("Collision fit tests passed");
  return EXIT_SUCCESS;
}
