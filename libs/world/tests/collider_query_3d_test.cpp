// Spatial queries and capsule movement over 3D colliders. The maths is header-only, so these cases
// pin it to numbers a person can check with a ruler: no scene, no renderer, no asset.
#include "capsule_move_3d.hpp"
#include "collider_query_3d.hpp"
#include "physics_3d_components.hpp"
#include "../../three_d/affine_3d.hpp"
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <vector>

namespace {
using namespace sdk;

Affine3D placed(float x, float y, float z) noexcept {
  Affine3D matrix;
  matrix.m[3] = x; matrix.m[7] = y; matrix.m[11] = z;
  return matrix;
}
// Rotation about world Y by `degrees`, the way a Transform3D quaternion places an entity.
Affine3D turned(float degrees, float x, float z) noexcept {
  const double radians = double(degrees) * 3.1415926535897931 / 180.0;
  Affine3D matrix;
  matrix.m[0] = float(std::cos(radians)); matrix.m[2] = float(std::sin(radians));
  matrix.m[8] = float(-std::sin(radians)); matrix.m[10] = float(std::cos(radians));
  matrix.m[3] = x; matrix.m[11] = z;
  return matrix;
}
// Pitch about world X, for a ramp whose surface normal is `degrees` off vertical.
Affine3D pitched(float degrees, float y) noexcept {
  const double radians = double(degrees) * 3.1415926535897931 / 180.0;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  Affine3D matrix;
  matrix.m[5] = float(cosine); matrix.m[6] = float(-sine);
  matrix.m[9] = float(sine); matrix.m[10] = float(cosine);
  matrix.m[7] = y;
  return matrix;
}
ColliderVolume3D box_at(float x, float y, float z, float sx, float sy, float sz, uint32_t category = 0) {
  Collider3D shape;
  shape.category = category;
  shape.size_x = sx; shape.size_y = sy; shape.size_z = sz;
  ColliderVolume3D volume;
  if (!prepare_collider3d(shape, placed(x, y, z), nullptr, 0, volume)) return {};
  return volume;
}
ColliderVolume3D box_in(const Collider3D &shape, const Affine3D &pose) {
  ColliderVolume3D volume;
  if (!prepare_collider3d(shape, pose, nullptr, 0, volume)) return {};
  return volume;
}
bool close(float value, float expected) noexcept { return std::fabs(value - expected) <= 0.0005f; }
bool close(Vec3D value, Vec3D expected) noexcept {
  return close(value.x, expected.x) && close(value.y, expected.y) && close(value.z, expected.z);
}

// A level made of boxes, queried the way the scene will query it: sweep against the colliders the
// level already has and keep the nearest touch.
struct BoxLevel {
  std::vector<ColliderVolume3D> volumes;
  bool operator()(Vec3D centre, Vec3D direction, float distance, float radius, ShapeContact3D &contact) const {
    float best = -1;
    ShapeContact3D found;
    for (const auto &volume : volumes) {
      ShapeContact3D hit;
      if (!ray_collider3d(volume, centre, direction, distance, radius, hit)) continue;
      if (best < 0 || hit.distance < best) { best = hit.distance; found = hit; }
    }
    if (best < 0) return false;
    contact = found;
    return true;
  }
};
}

