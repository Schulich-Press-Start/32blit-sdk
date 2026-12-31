#include "physics_3d_components.hpp"
#include <cmath>
#include <cstring>

namespace sdk::detail {
template<> struct field_choices_of<PhysicsMode3D> {
  static constexpr FieldChoice values[] = {{0, "Static"}, {1, "Dynamic"}, {2, "Kinematic"}};
  static constexpr uint8_t count = 3;
};
template<> struct field_choices_of<PhysicsShape3D> {
  static constexpr FieldChoice values[] = {{0, "Box"}, {1, "Sphere"}, {2, "Capsule"}, {3, "Cylinder"}, {4, "Convex"}};
  static constexpr uint8_t count = 5;
};
template<> struct field_choices_of<PhysicsJointKind3D> {
  static constexpr FieldChoice values[] = {{0, "Distance"}, {1, "Point"}};
  static constexpr uint8_t count = 2;
};
}

namespace sdk {
SDK_COMPONENT(RigidBody3D, mode, mass, friction, restitution, linear_damping, angular_damping, gravity_scale, can_sleep, trigger, enabled);
  SDK_COMPONENT(Collider3D, shape, size_x, size_y, size_z, radius, half_height, offset_x, offset_y, offset_z, convex_mesh, category, mask);
SDK_COMPONENT(Velocity3D, x, y, z, angular_x, angular_y, angular_z);
SDK_COMPONENT(Joint3D, kind, a, b, anchor_a_x, anchor_a_y, anchor_a_z, anchor_b_x, anchor_b_y, anchor_b_z, rest_length, frequency, damping, enabled);
SDK_COMPONENT(Rope3D, start_x, start_y, start_z, end_x, end_y, end_z, segments, fixed_start, fixed_end, iterations, air_damping, floor_height, floor_friction, collision_friction, radius, visible, cast_shadows, double_sided, lighting, r, g, b, enabled);
SDK_COMPONENT(BuoyancyZone3D, min_x, min_y, min_z, max_x, max_y, max_z, surface, density, linear_drag, angular_drag, enabled);
SDK_COMPONENT(CharacterController3D, radius, height, step_height, max_slope_deg, gravity, collision_mask, snap_to_ground);
SDK_COMPONENT(TriggerVolume3D, half_x, half_y, half_z, collision_mask, enabled);
namespace {
bool bounded(float v) noexcept { return std::isfinite(v) && std::fabs(v)<=1000000; }
bool positive(float v) noexcept { return bounded(v) && v>=.0001f; }
bool nonnegative(float v) noexcept { return bounded(v) && v>=0; }
bool unit(float v) noexcept { return std::isfinite(v) && v>=0 && v<=1; }
bool xyz(float x,float y,float z) noexcept { return bounded(x)&&bounded(y)&&bounded(z); }
}
const char *validate_rigidbody3d(const RigidBody3D& v) noexcept {
  if(v.mode>PhysicsMode3D::Kinematic) return "RigidBody3D mode must be 0 (static), 1 (dynamic) or 2 (kinematic).";
  if(!nonnegative(v.mass) || (v.mode==PhysicsMode3D::Dynamic&&!positive(v.mass))) return "RigidBody3D mass must be finite, at most 1000000 and positive for dynamic bodies.";
  if(!unit(v.friction)||!unit(v.restitution)) return "RigidBody3D friction/restitution must be finite and in [0,1].";
  if(!nonnegative(v.linear_damping)||!nonnegative(v.angular_damping)) return "RigidBody3D damping must be finite, nonnegative and at most 1000000.";
  if(!bounded(v.gravity_scale)) return "RigidBody3D gravity_scale must be finite and within +/-1000000.";
  return nullptr;
}
const char *validate_collider3d(const Collider3D& v) noexcept {
  if(v.shape>PhysicsShape3D::Convex) return "Collider3D shape must be 0 box, 1 sphere, 2 capsule, 3 cylinder or 4 convex.";
  if(v.category>=32) return "Collider3D category must be a collision category from 0 to 31.";
  if(!xyz(v.offset_x,v.offset_y,v.offset_z)) return "Collider3D offsets must be finite and within +/-1000000 metres.";
  if(!positive(v.size_x)||!positive(v.size_y)||!positive(v.size_z)) return "Collider3D full sizes must be finite, at least 0.0001 and at most 1000000 metres.";
  if(!positive(v.radius)||!nonnegative(v.half_height)) return "Collider3D radius must be positive and half_height nonnegative, finite and at most 1000000.";
  if(v.shape==PhysicsShape3D::Cylinder&&v.half_height<.05f) return "Collider3D cylinder half_height must be at least 0.05 metres (native minimum).";
  if(!std::memchr(v.convex_mesh,0,sizeof(v.convex_mesh))) return "Collider3D convex_mesh must be a terminated asset path.";
  if(v.convex_mesh[0]&&!valid_project_relative_path(v.convex_mesh)) return "Collider3D convex_mesh must use project-relative path syntax without traversal.";
  if(v.shape==PhysicsShape3D::Convex&&!v.convex_mesh[0]) return "Collider3D convex shape requires an authored convex_mesh asset path.";
  return nullptr;
}
const char *validate_velocity3d(const Velocity3D& v) noexcept {
  if(!xyz(v.x,v.y,v.z)||!xyz(v.angular_x,v.angular_y,v.angular_z)) return "Velocity3D must be finite and within +/-1000000 (metres/sec, world radians/sec).";
  return nullptr;
}
const char *validate_joint3d(const Joint3D& v) noexcept {
  if(v.kind>PhysicsJointKind3D::Point) return "Joint3D kind must be 0 (Distance) or 1 (scalar Point).";
  if(!xyz(v.anchor_a_x,v.anchor_a_y,v.anchor_a_z)||!xyz(v.anchor_b_x,v.anchor_b_y,v.anchor_b_z)) return "Joint3D local anchors must be finite and within +/-1000000 metres.";
  if(!nonnegative(v.rest_length)||!nonnegative(v.frequency)||!nonnegative(v.damping)) return "Joint3D length/frequency/damping must be finite, nonnegative and at most 1000000.";
  return nullptr;
}
const char *validate_rope3d(const Rope3D& v) noexcept {
  if(!xyz(v.start_x,v.start_y,v.start_z)||!xyz(v.end_x,v.end_y,v.end_z)) return "Rope3D endpoints must be finite and within +/-1000000 metres.";
  const double dx=double(v.end_x)-v.start_x,dy=double(v.end_y)-v.start_y,dz=double(v.end_z)-v.start_z;
  if(dx*dx+dy*dy+dz*dz<=1e-10) return "Rope3D endpoints must be distinct by more than 0.00001 metres.";
  if(v.segments<1||v.segments>63) return "Rope3D segments must be between 1 and 63.";
  if(v.iterations<1||v.iterations>32) return "Rope3D iterations must be between 1 and 32.";
  if(!unit(v.air_damping)||!unit(v.floor_friction)||!unit(v.collision_friction)) return "Rope3D damping/friction must be finite and in [0,1].";
  if(!bounded(v.floor_height)||!positive(v.radius)) return "Rope3D floor height must be finite and radius positive, within +/-1000000 metres.";
  if(uint32_t(v.lighting)>uint32_t(LightingMode3D::Gouraud)) return "Rope3D lighting must be 0 (Unlit), 1 (Flat) or 2 (Gouraud).";
  if(v.r>255||v.g>255||v.b>255) return "Rope3D tint channels r, g and b must be integers between 0 and 255.";
  return nullptr;
}
const char *validate_buoyancyzone3d(const BuoyancyZone3D& v) noexcept {
  if(!xyz(v.min_x,v.min_y,v.min_z)||!xyz(v.max_x,v.max_y,v.max_z)||v.min_x>=v.max_x||v.min_y>=v.max_y||v.min_z>=v.max_z) return "BuoyancyZone3D requires finite ordered world bounds within +/-1000000 metres.";
  if(!bounded(v.surface)||v.surface<v.min_y||v.surface>v.max_y) return "BuoyancyZone3D surface must be inside its world-Y bounds.";
  if(!nonnegative(v.density)||!nonnegative(v.linear_drag)||!nonnegative(v.angular_drag)) return "BuoyancyZone3D density/drag must be finite, nonnegative and at most 1000000.";
  return nullptr;
}
const char *validate_character_controller3d(const CharacterController3D& v) noexcept {
  if(!positive(v.radius)||!positive(v.height)) return "CharacterController3D radius and height must be finite, positive and at most 1000000 metres.";
  if(double(v.height)<=2*double(v.radius)) return "CharacterController3D height must exceed twice its radius, so the capsule has a straight section.";
  if(!nonnegative(v.step_height)||double(v.step_height)>=double(v.height)) return "CharacterController3D step_height must be nonnegative and shorter than height.";
  if(!bounded(v.max_slope_deg)||v.max_slope_deg<0||v.max_slope_deg>90) return "CharacterController3D max_slope_deg must be between 0 and 90 degrees.";
  if(!bounded(v.gravity)) return "CharacterController3D gravity must be finite and within +/-1000000 metres per second squared.";
  return nullptr;
}
const char *validate_trigger_volume3d(const TriggerVolume3D& v) noexcept {
  if(!positive(v.half_x)||!positive(v.half_y)||!positive(v.half_z)) return "TriggerVolume3D half_x, half_y and half_z must be finite, positive and at most 1000000 metres.";
  if(v.collision_mask==0) return "TriggerVolume3D collision_mask must select at least one collision category.";
  return nullptr;
}
}
