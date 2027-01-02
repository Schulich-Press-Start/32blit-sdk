#pragma once
#include "three_d.hpp"

namespace sdk {
/// @brief Physics failure reasons; error_text gives the full rule for each.
enum class PhysicsError3D : uint8_t {
  None, InvalidConfig, InvalidBody, InvalidPose, InvalidVelocity, InvalidConstraint,
  InvalidRope, InvalidZone, InvalidHandle, ResourceInUse, CapacityExceeded,
  InvalidTimeStep, UpdateBusy, InvalidRay, OutOfMemory
};
BLIT3D_VARIANT_BEGIN
/// @brief Describe a physics error, including the valid ranges that were broken.
/// @return A static English string.
const char *error_text(PhysicsError3D) noexcept;
BLIT3D_VARIANT_END
/// @brief A rigid body created by Physics3D::create_body.
struct PhysicsBody3D {
  /// @brief The underlying handle.
  Handle3D value{};
  /// @brief true for a non-empty handle.
  explicit operator bool() const noexcept { return bool(value); }
};
/// @brief A joint created by Physics3D::create_constraint.
struct PhysicsConstraint3D {
  /// @brief The underlying handle.
  Handle3D value{};
  /// @brief true for a non-empty handle.
  explicit operator bool() const noexcept { return bool(value); }
};
/// @brief A rope created by Physics3D::create_rope.
struct PhysicsRope3D {
  /// @brief The underlying handle.
  Handle3D value{};
  /// @brief true for a non-empty handle.
  explicit operator bool() const noexcept { return bool(value); }
};
/// @brief How a body moves. uint32_t storage so RigidBody3D can register it as a scene field.
enum class PhysicsMode3D : uint32_t { Static, Dynamic, Kinematic };
/// @brief Collider shape: full-size box, sphere, Y capsule, polygonal Y cylinder, or convex mesh.
enum class PhysicsShape3D : uint32_t { Box, Sphere, Capsule, Cylinder, Convex };
/// @brief Joint3D constraint: fixed distance, or scalar point.
/// Native Point is a scalar zero-distance constraint, not a 3-axis ball joint.
enum class PhysicsJointKind3D : uint32_t { Distance, Point };
/// @brief Body origin position and rotation quaternion (x, y, z, w).
struct PhysicsPose3D {
  /// @brief Position in world units (metres).
  Vec3D position{};
  /// @brief Quaternion x component.
  float rotation_x=0;
  /// @brief Quaternion y component.
  float rotation_y=0;
  /// @brief Quaternion z component.
  float rotation_z=0;
  /// @brief Quaternion w component; (0, 0, 0, 1) is no rotation.
  float rotation_w=1;
};
/// @brief Fixed world limits and step settings, reserved at creation.
struct PhysicsConfig3D {
  /// @brief Most bodies, 1 to 48.
  uint16_t max_bodies=48;
  /// @brief Most constraints, 0 to 24.
  uint16_t max_constraints=24;
  /// @brief Most ropes, 0 to 64.
  uint16_t max_ropes=8;
  /// @brief Simulation step in seconds, 0.0001 to 0.1.
  float fixed_step=.01f;
  /// @brief Gravity in metres per second squared.
  Vec3D gravity{0,-9.81f,0};
};
/// @brief Everything needed to create a body.
struct PhysicsBodyDesc3D {
  /// @brief Starting pose of the body origin.
  PhysicsPose3D pose{};
  /// @brief Static, Dynamic or Kinematic.
  PhysicsMode3D mode=PhysicsMode3D::Dynamic;
  /// @brief Collider shape.
  PhysicsShape3D shape=PhysicsShape3D::Box;
  /// @brief Full box size in world units (Box only).
  Vec3D size{1,1,1};
  /// @brief Collider centre relative to the body origin.
  Vec3D offset{};
  /// @brief Radius for Sphere, Capsule and Cylinder.
  float radius=.5f;
  /// @brief Half the straight length along Y for Capsule and Cylinder (Cylinder needs at least 0.05).
  float half_height=.5f;
  /// @brief Hull points for Convex; copied at creation.
  const Vec3D *convex_points=nullptr;
  /// @brief Number of hull points, 4 to 32.
  size_t convex_count=0;
  /// @brief Mass in kilograms (Dynamic only).
  float mass=1;
  /// @brief Surface friction.
  float friction=.5f;
  /// @brief Bounciness; 0 does not bounce.
  float restitution=.1f;
  /// @brief Linear velocity damping.
  float linear_damping=.01f;
  /// @brief Angular velocity damping.
  float angular_damping=.05f;
  /// @brief Multiplier on world gravity; 0 floats.
  float gravity_scale=1;
  /// @brief Allow the body to sleep when it comes to rest.
  bool can_sleep=true;
  /// @brief Report contacts without a collision response.
  bool trigger=false;
  /// @brief What kind of thing the body is, from 0 to 31.
  uint32_t category=0;
  /// @brief The categories it collides with, one bit per category. Two bodies touch only when each
  /// one's mask has the other one's category. The default accepts every category.
  uint32_t mask=UINT32_MAX;
  /// Initial dynamic centre-of-mass velocities; static/kinematic ignore these.
  Vec3D velocity{};
  /// @brief Initial angular velocity in world radians per second (Dynamic only).
  Vec3D angular_velocity{};
};
/// @brief A body's current state, read with Physics3D::body_state.
struct PhysicsBodyState3D {
  /// @brief Pose of the body origin.
  PhysicsPose3D pose{};
  /// @brief Centre-of-mass velocity in metres per second.
  Vec3D velocity{};
  /// @brief Angular velocity in world radians per second.
  Vec3D angular_velocity{};
  /// @brief The body is asleep.
  bool sleeping=false;
};
/// @brief Everything needed to create or change a joint between two bodies.
struct PhysicsConstraintDesc3D {
  /// @brief Distance or Point.
  PhysicsJointKind3D kind=PhysicsJointKind3D::Distance;
  /// @brief First body.
  PhysicsBody3D a{};
  /// @brief Second body; must differ from a.
  PhysicsBody3D b{};
  /// @brief Attachment point on a, in a's local space.
  Vec3D anchor_a{};
  /// @brief Attachment point on b, in b's local space.
  Vec3D anchor_b{};
  /// @brief Target distance between the anchors (Distance only).
  float rest_length=1;
  /// @brief Spring frequency in hertz; 0 is rigid.
  float frequency=0;
  /// @brief Spring damping ratio.
  float damping=.7f;
  /// @brief The joint is active.
  bool enabled=true;
};
/// @brief Everything needed to create a rope: a chain of point nodes between two ends.
struct PhysicsRopeDesc3D {
  /// @brief First end in world units.
  Vec3D start{-1,2,0};
  /// @brief Last end; must differ from start.
  Vec3D end{1,2,0};
  /// @brief Number of segments, 1 to 63 (nodes = segments + 1).
  uint16_t segments=16;
  /// @brief Solver iterations per step, 1 to 32; more is stiffer and slower.
  uint16_t iterations=8;
  /// @brief Pin the first node in place.
  bool fixed_start=true;
  /// @brief Pin the last node in place.
  bool fixed_end=true;
  /// @brief Velocity kept per step, 0 to 1.
  float air_damping=.99f;
  /// @brief Height of the rope's floor plane.
  float floor_height=0;
  /// @brief Friction against the floor, 0 to 1.
  float floor_friction=.8f;
  /// @brief Friction against bodies, 0 to 1.
  float collision_friction=.3f;
};
/// @brief One rope node.
struct PhysicsRopeNode3D {
  /// @brief World position.
  Vec3D position{};
  /// @brief The node is pinned.
  bool fixed=false;
};
/// @brief An axis-aligned water volume. Up to eight zones per world.
struct PhysicsBuoyancyZone3D {
  /// @brief Lower corner in world units.
  Vec3D minimum{-1,-1,-1};
  /// @brief Upper corner.
  Vec3D maximum{1,1,1};
  /// @brief Water surface height; between minimum.y and maximum.y.
  float surface=1;
  /// @brief Fluid density; higher pushes up harder.
  float density=1.5f;
  /// @brief Linear drag while submerged.
  float linear_drag=2;
  /// @brief Angular drag while submerged.
  float angular_drag=2;
};
/// @brief One point of a contact.
struct PhysicsContactPoint3D {
  /// @brief Contact point on body a, in world space.
  Vec3D point_a{};
  /// @brief Contact point on body b, in world space.
  Vec3D point_b{};
  /// @brief Overlap depth; positive when the bodies overlap.
  float penetration=0;
  /// @brief Impulse applied along the normal in the last step.
  float normal_impulse=0;
};
/// @brief A contact between two bodies, read with Physics3D::contact.
struct PhysicsContact3D {
  /// @brief First body.
  PhysicsBody3D a{};
  /// @brief Second body.
  PhysicsBody3D b{};
  /// @brief Contact normal.
  Vec3D normal{};
  /// @brief Contact points; the first point_count are valid.
  PhysicsContactPoint3D points[4]{};
  /// @brief Valid entries in points, up to 4.
  uint8_t point_count=0;
  /// @brief At least one point has positive penetration (the bodies touch, not only nearly).
  bool real=false;
  /// @brief Either body is a trigger.
  bool trigger=false;
};
/// @brief The closest hit found by Physics3D::raycast.
struct PhysicsRayHit3D {
  /// @brief Body hit.
  PhysicsBody3D body{};
  /// @brief Hit point in world space.
  Vec3D point{};
  /// @brief Surface normal at the hit.
  Vec3D normal{};
  /// @brief Distance from the ray origin.
  float distance=0;
};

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
/// Every operation that takes an error sets it to None on success and returns false on failure.
class Physics3D {
public:
  /// @brief Create a world, reserving every limit in the config.
  /// @return The world, or null with InvalidConfig or OutOfMemory.
  static std::unique_ptr<Physics3D> create(const PhysicsConfig3D&, PhysicsError3D&);
  /// @brief Destroy the world and everything in it.
  ~Physics3D();
  Physics3D(const Physics3D&)=delete; Physics3D& operator=(const Physics3D&)=delete;
  Physics3D(Physics3D&&)=delete; Physics3D& operator=(Physics3D&&)=delete;
  /// @brief Add a body.
  /// @return The body, or an empty handle with InvalidBody, InvalidPose or CapacityExceeded.
  PhysicsBody3D create_body(const PhysicsBodyDesc3D&, PhysicsError3D&);
  /// Attached constraints prevent destruction; remove them first.
  bool destroy(PhysicsBody3D, PhysicsError3D&);
  /// @brief Teleport a body origin to a pose.
  bool set_pose(PhysicsBody3D, const PhysicsPose3D&, PhysicsError3D&);
  /// @brief Set the pose a Kinematic body moves to over the next step; other modes return InvalidBody.
  bool set_kinematic_target(PhysicsBody3D, const PhysicsPose3D&, PhysicsError3D&);
  /// Dynamic bodies only. Kinematic velocities are inferred from targets;
  /// linear velocity is the collider centre-of-mass velocity, not offset origin.
  bool set_velocity(PhysicsBody3D, Vec3D linear, Vec3D angular, PhysicsError3D&);
  /// Changes scalar material/mass/mode controls; shape/offset are immutable.
  bool set_properties(PhysicsBody3D, PhysicsMode3D, float mass, float friction,
    float restitution, float linear_damping, float angular_damping,
    float gravity_scale, bool can_sleep, bool trigger, PhysicsError3D&);
  /// @brief Change which bodies a body collides with. Wakes every body, because one may have rested on this one.
  /// @param category What kind of thing the body is, from 0 to 31; InvalidBody otherwise.
  /// @param mask The categories it accepts, one bit per category. Both bodies must accept each other.
  bool set_filter(PhysicsBody3D, uint32_t category, uint32_t mask, PhysicsError3D&);
  /// @brief Read a body's pose, velocities and sleep state into the state argument.
  bool body_state(PhysicsBody3D, PhysicsBodyState3D&, PhysicsError3D&) const;
  /// @brief Apply a linear impulse at the centre of mass (Dynamic only).
  bool apply_impulse(PhysicsBody3D, Vec3D, PhysicsError3D&);
  /// @brief Apply an impulse at a world point, which can also spin the body (Dynamic only).
  bool apply_impulse_at(PhysicsBody3D, Vec3D, Vec3D world_point, PhysicsError3D&);
  /// @brief Apply an angular impulse (Dynamic only).
  bool apply_angular_impulse(PhysicsBody3D, Vec3D, PhysicsError3D&);
  /// Queued forces/torques persist until the next actual fixed step, apply in
  /// every adaptive subdivision of that step, then clear (not persistent forces).
  bool apply_force(PhysicsBody3D, Vec3D, PhysicsError3D&);
  /// @brief Queue a force at a world point for the next step (Dynamic only).
  bool apply_force_at(PhysicsBody3D, Vec3D, Vec3D world_point, PhysicsError3D&);
  /// @brief Queue a torque for the next step (Dynamic only).
  bool apply_torque(PhysicsBody3D, Vec3D, PhysicsError3D&);
  /// @brief Join two bodies.
  /// @return The constraint, or an empty handle with InvalidConstraint or CapacityExceeded.
  PhysicsConstraint3D create_constraint(const PhysicsConstraintDesc3D&, PhysicsError3D&);
  /// @brief Replace a constraint's settings.
  bool set_constraint(PhysicsConstraint3D, const PhysicsConstraintDesc3D&, PhysicsError3D&);
  /// @brief Remove a constraint.
  bool destroy(PhysicsConstraint3D, PhysicsError3D&);
  /// @brief Add a rope.
  /// @return The rope, or an empty handle with InvalidRope or CapacityExceeded.
  PhysicsRope3D create_rope(const PhysicsRopeDesc3D&, PhysicsError3D&);
  /// @brief Remove a rope.
  bool destroy(PhysicsRope3D, PhysicsError3D&);
  /// @brief Number of nodes in a rope.
  /// @return 0 for an invalid handle.
  uint16_t rope_node_count(PhysicsRope3D) const noexcept;
  /// @brief Read node `index` (second argument) of a rope.
  bool rope_node(PhysicsRope3D, uint16_t, PhysicsRopeNode3D&, PhysicsError3D&) const;
  /// @brief Move a rope node to a world position and pin or release it.
  bool set_rope_node(PhysicsRope3D, uint16_t, Vec3D, bool fixed, PhysicsError3D&);
  /// @brief Change a rope's solver and friction settings (same ranges as PhysicsRopeDesc3D).
  bool set_rope_properties(PhysicsRope3D, uint16_t iterations, float air_damping,
    float floor_height, float floor_friction, float collision_friction, PhysicsError3D&);
  /// @brief Replace the buoyancy zones (up to eight; a count of 0 removes them). Rope collision with
  /// bodies is a one-way node projection: sphere exact, other shapes oriented-box bounds;
  /// no segment/self/thickness collision or reaction forces. Triggers excluded.
  /// Approximate buoyancy: four lower-box samples, world-Y surface, spheres skipped.
  bool set_buoyancy_zones(const PhysicsBuoyancyZone3D*, size_t, PhysicsError3D&);
  /// @brief Change world gravity, including for ropes.
  bool set_gravity(Vec3D, PhysicsError3D&);
  /// @brief Current gravity.
  Vec3D gravity() const noexcept;
  /// @brief The configured step in seconds.
  float fixed_step() const noexcept;
  /// Accumulates seconds; rejects a backlog exceeding 16 steps without mutation.
  /// Each whole configured step is synchronous; publishes current poses, never
  /// the upstream no-op interpolation. Zero elapsed is a valid no-op.
  bool update(float elapsed_seconds, PhysicsError3D&);
  /// @brief Number of contacts from the last step.
  uint16_t contact_count() const noexcept;
  /// @brief Read contact `index` (first argument), 0 to contact_count() - 1.
  /// @return false for an index out of range.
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