// Every turn, against the box around the turned surface itself.
TEST(ColliderQuery3D, BoundsOfTurnedShapesHoldTheWholeShape) {
  constexpr float radius = .4f, half_height = 1.3f, offset = .25f;
  const std::vector<Vec3D> hull{{-.4f, -2, -.3f}, {.5f, -2, -.3f}, {0, -2, .6f}, {0, 2, .1f}};
  std::vector<Vec3D> ring;
  for (int i = 0; i < 3600; ++i) for (const float side : {-half_height, half_height}) {
    const float angle = float(i) * .0017453293f;
    ring.push_back({radius * std::cos(angle), side, radius * std::sin(angle)});
  }
  const std::vector<Vec3D> spine{{0, -half_height, 0}, {0, half_height, 0}};
  std::vector<Transform3DValue> turns(1);
  turns.push_back({{}, .5f, .5f, .5f, .5f});
  turns.push_back({{}, 1, 0, 0, 1});
  for (int i = 1; i < 40; ++i)
    turns.push_back({{}, std::sin(float(i) * 1.7f), std::cos(float(i) * 2.3f), std::sin(float(i) * .9f + 1), std::cos(float(i) * 1.1f)});
  for (auto &turn : turns) {
    turn.position = {3, -2, 1};
    turn.scale = {1.5f, 1.5f, 1.5f};
    const auto world = affine3d(turn);
    for (const auto shape : {PhysicsShape3D::Capsule, PhysicsShape3D::Cylinder, PhysicsShape3D::Convex}) {
      const auto &points = shape == PhysicsShape3D::Capsule ? spine : shape == PhysicsShape3D::Cylinder ? ring : hull;
      const float around = shape == PhysicsShape3D::Capsule ? radius * 1.5f : 0;
      Vec3D low{INFINITY, INFINITY, INFINITY}, high{-INFINITY, -INFINITY, -INFINITY};
      for (const auto &point : points) {
        const auto at = affine3d_point(world, {point.x + offset, point.y, point.z});
        low = {std::min(low.x, at.x - around), std::min(low.y, at.y - around), std::min(low.z, at.z - around)};
        high = {std::max(high.x, at.x + around), std::max(high.y, at.y + around), std::max(high.z, at.z + around)};
      }
      Collider3D collider;
      collider.shape = shape;
      collider.radius = radius;
      collider.half_height = half_height;
      collider.offset_x = offset;
      ColliderVolume3D volume;
      ASSERT_TRUE(prepare_collider3d(collider, world, hull.data(), hull.size(), volume));
      // A capsule's box only rejects queries early and may be up to a radius too large; the others are what is tested.
      const float loose = around + .0005f;
      const float missing[] = {volume.bounds_low.x - low.x, volume.bounds_low.y - low.y, volume.bounds_low.z - low.z,
                               high.x - volume.bounds_high.x, high.y - volume.bounds_high.y, high.z - volume.bounds_high.z};
      for (const float side : missing) {
        ASSERT_LE(side, .0005f);
        ASSERT_GE(side, -loose);
      }
    }
  }
}

TEST(ColliderQuery3D, PlacesShapesAndRefusesWhatTheSolverCannotRepresent) {
  Collider3D shape;
  shape.size_x = 2; shape.size_y = 1; shape.size_z = 1;
  shape.category = 5;
  // A 2 x 1 x 1 box turned 45 degrees about Y reaches cos45*1 + sin45*0.5 along x and the same
  // combination along z, i.e. 1.0607 units from its centre.
  const auto turned_box = box_in(shape, turned(45, 0, 0));
  ASSERT_TRUE(turned_box.valid);
  ASSERT_TRUE(close(turned_box.bounds_high.x, 1.0606602f));
  ASSERT_TRUE(close(turned_box.bounds_high.z, 1.0606602f));
  ASSERT_TRUE(close(turned_box.axis_x.x, 0.7071068f));
  ASSERT_TRUE(turned_box.category == 5);
  // Scale reaches the half sizes, as it does for the solver.
  Affine3D stretched;
  stretched.m[0] = 3; stretched.m[5] = 1; stretched.m[10] = 1;
  Collider3D cube;
  cube.size_x = 2; cube.size_y = 2; cube.size_z = 2;
  cube.radius = 0.5f;
  const auto stretched_box = box_in(cube, stretched);
  ASSERT_TRUE(stretched_box.valid);
  ASSERT_TRUE(close(stretched_box.half.x, 3.0f) && close(stretched_box.half.y, 1.0f));
  // A round shape under non-uniform scale has no single radius, so it is refused, not guessed.
  Collider3D ball;
  ball.shape = PhysicsShape3D::Sphere;
  ColliderVolume3D invalid;
  ASSERT_TRUE(!prepare_collider3d(ball, stretched, nullptr, 0, invalid));
  ASSERT_TRUE(!invalid.valid);
  // A shear is refused for a round shape and becomes corner bounds for a box.
  Affine3D sheared;
  sheared.m[4] = 0.5f;
  ASSERT_TRUE(!prepare_collider3d(ball, sheared, nullptr, 0, invalid));
  const auto sheared_box = box_in(cube, sheared);
  ASSERT_TRUE(sheared_box.valid);
  // The shear m[4] = 0.5 leans local x into world y, so the corner box is taller, not wider.
  ASSERT_TRUE(close(sheared_box.bounds_high.x, 1.0f) && close(sheared_box.bounds_high.y, 1.5f));
  // A convex hull needs vertices.
  Collider3D hull;
  hull.shape = PhysicsShape3D::Convex;
  ASSERT_TRUE(!prepare_collider3d(hull, placed(2, 0, 0), nullptr, 0, invalid));
  const Vec3D tetra[4] = {{-1,-1,-1},{1,-1,1},{1,1,-1},{-1,1,1}};
  ColliderVolume3D hull_volume;
  ASSERT_TRUE(prepare_collider3d(hull, placed(2, 0, 0), tetra, 4, hull_volume));
  ASSERT_TRUE(close(hull_volume.bounds_low.x, 1.0f) && close(hull_volume.bounds_high.x, 3.0f));
}

