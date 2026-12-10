#pragma once
#include "registry.hpp"
#include "../three_d/physics_3d.hpp" // Enum and value types only; no physics world linkage.

namespace sdk {
/// @brief Materials are in [0,1].
struct RigidBody3D {
  PhysicsMode3D mode=PhysicsMode3D::Dynamic;
  float mass=1, friction=.5f, restitution=.1f, linear_damping=.01f,
    angular_damping=.05f, gravity_scale=1;
  bool can_sleep=true, trigger=false, enabled=true;
};
/// @brief A box uses its full size; a convex mesh has 4..32 exact vertices. Offset is the local collider centre.
struct Collider3D {
  PhysicsShape3D shape=PhysicsShape3D::Box;
  float size_x=1, size_y=1, size_z=1, radius=.5f, half_height=.5f,
    offset_x=0, offset_y=0, offset_z=0;
  char convex_mesh[path_field_size]={};
};
/// @brief World linear metres/sec and angular radians/sec; not Motion3D degrees/sec.
struct Velocity3D { float x=0, y=0, z=0, angular_x=0, angular_y=0, angular_z=0; };
/// @brief Anchors are local to each body origin.
struct Joint3D {
  PhysicsJointKind3D kind=PhysicsJointKind3D::Distance; Entity a{}, b{};
  float anchor_a_x=0, anchor_a_y=0, anchor_a_z=0, anchor_b_x=0, anchor_b_y=0,
    anchor_b_z=0, rest_length=1, frequency=0, damping=.7f;
  bool enabled=true;
};
/// @brief Endpoints local to optional Transform3D. Radius is visualization only:
/// native collisions project nodes one-way, not thick segments.
struct Rope3D {
  float start_x=-1, start_y=2, start_z=0, end_x=1, end_y=2, end_z=0;
  uint32_t segments=16; bool fixed_start=true, fixed_end=true;
  uint32_t iterations=8;
  float air_damping=.99f, floor_height=0, floor_friction=.8f,
    collision_friction=.3f, radius=.04f;
  bool enabled=true;
};
/// @brief World-axis-aligned bounds/world-Y water. Native four-corner approximate
/// buoyancy skips spheres; density is a multiplier (1 balances full submersion).
struct BuoyancyZone3D {
  float min_x=-1, min_y=-1, min_z=-1, max_x=1, max_y=1, max_z=1,
    surface=1, density=1.5f, linear_drag=2, angular_drag=2;
  bool enabled=true;
};
// Allocation-free scalar validation; scene preparation additionally validates
// entity references, convex assets and affine support.
/// @brief Check a RigidBody3D's scalar fields.
/// @param value The component.
/// @return nullptr when valid, else a static message naming the problem.
const char *validate_rigidbody3d(const RigidBody3D &value) noexcept;
/// @brief Check a Collider3D's scalar fields.
/// @param value The component.
/// @return nullptr when valid, else a static message naming the problem.
const char *validate_collider3d(const Collider3D &value) noexcept;
/// @brief Check a Velocity3D's scalar fields.
/// @param value The component.
/// @return nullptr when valid, else a static message naming the problem.
const char *validate_velocity3d(const Velocity3D &value) noexcept;
/// @brief Check a Joint3D's scalar fields.
/// @param value The component.
/// @return nullptr when valid, else a static message naming the problem.
const char *validate_joint3d(const Joint3D &value) noexcept;
/// @brief Check a Rope3D's scalar fields.
/// @param value The component.
/// @return nullptr when valid, else a static message naming the problem.
const char *validate_rope3d(const Rope3D &value) noexcept;
/// @brief Check a BuoyancyZone3D's scalar fields.
/// @param value The component.
/// @return nullptr when valid, else a static message naming the problem.
const char *validate_buoyancyzone3d(const BuoyancyZone3D &value) noexcept;
}
