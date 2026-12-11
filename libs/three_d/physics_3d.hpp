#pragma once
#include "three_d.hpp"

namespace sdk {
enum class PhysicsError3D : uint8_t {
  None, InvalidConfig, InvalidBody, InvalidPose, InvalidVelocity, InvalidConstraint,
  InvalidRope, InvalidZone, InvalidHandle, ResourceInUse, CapacityExceeded,
  InvalidTimeStep, UpdateBusy, InvalidRay, OutOfMemory
};
BLIT3D_VARIANT_BEGIN
const char *error_text(PhysicsError3D) noexcept;
BLIT3D_VARIANT_END
struct PhysicsBody3D { Handle3D value{}; explicit operator bool() const noexcept { return bool(value); } };
struct PhysicsConstraint3D { Handle3D value{}; explicit operator bool() const noexcept { return bool(value); } };
struct PhysicsRope3D { Handle3D value{}; explicit operator bool() const noexcept { return bool(value); } };
/// @brief How a body moves. uint32_t storage so RigidBody3D can register it as a scene field.
enum class PhysicsMode3D : uint32_t { Static, Dynamic, Kinematic };
/// @brief Collider shape: full-size box, sphere, Y capsule, polygonal Y cylinder, or convex mesh.
enum class PhysicsShape3D : uint32_t { Box, Sphere, Capsule, Cylinder, Convex };
/// @brief Joint3D constraint: fixed distance, or scalar point.
enum class PhysicsJointKind3D : uint32_t { Distance, Point };
struct PhysicsPose3D {
  Vec3D position{};
  float rotation_x=0, rotation_y=0, rotation_z=0, rotation_w=1;
};
struct PhysicsConfig3D {
  uint16_t max_bodies=48, max_constraints=24, max_ropes=8;
  float fixed_step=.01f;
  Vec3D gravity{0,-9.81f,0};
};
struct PhysicsBodyDesc3D {
  PhysicsPose3D pose{};
  PhysicsMode3D mode=PhysicsMode3D::Dynamic;
  PhysicsShape3D shape=PhysicsShape3D::Box;
  Vec3D size{1,1,1}, offset{};
  float radius=.5f, half_height=.5f;
  const Vec3D *convex_points=nullptr; size_t convex_count=0;
  float mass=1, friction=.5f, restitution=.1f;
  float linear_damping=.01f, angular_damping=.05f, gravity_scale=1;
  bool can_sleep=true, trigger=false;
  /// Initial dynamic centre-of-mass velocities; static/kinematic ignore these.
  Vec3D velocity{}, angular_velocity{};
};
struct PhysicsBodyState3D {
  PhysicsPose3D pose{};
  Vec3D velocity{}, angular_velocity{};
  bool sleeping=false;
};
struct PhysicsConstraintDesc3D {
  PhysicsJointKind3D kind=PhysicsJointKind3D::Distance;
  PhysicsBody3D a{}, b{};
  Vec3D anchor_a{}, anchor_b{};
  float rest_length=1, frequency=0, damping=.7f;
  bool enabled=true;
};
struct PhysicsRopeDesc3D {
  Vec3D start{-1,2,0}, end{1,2,0};
  uint16_t segments=16, iterations=8;
  bool fixed_start=true, fixed_end=true;
  float air_damping=.99f, floor_height=0, floor_friction=.8f, collision_friction=.3f;
};
struct PhysicsRopeNode3D { Vec3D position{}; bool fixed=false; };
struct PhysicsBuoyancyZone3D {
  Vec3D minimum{-1,-1,-1}, maximum{1,1,1};
  float surface=1, density=1.5f, linear_drag=2, angular_drag=2;
};
struct PhysicsContactPoint3D { Vec3D point_a{}, point_b{}; float penetration=0, normal_impulse=0; };
struct PhysicsContact3D {
  PhysicsBody3D a{}, b{}; Vec3D normal{};
  PhysicsContactPoint3D points[4]{};
  uint8_t point_count=0;
  bool real=false, trigger=false;
};
struct PhysicsRayHit3D { PhysicsBody3D body{}; Vec3D point{}, normal{}; float distance=0; };

BLIT3D_VARIANT_BEGIN
/// Independent CPU-only world; no renderer/display session is needed. Storage is
/// allocated at creation only. Updates across worlds are serialized (native EPA
/// scratch is shared); reentrant/concurrent update returns UpdateBusy.
/// Mutations/queries on one world require external serialization with its update;
/// the global update guard protects collision scratch, not concurrent editing.
/// Dynamic speeds retain native clamps (40 metres/sec, 15 radians/sec);
/// kinematic targets infer linear velocity capped at 8 metres/sec.
/// Offsets locate the collider centre/centre of mass relative to the published
/// body origin. Convex points are copied and centred by their bounds, retaining
/// that additional offset. Angular velocities use world radians/sec.
class Physics3D {
public:
  static std::unique_ptr<Physics3D> create(const PhysicsConfig3D&, PhysicsError3D&);
  ~Physics3D();
  Physics3D(const Physics3D&)=delete; Physics3D& operator=(const Physics3D&)=delete;
  Physics3D(Physics3D&&)=delete; Physics3D& operator=(Physics3D&&)=delete;
  PhysicsBody3D create_body(const PhysicsBodyDesc3D&, PhysicsError3D&);
  /// Attached constraints prevent destruction; remove them first.
  bool destroy(PhysicsBody3D, PhysicsError3D&);
  bool set_pose(PhysicsBody3D, const PhysicsPose3D&, PhysicsError3D&);
  bool set_kinematic_target(PhysicsBody3D, const PhysicsPose3D&, PhysicsError3D&);
  /// Dynamic bodies only. Kinematic velocities are inferred from targets;
  /// linear velocity is the collider centre-of-mass velocity, not offset origin.
  bool set_velocity(PhysicsBody3D, Vec3D linear, Vec3D angular, PhysicsError3D&);
  /// Changes scalar material/mass/mode controls; shape/offset are immutable.
  bool set_properties(PhysicsBody3D, PhysicsMode3D, float mass, float friction,
    float restitution, float linear_damping, float angular_damping,
    float gravity_scale, bool can_sleep, bool trigger, PhysicsError3D&);
  bool body_state(PhysicsBody3D, PhysicsBodyState3D&, PhysicsError3D&) const;
  bool apply_impulse(PhysicsBody3D, Vec3D, PhysicsError3D&);
  bool apply_impulse_at(PhysicsBody3D, Vec3D, Vec3D world_point, PhysicsError3D&);
  bool apply_angular_impulse(PhysicsBody3D, Vec3D, PhysicsError3D&);
  /// Queued forces/torques persist until the next actual fixed step, apply in
  /// every adaptive subdivision of that step, then clear (not persistent forces).
  bool apply_force(PhysicsBody3D, Vec3D, PhysicsError3D&);
  bool apply_force_at(PhysicsBody3D, Vec3D, Vec3D world_point, PhysicsError3D&);
  bool apply_torque(PhysicsBody3D, Vec3D, PhysicsError3D&);
  PhysicsConstraint3D create_constraint(const PhysicsConstraintDesc3D&, PhysicsError3D&);
  bool set_constraint(PhysicsConstraint3D, const PhysicsConstraintDesc3D&, PhysicsError3D&);
  bool destroy(PhysicsConstraint3D, PhysicsError3D&);
  /// Native Point is a scalar zero-distance constraint, not a 3-axis ball joint.
  PhysicsRope3D create_rope(const PhysicsRopeDesc3D&, PhysicsError3D&);
  bool destroy(PhysicsRope3D, PhysicsError3D&);
  uint16_t rope_node_count(PhysicsRope3D) const noexcept;
  bool rope_node(PhysicsRope3D, uint16_t, PhysicsRopeNode3D&, PhysicsError3D&) const;
  bool set_rope_node(PhysicsRope3D, uint16_t, Vec3D, bool fixed, PhysicsError3D&);
  bool set_rope_properties(PhysicsRope3D, uint16_t iterations, float air_damping,
    float floor_height, float floor_friction, float collision_friction, PhysicsError3D&);
  /// One-way node projection: sphere exact, other shapes oriented-box bounds;
  /// no segment/self/thickness collision or reaction forces. Triggers excluded.
  /// Approximate buoyancy: four lower-box samples, world-Y surface, spheres skipped.
  bool set_buoyancy_zones(const PhysicsBuoyancyZone3D*, size_t, PhysicsError3D&);
  bool set_gravity(Vec3D, PhysicsError3D&);
  Vec3D gravity() const noexcept;
  float fixed_step() const noexcept;
  /// Accumulates seconds; rejects a backlog exceeding 16 steps without mutation.
  /// Each whole configured step is synchronous; publishes current poses, never
  /// the upstream no-op interpolation. Zero elapsed is a valid no-op.
  bool update(float elapsed_seconds, PhysicsError3D&);
  uint16_t contact_count() const noexcept;
  bool contact(uint16_t, PhysicsContact3D&) const noexcept;
  /// Normalizes direction; false + None means no hit and preserves output.
  /// Native capsule/cylinder raycasts test endpoint spheres only; convex uses
  /// its oriented bounding box. Sphere/box paths match their actual geometry.
  bool raycast(Vec3D origin, Vec3D direction, float max_distance, PhysicsRayHit3D&, PhysicsError3D&) const;
private:
  Physics3D(); struct Impl; std::unique_ptr<Impl> impl_;
};
BLIT3D_VARIANT_END
}