TEST(ColliderQuery3D, RaysHitFacesAtMeasuredDistanceAndNormal) {
  const auto wall = box_at(5, 0, 0, 1, 4, 4);
  ShapeContact3D hit;
  // The +x face of a box centred at x = 5 with half size 0.5 sits at x = 4.5.
  ASSERT_TRUE(ray_collider3d(wall, {0, 0, 0}, {1, 0, 0}, 100, 0, hit));
  ASSERT_TRUE(close(hit.distance, 4.5f));
  ASSERT_TRUE(close(hit.point, {4.5f, 0, 0}));
  ASSERT_TRUE(close(hit.normal, {-1, 0, 0}));
  ASSERT_TRUE(close(hit.depth, 0.0f));
  // Direction is normalised, so distance is world units whatever length the caller passed.
  ASSERT_TRUE(ray_collider3d(wall, {0, 0, 0}, {2, 0, 0}, 100, 0, hit));
  ASSERT_TRUE(close(hit.distance, 4.5f));
  ASSERT_TRUE(close(hit.point, {4.5f, 0, 0}));
  // Beyond the reach, and pointing away: no hit, output untouched.
  ShapeContact3D kept = hit;
  ASSERT_TRUE(!ray_collider3d(wall, {0, 0, 0}, {1, 0, 0}, 4, 0, kept));
  ASSERT_TRUE(!ray_collider3d(wall, {0, 0, 0}, {-1, 0, 0}, 100, 0, kept));
  ASSERT_TRUE(kept.distance == 4.5f);
  // A shot that starts inside the box reports the overlap and the way out, not a forward hit.
  ASSERT_TRUE(ray_collider3d(wall, {5, 0, 0}, {1, 0, 0}, 100, 0, hit));
  ASSERT_TRUE(close(hit.distance, 0.0f));
  ASSERT_TRUE(close(hit.depth, 0.5f));
  // An angled ray meets the rotated face, not an axis-aligned proxy for it. A 2-unit cube turned
  // 45 degrees about Y puts its near corner sqrt(2) from the centre, so at x = 4 the face the ray
  // meets is at 4 - sqrt(2) and its normal is 45 degrees off axis.
  Collider3D cube_shape;
  cube_shape.size_x = 2; cube_shape.size_y = 2; cube_shape.size_z = 2;
  const auto rotated = box_in(cube_shape, turned(45, 4, 0));
  ASSERT_TRUE(ray_collider3d(rotated, {0, 0, 0}, {1, 0, 0}, 100, 0, hit));
  ASSERT_TRUE(close(hit.distance, 4.0f - 1.4142136f));
  ASSERT_TRUE(close(std::fabs(hit.normal.x), 0.7071068f));
  ASSERT_TRUE(close(std::fabs(hit.normal.z), 0.7071068f));
}

