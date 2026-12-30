#pragma once
#include "registry.hpp"
// Rope3D carries a LightingMode3D, so its inspector needs the same choice labels
// three_d_components.hpp uses for MeshRenderer3D.
#include "component_choices_3d.hpp"
// Enum and value types only; no physics world linkage.
#include "../three_d/physics_3d.hpp"

namespace sdk {
/// @brief Materials are in [0,1].
struct RigidBody3D {
  PhysicsMode3D mode=PhysicsMode3D::Dynamic;
  float mass=1, friction=.5f, restitution=.1f, linear_damping=.01f,
    angular_damping=.05f, gravity_scale=1;
  bool can_sleep=true, trigger=false, enabled=true;
};
/** @var RigidBody3D::mode
    @brief Static, Dynamic or Kinematic. */
/** @var RigidBody3D::mass
    @brief Mass in kilograms (Dynamic only). */
/** @var RigidBody3D::friction
    @brief Surface friction, 0 to 1. */
/** @var RigidBody3D::restitution
    @brief Bounciness, 0 to 1; 0 does not bounce. */
/** @var RigidBody3D::linear_damping
    @brief Linear velocity damping. */
/** @var RigidBody3D::angular_damping
    @brief Angular velocity damping. */
/** @var RigidBody3D::gravity_scale
    @brief Multiplier on world gravity; 0 floats. */
/** @var RigidBody3D::can_sleep
    @brief Allow the body to sleep when it comes to rest. */
/** @var RigidBody3D::trigger
    @brief Report contacts without a collision response. */
/** @var RigidBody3D::enabled
    @brief Simulate the body at all. */
/// @brief A box uses its full size; a convex mesh has 4..32 exact vertices. Offset is the local collider centre.
struct Collider3D {
  PhysicsShape3D shape=PhysicsShape3D::Box;
  float size_x=1, size_y=1, size_z=1, radius=.5f, half_height=.5f,
    offset_x=0, offset_y=0, offset_z=0;
  char convex_mesh[path_field_size]={};
};
/** @var Collider3D::shape
    @brief Box, Sphere, Capsule, Cylinder or Convex. */
/** @var Collider3D::size_x
    @brief Full box size along x in world units (Box only). */
/** @var Collider3D::size_y
    @brief Full box size along y in world units (Box only). */
/** @var Collider3D::size_z
    @brief Full box size along z in world units (Box only). */
/** @var Collider3D::radius
    @brief Radius for Sphere, Capsule and Cylinder, in world units. */
/** @var Collider3D::half_height
    @brief Half the straight length along y for Capsule and Cylinder, in world units. */
/** @var Collider3D::offset_x
    @brief Collider centre relative to the body origin, x. */
/** @var Collider3D::offset_y
    @brief Collider centre relative to the body origin, y. */
/** @var Collider3D::offset_z
    @brief Collider centre relative to the body origin, z. */
/** @var Collider3D::convex_mesh
    @brief Project-relative mesh asset whose 4 to 32 vertices form the hull (Convex only). */
/// @brief World linear metres/sec and angular radians/sec; not Motion3D degrees/sec.
struct Velocity3D { float x=0, y=0, z=0, angular_x=0, angular_y=0, angular_z=0; };
/** @var Velocity3D::x
    @brief Linear velocity along x in metres per second. */
/** @var Velocity3D::y
    @brief Linear velocity along y in metres per second. */
/** @var Velocity3D::z
    @brief Linear velocity along z in metres per second. */
/** @var Velocity3D::angular_x
    @brief Angular velocity around the world x axis in radians per second. */
/** @var Velocity3D::angular_y
    @brief Angular velocity around the world y axis in radians per second. */
/** @var Velocity3D::angular_z
    @brief Angular velocity around the world z axis in radians per second. */
/// @brief Anchors are local to each body origin.
struct Joint3D {
  PhysicsJointKind3D kind=PhysicsJointKind3D::Distance; Entity a{}, b{};
  float anchor_a_x=0, anchor_a_y=0, anchor_a_z=0, anchor_b_x=0, anchor_b_y=0,
    anchor_b_z=0, rest_length=1, frequency=0, damping=.7f;
  bool enabled=true;
};
/** @var Joint3D::kind
    @brief Distance or Point. */
/** @var Joint3D::a
    @brief First body. */
/** @var Joint3D::b
    @brief Second body; must differ from a. */
/** @var Joint3D::anchor_a_x
    @brief Attachment point on a, in a's local space, x. */
/** @var Joint3D::anchor_a_y
    @brief Attachment point on a, in a's local space, y. */
/** @var Joint3D::anchor_a_z
    @brief Attachment point on a, in a's local space, z. */
/** @var Joint3D::anchor_b_x
    @brief Attachment point on b, in b's local space, x. */
/** @var Joint3D::anchor_b_y
    @brief Attachment point on b, in b's local space, y. */
/** @var Joint3D::anchor_b_z
    @brief Attachment point on b, in b's local space, z. */
/** @var Joint3D::rest_length
    @brief Target distance between the anchors (Distance only). */
/** @var Joint3D::frequency
    @brief Spring frequency in hertz; 0 is rigid. */
/** @var Joint3D::damping
    @brief Spring damping ratio. */
/** @var Joint3D::enabled
    @brief The joint is active. */
/// @brief Endpoints local to optional Transform3D. Radius is visualization only:
/// native collisions project nodes one-way, not thick segments.
struct Rope3D {
  float start_x=-1, start_y=2, start_z=0, end_x=1, end_y=2, end_z=0;
  uint32_t segments=16; bool fixed_start=true, fixed_end=true;
  uint32_t iterations=8;
  float air_damping=.99f, floor_height=0, floor_friction=.8f,
    collision_friction=.3f, radius=.04f;
  // Drawn appearance. A rope owns its visuals the way Sprite3D and Ui3D do, so a
  // MeshRenderer3D on the same entity does not style it and none of these fields is
  // a silent no-op. Defaults reproduce what the renderer has always drawn. Segments
  // are never textured, so the texture fields MeshRenderer3D has are left out.
  /// @brief Draw the segments at all; false still simulates the rope.
  bool visible=true, cast_shadows=false, double_sided=true;
  /// @brief How segments are lit.
  LightingMode3D lighting=LightingMode3D::Gouraud;
  /// @brief Segment tint multiplied with the shipped prism's own shading, 0 to 255 per channel.
  uint32_t r=165, g=115, b=65;
  /// @brief Simulate the rope at all.
  bool enabled=true;
};
/** @var Rope3D::start_x
    @brief First end, x. */
/** @var Rope3D::start_y
    @brief First end, y. */
/** @var Rope3D::start_z
    @brief First end, z. */
/** @var Rope3D::end_x
    @brief Last end, x; the ends must differ. */
/** @var Rope3D::end_y
    @brief Last end, y. */
/** @var Rope3D::end_z
    @brief Last end, z. */
/** @var Rope3D::segments
    @brief Number of segments, 1 to 63 (nodes = segments + 1). */
/** @var Rope3D::fixed_start
    @brief Pin the first node in place. */
/** @var Rope3D::fixed_end
    @brief Pin the last node in place. */
/** @var Rope3D::iterations
    @brief Solver iterations per step, 1 to 32; more is stiffer and slower. */
/** @var Rope3D::air_damping
    @brief Velocity kept per step, 0 to 1. */
/** @var Rope3D::floor_height
    @brief Height of the rope's floor plane. */
/** @var Rope3D::floor_friction
    @brief Friction against the floor, 0 to 1. */
/** @var Rope3D::collision_friction
    @brief Friction against bodies, 0 to 1. */
/** @var Rope3D::radius
    @brief Drawn thickness in world units; collisions treat the rope as points. */
/** @var Rope3D::cast_shadows
    @brief Project the rope's segments onto the directional shadow plane. */
/** @var Rope3D::double_sided
    @brief Draw back faces too. The drawn prism is closed, so false is usually correct and cheaper. */
/** @var Rope3D::g
    @brief Segment tint, green 0 to 255. */
/** @var Rope3D::b
    @brief Segment tint, blue 0 to 255. */
/** @var Rope3D::enabled
    @brief Simulate the rope at all. */
/// @brief World-axis-aligned bounds/world-Y water. Native four-corner approximate
/// buoyancy skips spheres; density is a multiplier (1 balances full submersion).
struct BuoyancyZone3D {
  float min_x=-1, min_y=-1, min_z=-1, max_x=1, max_y=1, max_z=1,
    surface=1, density=1.5f, linear_drag=2, angular_drag=2;
  bool enabled=true;
};
/** @var BuoyancyZone3D::min_x
    @brief Lower corner, x, in world units. */
/** @var BuoyancyZone3D::min_y
    @brief Lower corner, y. */
/** @var BuoyancyZone3D::min_z
    @brief Lower corner, z. */
/** @var BuoyancyZone3D::max_x
    @brief Upper corner, x. */
/** @var BuoyancyZone3D::max_y
    @brief Upper corner, y. */
/** @var BuoyancyZone3D::max_z
    @brief Upper corner, z. */
/** @var BuoyancyZone3D::surface
    @brief Water surface height; between min_y and max_y. */
/** @var BuoyancyZone3D::density
    @brief Fluid density multiplier; 1 balances full submersion, higher pushes up harder. */
/** @var BuoyancyZone3D::linear_drag
    @brief Linear drag while submerged. */
/** @var BuoyancyZone3D::angular_drag
    @brief Angular drag while submerged. */
/** @var BuoyancyZone3D::enabled
    @brief The zone is active. */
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