TEST(ColliderQuery3D, SweptSpheresStopAtTheirOwnRadius) {
  const auto wall = box_at(5, 0, 0, 1, 4, 4);
  ShapeContact3D hit;
  // A radius-0.5 sphere travels to x = 4.0, one radius short of the face at 4.5.
  ASSERT_TRUE(ray_collider3d(wall, {0, 0, 0}, {1, 0, 0}, 100, 0.5f, hit));
  ASSERT_TRUE(close(hit.distance, 4.0f));
  // The contact point is on the collider's real surface, not on the grown one.
  ASSERT_TRUE(close(hit.point, {4.5f, 0, 0}));
  ASSERT_TRUE(close(hit.normal, {-1, 0, 0}));
  // Off a face edge the grown box rounds no corners, so the stop is at or beyond the true
  // swept-sphere boundary and never inside it: the safe direction for a character.
  ASSERT_TRUE(ray_collider3d(wall, {0, 1.9f, 0}, {1, 0, 0}, 100, 0.5f, hit));
  ASSERT_TRUE(hit.distance >= 4.0f);
  const float true_boundary = 4.5f - std::sqrt(0.5f * 0.5f - 0.1f * 0.1f);
  ASSERT_TRUE(hit.distance <= true_boundary + 0.001f);
  // A sphere is exact at a radius.
  Collider3D ball;
  ball.shape = PhysicsShape3D::Sphere;
  ball.radius = 1;
  const auto ball_volume = box_in(ball, placed(10, 0, 0));
  ASSERT_TRUE(ray_collider3d(ball_volume, {0, 0, 0}, {1, 0, 0}, 100, 0.5f, hit));
  ASSERT_TRUE(close(hit.distance, 8.5f));
  ASSERT_TRUE(close(hit.point, {9.0f, 0, 0}));
  // A capsule: its side is a cylinder test, its cap is a sphere test.
  Collider3D capsule;
  capsule.shape = PhysicsShape3D::Capsule;
  capsule.radius = 0.5f;
  capsule.half_height = 1;
  const auto capsule_volume = box_in(capsule, placed(10, 0, 0));
  ASSERT_TRUE(ray_collider3d(capsule_volume, {0, 0, 0}, {1, 0, 0}, 100, 0.5f, hit));
  ASSERT_TRUE(close(hit.distance, 9.0f));
  ASSERT_TRUE(close(hit.normal, {-1, 0, 0}));
  // y = 1.2 is above the straight half-height of 1, so the end sphere of radius 0.5 centred at
  // y = 1 owns the hit: the ray passes 0.2 above that sphere's centre.
  ASSERT_TRUE(ray_collider3d(capsule_volume, {0, 1.2f, 0}, {1, 0, 0}, 100, 0, hit));
  ASSERT_TRUE(close(hit.distance, 10.0f - std::sqrt(0.5f * 0.5f - 0.2f * 0.2f)));
  // Resting contact reports distance 0: a sphere centred exactly one radius above a floor is
  // touching it, and the query says so at zero travel, facing up.
  const auto floor = box_at(0, -0.5f, 0, 10, 1, 10);
  ASSERT_TRUE(ray_collider3d(floor, {0, 0.5f, 0}, {0, -1, 0}, 0.1f, 0.5f, hit));
  ASSERT_TRUE(close(hit.distance, 0.0f));
  ASSERT_TRUE(close(hit.depth, 0.0f));
  ASSERT_TRUE(close(hit.normal, {0, 1, 0}));
  // Sunk 0.25 into the floor: same direction, but now the answer is how deep and which way out.
  ASSERT_TRUE(ray_collider3d(floor, {0, 0.25f, 0}, {0, -1, 0}, 0.1f, 0.5f, hit));
  ASSERT_TRUE(close(hit.distance, 0.0f));
  ASSERT_TRUE(close(hit.depth, 0.25f));
  ASSERT_TRUE(close(hit.normal, {0, 1, 0}));
  // Clear of the floor: no contact at all.
  ASSERT_TRUE(!ray_collider3d(floor, {0, 5, 0}, {0, -1, 0}, 0.1f, 0.5f, hit));
  // A zero direction asks only the overlap question.
  ASSERT_TRUE(ray_collider3d(floor, {0, 0.25f, 0}, {0, 0, 0}, 0, 0.5f, hit));
  ASSERT_TRUE(close(hit.depth, 0.25f));
  ASSERT_TRUE(!ray_collider3d(floor, {0, 5, 0}, {0, 0, 0}, 0, 0.5f, hit));
}

TEST(ColliderQuery3D, ShapesOverlapVolumesByGeometryNotBounds) {
  const auto wall = box_at(5, 0, 0, 1, 4, 4);
  ASSERT_TRUE(shape_overlaps_box3d(wall, {4, -2, -2}, {6, 2, 2}));
  ASSERT_TRUE(!shape_overlaps_box3d(wall, {5.6f, -2, -2}, {6, 2, 2}));
  // A rotated box is measured by its shape, not its world-aligned bounds: the near corner of a
  // 2-unit cube turned 45 degrees about Y sits 1.414 from the centre, so a probe just past that
  // corner on the axis overlaps, and a probe out at the bounds' z corner does not.
  Collider3D cube_shape;
  cube_shape.size_x = 2; cube_shape.size_y = 2; cube_shape.size_z = 2;
  const auto rotated = box_in(cube_shape, turned(45, 4, 0));
  ASSERT_TRUE(close(rotated.bounds_low.x, 2.5857864f));
  ASSERT_TRUE(close(rotated.bounds_high.z, 1.4142136f));
  ASSERT_TRUE(shape_overlaps_box3d(rotated, {2.6f, -0.1f, -0.1f}, {2.8f, 0.1f, 0.1f}));
  ASSERT_TRUE(!shape_overlaps_box3d(rotated, {2.6f, -0.1f, 1.15f}, {2.8f, 0.1f, 1.35f}));
  // A sphere reaching past its own bounds by its radius counts; brushing past it does not.
  Collider3D ball;
  ball.shape = PhysicsShape3D::Sphere;
  ball.radius = 1;
  const auto ball_volume = box_in(ball, placed(0, 0, 0));
  ASSERT_TRUE(shape_overlaps_box3d(ball_volume, {0.9f, 0, 0}, {2, 2, 2}));
  ASSERT_TRUE(!shape_overlaps_box3d(ball_volume, {1.1f, 0, 0}, {2, 2, 2}));
  // A tall capsule overlapping at mid height, and one standing just beside the volume.
  Collider3D capsule;
  capsule.shape = PhysicsShape3D::Capsule;
  capsule.radius = 0.5f;
  capsule.half_height = 2;
  const auto capsule_volume = box_in(capsule, placed(0, 0, 0));
  ASSERT_TRUE(shape_overlaps_box3d(capsule_volume, {0.4f, 2, -2}, {2, 4, 2}));
  ASSERT_TRUE(!shape_overlaps_box3d(capsule_volume, {0.6f, 2, -2}, {2, 4, 2}));
  // An inverted box is not a volume.
  ASSERT_TRUE(!shape_overlaps_box3d(capsule_volume, {2, 2, 2}, {0, 0, 0}));
}

TEST(ColliderQuery3D, RejectsUnusableInputWithoutTouchingOutput) {
  ColliderVolume3D empty;
  ShapeContact3D hit;
  hit.distance = 7;
  ASSERT_TRUE(!ray_collider3d(empty, {0, 0, 0}, {1, 0, 0}, 10, 0, hit));
  ASSERT_TRUE(hit.distance == 7);
  const auto wall = box_at(5, 0, 0, 1, 1, 1);
  ASSERT_TRUE(!ray_collider3d(wall, {0, 0, 0}, {0, 0, 0}, -1, 0, hit));
  ASSERT_TRUE(!ray_collider3d(wall, {0, 0, 0}, {1, 0, 0}, 10, -1, hit));
  ASSERT_TRUE(!ray_collider3d(wall, {NAN, 0, 0}, {1, 0, 0}, 10, 0, hit));
  ASSERT_TRUE(!ray_collider3d(wall, {0, 0, 0}, {NAN, 0, 0}, 10, 0, hit));
  ASSERT_TRUE(!shape_overlaps_box3d(wall, {NAN, 0, 0}, {6, 2, 2}));
  ASSERT_TRUE(hit.distance == 7);
}

TEST(CapsuleMove3D, WalksUpAStepInsteadOfStoppingAtItsFace) {
  CapsuleRules3D rules;
  rules.radius = 0.35f; rules.height = 1.6f; rules.step_height = 0.3f;
  rules.max_slope_cos = 0.7071068f;
  BoxLevel level;
  // Floor at y = 0 up to x = 2, then a 0.25-high step for the rest of the way.
  level.volumes.push_back(box_at(-8, -0.5f, 0, 20, 1, 40));
  level.volumes.push_back(box_at(12, -0.375f, 0, 20, 1.25f, 40));
  CapsuleStep3D step;
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {4, 0, 0}, 1.0f, level, step));
  ASSERT_TRUE(step.stepped_up);
  ASSERT_TRUE(close(step.feet.x, 4.0f));
  ASSERT_TRUE(close(step.feet.y, 0.25f));
  ASSERT_TRUE(step.grounded);
  ASSERT_TRUE(close(step.ground_normal, {0, 1, 0}));
  // A ledge taller than step_height stays a wall: the capsule's surface touches x = 2.5, so its
  // base stops one capsule radius short of it, still on the floor it started on.
  BoxLevel ledge;
  ledge.volumes.push_back(box_at(-8, -0.5f, 0, 20, 1, 40));
  ledge.volumes.push_back(box_at(3, 0.5f, 0, 1, 3, 40));
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {10, 0, 0}, 1.0f, ledge, step));
  ASSERT_TRUE(!step.stepped_up);
  ASSERT_TRUE(close(step.feet.x, 2.5f - rules.radius));
  ASSERT_TRUE(close(step.feet.y, 0.0f));
  ASSERT_TRUE(step.blocked_by > 0);
  ASSERT_TRUE(step.grounded);
  // Sliding: a slab set at an angle keeps the character moving along it instead of stopping dead.
  BoxLevel angled;
  angled.volumes.push_back(box_at(0, -0.5f, 0, 40, 1, 40));
  Collider3D slab;
  slab.size_x = 1; slab.size_y = 3; slab.size_z = 40;
  angled.volumes.push_back(box_in(slab, turned(30, 2, 0)));
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {6, 0, 0}, 1.0f, angled, step));
  ASSERT_TRUE(!step.stepped_up);
  ASSERT_TRUE(std::fabs(step.feet.z) > 0.5f);
  ASSERT_TRUE(close(step.feet.y, 0.0f));
  ASSERT_TRUE(step.grounded);
  // The floor the character stands on never blocks its walk: the contact is a graze, not a wall.
  BoxLevel open;
  open.volumes.push_back(box_at(0, -0.5f, 0, 40, 1, 40));
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {5, 0, 0}, 1.0f, open, step));
  ASSERT_TRUE(close(step.travelled, {5, 0, 0}));
  ASSERT_TRUE(step.blocked_by == 0);
  ASSERT_TRUE(step.grounded);
}

TEST(CapsuleMove3D, ForwardAndBackwardSweepsDoNotRequireXMotion) {
  CapsuleRules3D rules;
  BoxLevel level;
  level.volumes.push_back(box_at(0,-.5f,0,40,1,40));
  CapsuleStep3D step;
  for(const float sign:{-1.f,1.f}) {
    ASSERT_TRUE(move_capsule3d(rules,{0,0,0},{0,0,sign*4},.25f,level,step));
    EXPECT_TRUE(close(step.feet,{0,0,sign}));
    EXPECT_TRUE(close(step.travelled,{0,0,sign}));
    EXPECT_TRUE(step.grounded);
  }
  level.volumes.push_back(box_at(0,1.5f,3,40,3,1));
  ASSERT_TRUE(move_capsule3d(rules,{0,0,0},{0,0,10},1,level,step));
  EXPECT_TRUE(close(step.feet.z,2.5f-rules.radius));
  EXPECT_GT(step.blocked_by,0u);
}

TEST(CapsuleMove3D, FallsStopsOnFloorAndStandsStill) {
  CapsuleRules3D rules;
  BoxLevel level;
  level.volumes.push_back(box_at(0, -0.5f, 0, 40, 1, 40));
  CapsuleStep3D step;
  // Falling at 40 units a second for 0.1 s would move 4 units; the capsule base is only 3 above
  // the floor, so it lands on the floor instead of passing through it.
  ASSERT_TRUE(move_capsule3d(rules, {0, 3, 0}, {0, -40, 0}, 0.1f, level, step));
  ASSERT_TRUE(close(step.feet.y, 0.0f));
  ASSERT_TRUE(step.grounded);
  ASSERT_TRUE(close(step.ground_normal, {0, 1, 0}));
  // A shorter fall leaves it airborne, at the distance the fall actually covered.
  ASSERT_TRUE(move_capsule3d(rules, {0, 3, 0}, {0, -20, 0}, 0.1f, level, step));
  ASSERT_TRUE(close(step.feet.y, 1.0f));
  ASSERT_TRUE(!step.grounded);
  // Standing on the floor with a downward velocity does not sink a hair per step.
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {0, -20, 0}, 0.1f, level, step));
  ASSERT_TRUE(close(step.feet.y, 0.0f));
  ASSERT_TRUE(step.grounded);
  ASSERT_TRUE(close(step.travelled, {0, 0, 0}));
  // Walking off a ledge leaves the character airborne once it is clear of the ledge. A box's grown
  // boundary is a box, so the ledge keeps the capsule grounded until its lowest sphere centre passes
  // the ledge edge by a full radius - the same rounding the query documents, and the forgiving
  // direction at a ledge.
  BoxLevel gap;
  gap.volumes.push_back(box_at(-10, -0.5f, 0, 20, 1, 40));
  ASSERT_TRUE(move_capsule3d(rules, {-1, 0, 0}, {6, 0, 0}, 0.2f, gap, step));
  ASSERT_TRUE(step.grounded);
  ASSERT_TRUE(close(step.feet.x, 0.2f));
  ASSERT_TRUE(move_capsule3d(rules, {0.5f, 0, 0}, {6, 0, 0}, 0.2f, gap, step));
  ASSERT_TRUE(!step.grounded);
  ASSERT_TRUE(close(step.feet.x, 1.7f));
  // A jump moves the capsule up the whole distance and leaves the ground.
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {0, 6, 0}, 0.1f, level, step));
  ASSERT_TRUE(close(step.feet.y, 0.6f));
  ASSERT_TRUE(!step.grounded);
  // A ceiling stops a jump at the true distance: the capsule top starts at 1.6 and the underside
  // is at 2.0, so it travels 0.4 of the 0.6 requested.
  BoxLevel low;
  low.volumes.push_back(box_at(0, -0.5f, 0, 40, 1, 40));
  low.volumes.push_back(box_at(0, 2.5f, 0, 40, 1, 40));
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {0, 10, 0}, 0.1f, low, step));
  ASSERT_TRUE(close(step.feet.y, 0.4f));
  ASSERT_TRUE(step.blocked_by > 0);
}

TEST(CapsuleMove3D, RefusesASlopeTheControllerWasToldNotToWalkOn) {
  CapsuleRules3D rules;
  rules.radius = 0.35f; rules.height = 1.6f; rules.step_height = 0.05f;
  BoxLevel ramp_level;
  Collider3D ramp;
  ramp.size_x = 20; ramp.size_y = 1; ramp.size_z = 4;
  // Pitched 30 degrees, so its surface normal is 30 degrees off vertical: normal.y = cos30.
  ramp_level.volumes.push_back(box_in(ramp, pitched(30, 0)));
  CapsuleStep3D step;
  // Walkable: a 30-degree slope is inside the controller's limit, so the capsule lands and stands.
  rules.max_slope_cos = 0.4f;
  ASSERT_TRUE(move_capsule3d(rules, {0, 1, 0}, {0, -20, 0}, 0.1f, ramp_level, step));
  ASSERT_TRUE(step.grounded);
  ASSERT_TRUE(close(step.ground_normal.y, 0.8660254f));
  const float landed_y = step.feet.y;
  ASSERT_TRUE(move_capsule3d(rules, step.feet, {0, -20, 0}, 0.1f, ramp_level, step));
  ASSERT_TRUE(step.grounded);
  ASSERT_TRUE(close(step.feet.y, landed_y));
  // Refused: only a level surface counts as walkable, so the same contact is reported as not a
  // floor. Solidity still holds the capsule up - it is stopped by the surface, not passed through it
  // - but grounded stays false, which is what tells the game it cannot jump from here or snap to it.
  CapsuleRules3D flat_only = rules;
  flat_only.max_slope_cos = 1.0f;
  ASSERT_TRUE(move_capsule3d(flat_only, {0, 1, 0}, {0, -20, 0}, 0.1f, ramp_level, step));
  ASSERT_TRUE(!step.grounded);
  ASSERT_TRUE(close(step.ground_normal.y, 0.8660254f));
  ASSERT_TRUE(close(step.feet.y, landed_y));
  ASSERT_TRUE(move_capsule3d(flat_only, step.feet, {0, -20, 0}, 0.1f, ramp_level, step));
  ASSERT_TRUE(!step.grounded);
  ASSERT_TRUE(close(step.feet.y, landed_y));
}

TEST(CapsuleMove3D, EscapesGeometryAndRefusesImpossibleRules) {
  CapsuleRules3D rules;
  BoxLevel level;
  level.volumes.push_back(box_at(0, -0.5f, 0, 40, 1, 40));
  level.volumes.push_back(box_at(0, 4, 0, 4, 8, 4));
  CapsuleStep3D step;
  // Dropped inside a box: the capsule pushes out along the shortest normal until it is clear,
  // instead of freezing, and ends up outside the box's face at x = 2 by its own radius.
  ASSERT_TRUE(move_capsule3d(rules, {0, 4, 0}, {0, 0, 0}, 0.1f, level, step));
  ASSERT_TRUE(close(step.feet.x, 2.0f + rules.radius));
  ASSERT_TRUE(close(step.feet.y, 4.0f));
  ASSERT_TRUE(step.blocked_by > 0);
  // A character resting on a floor is not "inside" it, so nothing is lifted.
  BoxLevel plain;
  plain.volumes.push_back(box_at(0, -0.5f, 0, 40, 1, 40));
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {0, 0, 0}, 0.1f, plain, step));
  ASSERT_TRUE(close(step.feet, {0, 0, 0}));
  ASSERT_TRUE(step.blocked_by == 0);
  // Rules that are not a capsule, and a step length that is not a duration.
  CapsuleRules3D flat = rules;
  flat.height = 2 * rules.radius;
  ASSERT_TRUE(!move_capsule3d(flat, {0, 0, 0}, {0, 0, 0}, 0.1f, level, step));
  CapsuleRules3D sunken = rules;
  sunken.step_height = rules.height;
  ASSERT_TRUE(!move_capsule3d(sunken, {0, 0, 0}, {0, 0, 0}, 0.1f, level, step));
  CapsuleRules3D steep = rules;
  steep.max_slope_cos = -2;
  ASSERT_TRUE(!move_capsule3d(steep, {0, 0, 0}, {0, 0, 0}, 0.1f, level, step));
  ASSERT_TRUE(!move_capsule3d(rules, {0, NAN, 0}, {0, 0, 0}, 0.1f, level, step));
  ASSERT_TRUE(!move_capsule3d(rules, {0, 0, 0}, {NAN, 0, 0}, 0.1f, level, step));
  ASSERT_TRUE(!move_capsule3d(rules, {0, 0, 0}, {0, 0, 0}, 0, level, step));
  ASSERT_TRUE(!move_capsule3d(rules, {0, 0, 0}, {0, 0, 0}, -1, level, step));
  ASSERT_TRUE(!move_capsule3d(rules, {0, 0, 0}, {0, 0, 0}, INFINITY, level, step));
  // An empty level moves the capsule the whole requested distance.
  BoxLevel empty_level;
  ASSERT_TRUE(move_capsule3d(rules, {0, 0, 0}, {4, 0, 2}, 0.5f, empty_level, step));
  ASSERT_TRUE(close(step.travelled, {2, 0, 1}));
  ASSERT_TRUE(close(step.feet, {2, 0, 1}));
  ASSERT_TRUE(!step.grounded);
  ASSERT_TRUE(step.blocked_by == 0);
}

TEST(CapsuleMove3D, CanWalkAwayFromAWallAfterPressingIntoIt) {
  CapsuleRules3D rules;
  rules.radius = 0.30f; rules.height = 1.52f; rules.step_height = 0.14f;
  BoxLevel level;
  level.volumes.push_back(box_at(0, -0.175f, 26, 20, 0.35f, 20));
  level.volumes.push_back(box_at(0, 0.24f, 32, 12, 0.48f, 0.35f));
  CapsuleStep3D step;
  Vec3D feet{2.9f, 0.0f, 31.4f};
  // Walk into the south wall until stopped, then walk straight back out.
  for(int i = 0; i < 20; ++i) {
    ASSERT_TRUE(move_capsule3d(rules, feet, {0, 0, 4.25f}, 0.01f, level, step));
    feet = step.feet;
  }
  const float at_wall_z = feet.z;
  ASSERT_TRUE(move_capsule3d(rules, feet, {0, 0, -4.25f}, 0.01f, level, step));
  ASSERT_TRUE(step.feet.z < at_wall_z - 0.03f);
  ASSERT_TRUE(step.blocked_by == 0);
}
