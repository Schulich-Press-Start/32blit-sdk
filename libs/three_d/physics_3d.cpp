#include "physics_3d.hpp"
#include "Physics/World.hpp"
#include "Physics/Collision/Hull.hpp"
#include "Physics/Rope/Rope.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <new>

namespace sdk {
BLIT3D_VARIANT_BEGIN
namespace {
using pip3D::Vector3; using pip3D::Quaternion; using pip3D::RigidBody;
std::atomic<uint64_t> next_owner{1};
std::atomic_flag update_lock=ATOMIC_FLAG_INIT;
bool bounded(float v) noexcept { return std::isfinite(v)&&std::fabs(v)<=1000000; }
bool valid(Vec3D v) noexcept { return bounded(v.x)&&bounded(v.y)&&bounded(v.z); }
bool positive(float v) noexcept { return bounded(v)&&v>=.0001f; }
bool nonnegative(float v) noexcept { return bounded(v)&&v>=0; }
bool unit(float v) noexcept { return std::isfinite(v)&&v>=0&&v<=1; }
Vector3 native(Vec3D v) noexcept { return Vector3(v.x,v.y,v.z); }
Vec3D value(const Vector3& v) noexcept { return {v.x,v.y,v.z}; }
bool pose(const PhysicsPose3D& p, Quaternion& q) noexcept {
  if(!valid(p.position)||!std::isfinite(p.rotation_x)||!std::isfinite(p.rotation_y)||!std::isfinite(p.rotation_z)||!std::isfinite(p.rotation_w)) return false;
  const double m=std::max({std::fabs(double(p.rotation_x)),std::fabs(double(p.rotation_y)),std::fabs(double(p.rotation_z)),std::fabs(double(p.rotation_w))});
  if(m==0) return false;
  const double x=double(p.rotation_x)/m,y=double(p.rotation_y)/m,z=double(p.rotation_z)/m,w=double(p.rotation_w)/m;
  const double inv=1/std::sqrt(x*x+y*y+z*z+w*w);
  q=Quaternion(float(x*inv),float(y*inv),float(z*inv),float(w*inv)); return true;
}
bool properties(const PhysicsBodyDesc3D& d) noexcept {
  return unsigned(d.mode)<=unsigned(PhysicsMode3D::Kinematic)&&nonnegative(d.mass)&&
    (d.mode!=PhysicsMode3D::Dynamic||positive(d.mass))&&unit(d.friction)&&unit(d.restitution)&&
    nonnegative(d.linear_damping)&&nonnegative(d.angular_damping)&&bounded(d.gravity_scale);
}
void set_properties_native(RigidBody& b, const PhysicsBodyDesc3D& d) noexcept {
  b.setKinematic(false); b.setStatic(false); b.setMass(d.mass);
  b.setStatic(d.mode==PhysicsMode3D::Static); b.setKinematic(d.mode==PhysicsMode3D::Kinematic);
  b.setFriction(d.friction); b.setRestitution(d.restitution);
  b.linearDamping=d.linear_damping; b.angularDamping=d.angular_damping; b.gravityScale=d.gravity_scale;
  b.setCanSleep(d.can_sleep&&d.mode!=PhysicsMode3D::Kinematic); b.setTrigger(d.trigger); b.wakeUp();
}
bool rope_properties(uint16_t iterations,float air,float floor,float friction,float collision) noexcept {
  return iterations>=1&&iterations<=32&&unit(air)&&bounded(floor)&&unit(friction)&&unit(collision);
}
void configure_rope(pip3D::Rope& r,uint16_t iterations,float air,float floor,float friction,float collision) noexcept {
  r.setIterations(iterations); r.setAirDamping(air); r.setFloorHeight(floor); r.setFloorFriction(friction); r.setCollisionFriction(collision);
}
// Zero permanently retires the slot.
void retire(uint32_t& generation) noexcept { ++generation; }
}
const char *error_text(PhysicsError3D e) noexcept {
  switch(e) {
  case PhysicsError3D::None: return "No physics error.";
  case PhysicsError3D::InvalidConfig: return "Physics config requires 1..48 bodies, 0..24 constraints, 0..64 ropes, finite gravity and fixed step 0.0001..0.1 seconds.";
  case PhysicsError3D::InvalidBody: return "Invalid body shape/material/mass/mode or unsupported/degenerate convex hull (4..32 points).";
  case PhysicsError3D::InvalidPose: return "Pose requires finite bounded position and a nonzero finite XYZW quaternion.";
  case PhysicsError3D::InvalidVelocity: return "Velocity/force/impulse must be finite and bounded; forces and impulses require a dynamic body.";
  case PhysicsError3D::InvalidConstraint: return "Constraint requires two distinct valid bodies, Distance/Point kind, finite anchors and nonnegative length/frequency/damping.";
  case PhysicsError3D::InvalidRope: return "Rope requires distinct finite endpoints, 1..63 segments, 1..32 iterations and damping/friction in [0,1].";
  case PhysicsError3D::InvalidZone: return "Buoyancy requires up to eight ordered finite world bounds, contained surface and nonnegative density/drag.";
  case PhysicsError3D::InvalidHandle: return "Physics handle is stale, foreign, empty or has the wrong slot.";
  case PhysicsError3D::ResourceInUse: return "Body is referenced by a constraint; destroy that constraint first.";
  case PhysicsError3D::CapacityExceeded: return "Configured physics resource capacity is exhausted.";
  case PhysicsError3D::InvalidTimeStep: return "Elapsed time must be finite, nonnegative and fit the bounded 16-step backlog.";
  case PhysicsError3D::UpdateBusy: return "A physics world is already updating; serialize updates across worlds.";
  case PhysicsError3D::InvalidRay: return "Ray requires finite bounded origin, nonzero direction and positive finite maximum distance.";
  case PhysicsError3D::OutOfMemory: return "Physics creation allocation failed.";
  }
  return "Unknown physics error.";
}
struct Physics3D::Impl {
  struct BodySlot {
    RigidBody body{};
    Vector3 offset{0,0,0}, force{0,0,0}, torque{0,0,0};
    Vector3 point_force{0,0,0}, point_moment{0,0,0}, point_origin{0,0,0};
    uint32_t generation=1, category=0, mask=UINT32_MAX; bool live=false, point_forces=false;
    void clear_forces() noexcept {
      force=Vector3(0,0,0); torque=Vector3(0,0,0);
      point_force=Vector3(0,0,0); point_moment=Vector3(0,0,0); point_forces=false;
    }
  };
  struct JointSlot {
    alignas(pip3D::PointConstraint) unsigned char storage[sizeof(pip3D::PointConstraint)];
    pip3D::DistanceConstraint *joint=nullptr; uint32_t generation=1;
    ~JointSlot() { if(joint) joint->~DistanceConstraint(); }
  };
  struct RopeSlot { pip3D::Rope rope{}; uint32_t generation=1; bool live=false; };
  PhysicsConfig3D config; uint64_t owner=0; double accumulator=0;
  BodySlot bodies[48]; JointSlot joints[24]; std::unique_ptr<RopeSlot[]> ropes;
  pip3D::PhysicsWorld world;
  Impl(const PhysicsConfig3D& c,uint64_t id):config(c),owner(id) {}
  Handle3D handle(uint16_t slot,uint32_t generation,uint8_t kind=0) const noexcept { return {owner+kind,generation,slot}; }
  BodySlot *body(PhysicsBody3D h) noexcept {
    if(h.value.owner!=owner||!h.value.generation||h.value.slot>=config.max_bodies) return nullptr;
    auto& s=bodies[h.value.slot]; return s.live&&s.generation==h.value.generation?&s:nullptr;
  }
  const BodySlot *body(PhysicsBody3D h) const noexcept { return const_cast<Impl*>(this)->body(h); }
  JointSlot *joint(PhysicsConstraint3D h) noexcept {
    if(h.value.owner!=owner+1||!h.value.generation||h.value.slot>=config.max_constraints) return nullptr;
    auto& s=joints[h.value.slot]; return s.joint&&s.generation==h.value.generation?&s:nullptr;
  }
  RopeSlot *rope(PhysicsRope3D h) noexcept {
    if(h.value.owner!=owner+2||!h.value.generation||h.value.slot>=config.max_ropes) return nullptr;
    auto& s=ropes[h.value.slot]; return s.live&&s.generation==h.value.generation?&s:nullptr;
  }
  const RopeSlot *rope(PhysicsRope3D h) const noexcept { return const_cast<Impl*>(this)->rope(h); }
  PhysicsBody3D body_handle(const RigidBody *b) const noexcept {
    for(uint16_t i=0;i<config.max_bodies;++i) if(bodies[i].live&&&bodies[i].body==b) return {handle(i,bodies[i].generation)};
    return {};
  }
  // Both bodies must accept each other. Registered bodies always lie in a slot of this world.
  static bool accepts(const void *context,const RigidBody *a,const RigidBody *b) noexcept {
    const auto *slots=static_cast<const Impl*>(context)->bodies;
    const auto slot=[&](const RigidBody *body) -> const BodySlot& {
      return slots[size_t(reinterpret_cast<const char*>(body)-reinterpret_cast<const char*>(slots))/sizeof(BodySlot)];
    };
    const auto &first=slot(a),&second=slot(b);
    return (first.mask>>second.category&1)&&(second.mask>>first.category&1);
  }
  // A world whose masks all accept everything never asks.
  void filter(BodySlot& s,uint32_t category,uint32_t mask) noexcept {
    s.category=category; s.mask=mask;
    if(mask!=UINT32_MAX) world.sdkSetPairFilter(&Impl::accepts,this);
  }
  static void apply_forces(void *context) noexcept {
    auto& self=*static_cast<Impl*>(context);
    for(uint16_t i=0;i<self.config.max_bodies;++i) {
      auto& s=self.bodies[i]; if(!s.live) continue;
      Vector3 force=s.force, torque=s.torque;
      if(s.point_forces) {
        force+=s.point_force;
        torque+=s.point_moment+(s.point_origin-s.body.position).cross(s.point_force);
      }
      if(force.lengthSquared()>0) s.body.applyForce(force);
      if(torque.lengthSquared()>0) s.body.applyTorque(torque);
    }
  }
  bool validate_joint(const PhysicsConstraintDesc3D& d,BodySlot*& a,BodySlot*& b,PhysicsError3D& e) noexcept {
    a=body(d.a); b=body(d.b);
    if(!a||!b) { e=PhysicsError3D::InvalidHandle; return false; }
    if(a==b||unsigned(d.kind)>1||!valid(d.anchor_a)||!valid(d.anchor_b)||!nonnegative(d.rest_length)||!nonnegative(d.frequency)||!nonnegative(d.damping)) { e=PhysicsError3D::InvalidConstraint; return false; }
    return true;
  }
  void construct_joint(JointSlot& s,const PhysicsConstraintDesc3D& d,BodySlot& a,BodySlot& b) noexcept {
    if(s.joint) s.joint->~DistanceConstraint();
    const Vector3 aa=native(d.anchor_a)-a.offset,bb=native(d.anchor_b)-b.offset;
    if(d.kind==PhysicsJointKind3D::Point) s.joint=new(s.storage) pip3D::PointConstraint(&a.body,&b.body,aa,bb);
    else s.joint=new(s.storage) pip3D::DistanceConstraint(&a.body,&b.body,aa,bb,d.rest_length);
    s.joint->frequencyHz=d.frequency; s.joint->dampingRatio=d.damping; s.joint->enabled=d.enabled;
    a.body.wakeUp(); b.body.wakeUp();
  }
};
Physics3D::Physics3D()=default;
Physics3D::~Physics3D()=default;
std::unique_ptr<Physics3D> Physics3D::create(const PhysicsConfig3D& c,PhysicsError3D& e) {
  e=PhysicsError3D::None;
  if(!c.max_bodies||c.max_bodies>48||c.max_constraints>24||c.max_ropes>64||!std::isfinite(c.fixed_step)||c.fixed_step<.0001f||c.fixed_step>.1f||!valid(c.gravity)) { e=PhysicsError3D::InvalidConfig; return {}; }
  uint64_t id=next_owner.load(std::memory_order_relaxed);
  do { if(id>std::numeric_limits<uint64_t>::max()-3) { e=PhysicsError3D::CapacityExceeded; return {}; } }
  while(!next_owner.compare_exchange_weak(id,id+3,std::memory_order_relaxed));
  std::unique_ptr<Physics3D> result(new(std::nothrow) Physics3D);
  if(!result) { e=PhysicsError3D::OutOfMemory; return {}; }
  result->impl_.reset(new(std::nothrow) Impl(c,id));
  if(!result->impl_) { e=PhysicsError3D::OutOfMemory; return {}; }
  if(c.max_ropes) {
    result->impl_->ropes.reset(new(std::nothrow) Impl::RopeSlot[c.max_ropes]);
    if(!result->impl_->ropes) { e=PhysicsError3D::OutOfMemory; return {}; }
  }
  result->impl_->world.setGravity(native(c.gravity)); result->impl_->world.setFixedTimeStep(c.fixed_step);
  result->impl_->world.sdkSetExternalForces(&Impl::apply_forces,result->impl_.get()); return result;
}
PhysicsBody3D Physics3D::create_body(const PhysicsBodyDesc3D& d,PhysicsError3D& e) {
  e=PhysicsError3D::None; Quaternion q;
  if(!pose(d.pose,q)) { e=PhysicsError3D::InvalidPose; return {}; }
  if(!properties(d)||unsigned(d.shape)>4||!valid(d.offset)||!positive(d.size.x)||!positive(d.size.y)||!positive(d.size.z)||!positive(d.radius)||!nonnegative(d.half_height)||(d.shape==PhysicsShape3D::Cylinder&&d.half_height<.05f)||d.category>31) { e=PhysicsError3D::InvalidBody; return {}; }
  if(!valid(d.velocity)||!valid(d.angular_velocity)) { e=PhysicsError3D::InvalidVelocity; return {}; }
  uint16_t slot=0; while(slot<impl_->config.max_bodies&&(impl_->bodies[slot].live||!impl_->bodies[slot].generation)) ++slot;
  if(slot==impl_->config.max_bodies) { e=PhysicsError3D::CapacityExceeded; return {}; }
  // The selected slot is unregistered/inaccessible. Construct there directly;
  // validation failure cannot affect any live body or consume its generation.
  auto& s=impl_->bodies[slot];
  s.body.~RigidBody(); new(&s.body) RigidBody();
  RigidBody& candidate=s.body; Vector3 offset=native(d.offset);
  switch(d.shape) {
  case PhysicsShape3D::Box: candidate.setBox(native(d.size)); break;
  case PhysicsShape3D::Sphere: candidate.setSphere(d.radius); break;
  case PhysicsShape3D::Capsule: candidate.setCapsule(d.radius,d.half_height); break;
  case PhysicsShape3D::Cylinder: candidate.setCylinder(d.radius,d.half_height); break;
  case PhysicsShape3D::Convex: {
    if(!d.convex_points||d.convex_count<4||d.convex_count>32) { e=PhysicsError3D::InvalidBody; return {}; }
    Vector3 vertices[32],mn=native(d.convex_points[0]),mx=mn;
    for(size_t i=0;i<d.convex_count;++i) {
      if(!valid(d.convex_points[i])) { e=PhysicsError3D::InvalidBody; return {}; }
      const Vector3 v=native(d.convex_points[i]);
      mn.x=std::min(mn.x,v.x); mn.y=std::min(mn.y,v.y); mn.z=std::min(mn.z,v.z);
      mx.x=std::max(mx.x,v.x); mx.y=std::max(mx.y,v.y); mx.z=std::max(mx.z,v.z);
    }
    const Vector3 centre=(mn+mx)*.5f; offset+=centre;
    for(size_t i=0;i<d.convex_count;++i) vertices[i]=native(d.convex_points[i])-centre;
    if(!candidate.setConvex(vertices,int(d.convex_count))) { e=PhysicsError3D::InvalidBody; return {}; }
    break;
  }}
  const Vector3 centre=native(d.pose.position)+q.rotate(offset);
  if(!valid(value(centre))||!valid(value(offset))) { e=PhysicsError3D::InvalidPose; return {}; }
  candidate.setOrientation(q); candidate.setPosition(centre); set_properties_native(candidate,d);
  candidate.kinematicTargetPos=centre; candidate.kinematicTargetRot=q;
  if(d.mode==PhysicsMode3D::Dynamic) { candidate.velocity=native(d.velocity); candidate.angularVelocity=native(d.angular_velocity); }
  s.offset=offset; s.clear_forces(); impl_->filter(s,d.category,d.mask);
  if(!impl_->world.addBody(&s.body)) { e=PhysicsError3D::CapacityExceeded; return {}; }
  s.live=true; impl_->world.sdkClearContacts(); return {impl_->handle(slot,s.generation)};
}
bool Physics3D::destroy(PhysicsBody3D h,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->body(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  for(uint16_t i=0;i<impl_->config.max_constraints;++i) { const auto *j=impl_->joints[i].joint; if(j&&(j->a==&s->body||j->b==&s->body)) { e=PhysicsError3D::ResourceInUse; return false; } }
  impl_->world.removeBody(&s->body); impl_->world.sdkClearContacts(); s->live=false; retire(s->generation); return true;
}
bool Physics3D::set_pose(PhysicsBody3D h,const PhysicsPose3D& p,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->body(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  Quaternion q; if(!pose(p,q)) { e=PhysicsError3D::InvalidPose; return false; }
  const Vector3 centre=native(p.position)+q.rotate(s->offset); if(!valid(value(centre))) { e=PhysicsError3D::InvalidPose; return false; }
  s->body.setOrientation(q); s->body.setPosition(centre); s->body.kinematicTargetPos=centre; s->body.kinematicTargetRot=q;
  impl_->world.sdkClearContacts(); return true;
}
bool Physics3D::set_kinematic_target(PhysicsBody3D h,const PhysicsPose3D& p,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->body(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  if(!s->body.isKinematic) { e=PhysicsError3D::InvalidBody; return false; }
  Quaternion q; if(!pose(p,q)) { e=PhysicsError3D::InvalidPose; return false; }
  const Vector3 centre=native(p.position)+q.rotate(s->offset); if(!valid(value(centre))) { e=PhysicsError3D::InvalidPose; return false; }
  s->body.kinematicTargetPos=centre; s->body.kinematicTargetRot=q; return true;
}
bool Physics3D::set_velocity(PhysicsBody3D h,Vec3D linear,Vec3D angular,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->body(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  if(!valid(linear)||!valid(angular)||s->body.isStatic||s->body.isKinematic) { e=PhysicsError3D::InvalidVelocity; return false; }
  s->body.velocity=native(linear); s->body.angularVelocity=native(angular); s->body.wakeUp(); return true;
}
bool Physics3D::set_properties(PhysicsBody3D h,PhysicsMode3D mode,float mass,float friction,float restitution,float linear,float angular,float gravity_scale,bool sleep,bool trigger,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->body(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  PhysicsBodyDesc3D d; d.mode=mode; d.mass=mass; d.friction=friction; d.restitution=restitution; d.linear_damping=linear; d.angular_damping=angular; d.gravity_scale=gravity_scale; d.can_sleep=sleep; d.trigger=trigger;
  if(!properties(d)) { e=PhysicsError3D::InvalidBody; return false; }
  set_properties_native(s->body,d); if(mode!=PhysicsMode3D::Dynamic) s->clear_forces();
  impl_->world.sdkClearContacts(); return true;
}
bool Physics3D::set_filter(PhysicsBody3D h,uint32_t category,uint32_t mask,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->body(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  if(category>31) { e=PhysicsError3D::InvalidBody; return false; }
  impl_->filter(*s,category,mask);
  for(auto &slot:impl_->bodies) if(slot.live) slot.body.wakeUp();
  impl_->world.sdkClearContacts(); return true;
}
bool Physics3D::body_state(PhysicsBody3D h,PhysicsBodyState3D& out,PhysicsError3D& e) const {
  e=PhysicsError3D::None; const auto *s=impl_->body(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  PhysicsBodyState3D result; const auto& b=s->body;
  result.pose.position=value(b.position-b.orientation.rotate(s->offset));
  result.pose.rotation_x=b.orientation.x; result.pose.rotation_y=b.orientation.y; result.pose.rotation_z=b.orientation.z; result.pose.rotation_w=b.orientation.w;
  result.velocity=value(b.velocity); result.angular_velocity=value(b.angularVelocity); result.sleeping=b.isSleeping; out=result; return true;
}
#define SDK_PHYSICS_WRENCH_BEGIN() \
  e=PhysicsError3D::None; auto *s=impl_->body(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; } \
  if(!valid(v)||s->body.isStatic||s->body.isKinematic) { e=PhysicsError3D::InvalidVelocity; return false; }
bool Physics3D::apply_impulse(PhysicsBody3D h,Vec3D v,PhysicsError3D& e) { SDK_PHYSICS_WRENCH_BEGIN(); s->body.applyImpulse(native(v)); return true; }
bool Physics3D::apply_angular_impulse(PhysicsBody3D h,Vec3D v,PhysicsError3D& e) { SDK_PHYSICS_WRENCH_BEGIN(); s->body.applyAngularImpulse(native(v)); return true; }
bool Physics3D::apply_impulse_at(PhysicsBody3D h,Vec3D v,Vec3D point,PhysicsError3D& e) {
  SDK_PHYSICS_WRENCH_BEGIN(); if(!valid(point)) { e=PhysicsError3D::InvalidVelocity; return false; }
  s->body.applyImpulseAt(native(v),native(point)); return true;
}
bool Physics3D::apply_force(PhysicsBody3D h,Vec3D v,PhysicsError3D& e) {
  SDK_PHYSICS_WRENCH_BEGIN(); const Vector3 sum=s->force+native(v);
  if(!valid(value(sum))) { e=PhysicsError3D::InvalidVelocity; return false; } s->force=sum; s->body.wakeUp(); return true;
}
bool Physics3D::apply_torque(PhysicsBody3D h,Vec3D v,PhysicsError3D& e) {
  SDK_PHYSICS_WRENCH_BEGIN(); const Vector3 sum=s->torque+native(v);
  if(!valid(value(sum))) { e=PhysicsError3D::InvalidVelocity; return false; } s->torque=sum; s->body.wakeUp(); return true;
}
bool Physics3D::apply_force_at(PhysicsBody3D h,Vec3D v,Vec3D point,PhysicsError3D& e) {
  SDK_PHYSICS_WRENCH_BEGIN(); if(!valid(point)) { e=PhysicsError3D::InvalidVelocity; return false; }
  // Aggregate a wrench about a fixed queue origin, retaining the exact lever
  // arm to the submitted world points as the COM moves between CCD substeps.
  const Vector3 origin=s->point_forces?s->point_origin:s->body.position;
  const Vector3 force=s->point_force+native(v),moment=s->point_moment+(native(point)-origin).cross(native(v));
  if(!valid(value(force))||!valid(value(moment))) { e=PhysicsError3D::InvalidVelocity; return false; }
  s->point_origin=origin; s->point_force=force; s->point_moment=moment; s->point_forces=true; s->body.wakeUp(); return true;
}
#undef SDK_PHYSICS_WRENCH_BEGIN
PhysicsConstraint3D Physics3D::create_constraint(const PhysicsConstraintDesc3D& d,PhysicsError3D& e) {
  e=PhysicsError3D::None; Impl::BodySlot *a,*b; if(!impl_->validate_joint(d,a,b,e)) return {};
  uint16_t i=0; while(i<impl_->config.max_constraints&&(impl_->joints[i].joint||!impl_->joints[i].generation)) ++i;
  if(i==impl_->config.max_constraints) { e=PhysicsError3D::CapacityExceeded; return {}; }
  auto& s=impl_->joints[i]; impl_->construct_joint(s,d,*a,*b);
  if(!impl_->world.addConstraint(s.joint)) { s.joint->~DistanceConstraint(); s.joint=nullptr; e=PhysicsError3D::CapacityExceeded; return {}; }
  return {impl_->handle(i,s.generation,1)};
}
bool Physics3D::set_constraint(PhysicsConstraint3D h,const PhysicsConstraintDesc3D& d,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->joint(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  Impl::BodySlot *a,*b; if(!impl_->validate_joint(d,a,b,e)) return false;
  // Both native classes have the same DistanceConstraint base address/storage.
  impl_->world.removeConstraint(s->joint); impl_->construct_joint(*s,d,*a,*b); impl_->world.addConstraint(s->joint); return true;
}
bool Physics3D::destroy(PhysicsConstraint3D h,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->joint(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  impl_->world.removeConstraint(s->joint); s->joint->~DistanceConstraint(); s->joint=nullptr; retire(s->generation); return true;
}
PhysicsRope3D Physics3D::create_rope(const PhysicsRopeDesc3D& d,PhysicsError3D& e) {
  e=PhysicsError3D::None;
  const Vector3 delta=native(d.end)-native(d.start);
  if(!valid(d.start)||!valid(d.end)||delta.lengthSquared()<=1e-10f||d.segments<1||d.segments>63||!rope_properties(d.iterations,d.air_damping,d.floor_height,d.floor_friction,d.collision_friction)) { e=PhysicsError3D::InvalidRope; return {}; }
  uint16_t i=0; while(i<impl_->config.max_ropes&&(impl_->ropes[i].live||!impl_->ropes[i].generation)) ++i;
  if(i==impl_->config.max_ropes) { e=PhysicsError3D::CapacityExceeded; return {}; }
  auto& s=impl_->ropes[i]; s.rope.initLinear(native(d.start),native(d.end),d.segments,d.fixed_start,d.fixed_end);
  configure_rope(s.rope,d.iterations,d.air_damping,d.floor_height,d.floor_friction,d.collision_friction); s.rope.setGravity(impl_->world.getGravity()); s.live=true;
  return {impl_->handle(i,s.generation,2)};
}
bool Physics3D::destroy(PhysicsRope3D h,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->rope(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; } s->live=false; retire(s->generation); return true;
}
uint16_t Physics3D::rope_node_count(PhysicsRope3D h) const noexcept { const auto *s=impl_->rope(h); return s?uint16_t(s->rope.getNodeCount()):0; }
bool Physics3D::rope_node(PhysicsRope3D h,uint16_t i,PhysicsRopeNode3D& out,PhysicsError3D& e) const {
  e=PhysicsError3D::None; const auto *s=impl_->rope(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  if(i>=s->rope.getNodeCount()) { e=PhysicsError3D::InvalidRope; return false; }
  const auto& n=s->rope.getNode(i); out={value(n.position),n.fixed}; return true;
}
bool Physics3D::set_rope_node(PhysicsRope3D h,uint16_t i,Vec3D p,bool fixed,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->rope(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  if(i>=s->rope.getNodeCount()||!valid(p)) { e=PhysicsError3D::InvalidRope; return false; }
  auto& n=s->rope.getNode(i); n.position=native(p); n.prevPosition=n.position; n.fixed=fixed; return true;
}
bool Physics3D::set_rope_properties(PhysicsRope3D h,uint16_t iterations,float air,float floor,float friction,float collision,PhysicsError3D& e) {
  e=PhysicsError3D::None; auto *s=impl_->rope(h); if(!s) { e=PhysicsError3D::InvalidHandle; return false; }
  if(!rope_properties(iterations,air,floor,friction,collision)) { e=PhysicsError3D::InvalidRope; return false; }
  configure_rope(s->rope,iterations,air,floor,friction,collision); return true;
}
bool Physics3D::set_buoyancy_zones(const PhysicsBuoyancyZone3D *zones,size_t count,PhysicsError3D& e) {
  e=PhysicsError3D::None; if(count>8||(!zones&&count)) { e=PhysicsError3D::InvalidZone; return false; }
  pip3D::BuoyancyZone converted[8];
  for(size_t i=0;i<count;++i) {
    const auto& z=zones[i];
    if(!valid(z.minimum)||!valid(z.maximum)||z.minimum.x>=z.maximum.x||z.minimum.y>=z.maximum.y||z.minimum.z>=z.maximum.z||!bounded(z.surface)||z.surface<z.minimum.y||z.surface>z.maximum.y||!nonnegative(z.density)||!nonnegative(z.linear_drag)||!nonnegative(z.angular_drag)) { e=PhysicsError3D::InvalidZone; return false; }
    converted[i]=pip3D::BuoyancyZone(pip3D::AABB(native(z.minimum),native(z.maximum)),z.surface,z.density,z.linear_drag,z.angular_drag);
  }
  impl_->world.sdkReplaceZones(converted,int(count)); return true;
}
bool Physics3D::set_gravity(Vec3D g,PhysicsError3D& e) {
  e=PhysicsError3D::None; if(!valid(g)) { e=PhysicsError3D::InvalidConfig; return false; }
  impl_->world.setGravity(native(g));
  for(uint16_t i=0;i<impl_->config.max_bodies;++i) if(impl_->bodies[i].live) impl_->bodies[i].body.wakeUp();
  for(uint16_t i=0;i<impl_->config.max_ropes;++i) if(impl_->ropes[i].live) impl_->ropes[i].rope.setGravity(native(g)); return true;
}
Vec3D Physics3D::gravity() const noexcept { return value(impl_->world.getGravity()); }
float Physics3D::fixed_step() const noexcept { return impl_->config.fixed_step; }
bool Physics3D::update(float elapsed,PhysicsError3D& e) {
  e=PhysicsError3D::None;
  if(!std::isfinite(elapsed)||elapsed<0) { e=PhysicsError3D::InvalidTimeStep; return false; }
  if(update_lock.test_and_set(std::memory_order_acquire)) { e=PhysicsError3D::UpdateBusy; return false; }
  // Named doubles: 32blit's -fsingle-precision-constant turns bare literals into floats.
  constexpr double relative_tolerance=1e-6;
  const double dt=impl_->config.fixed_step,total=impl_->accumulator+double(elapsed),tolerance=dt*relative_tolerance;
  if(total>16*dt+tolerance) { update_lock.clear(std::memory_order_release); e=PhysicsError3D::InvalidTimeStep; return false; }
  const unsigned steps=unsigned(std::floor((total+tolerance)/dt));
  impl_->accumulator=std::max(double(0),total-steps*dt);
  RigidBody *colliders[48]; size_t count=0;
  for(uint16_t i=0;i<impl_->config.max_bodies;++i) if(impl_->bodies[i].live&&!impl_->bodies[i].body.isTrigger) colliders[count++]=&impl_->bodies[i].body;
  for(unsigned step=0;step<steps;++step) {
    impl_->world.sdkStepExact(float(dt));
    for(uint16_t i=0;i<impl_->config.max_bodies;++i) if(impl_->bodies[i].live) impl_->bodies[i].clear_forces();
    for(uint16_t i=0;i<impl_->config.max_ropes;++i) if(impl_->ropes[i].live) {
      auto& rope=impl_->ropes[i].rope; rope.simulate(float(dt)); rope.resolveCollisions(colliders,count);
    }
  }
  update_lock.clear(std::memory_order_release); return true;
}
uint16_t Physics3D::contact_count() const noexcept { return uint16_t(impl_->world.getContactCount()); }
bool Physics3D::contact(uint16_t i,PhysicsContact3D& out) const noexcept {
  const auto *m=impl_->world.getContact(i); if(!m||!m->bodyA||!m->bodyB) return false;
  PhysicsContact3D result; result.a=impl_->body_handle(m->bodyA); result.b=impl_->body_handle(m->bodyB);
  if(!result.a||!result.b) return false;
  result.normal=value(m->normal); result.point_count=uint8_t(m->contactCount); result.real=m->hasRealContact; result.trigger=m->bodyA->isTrigger||m->bodyB->isTrigger;
  for(uint8_t p=0;p<result.point_count;++p) {
    const auto& c=m->contacts[p]; result.points[p]={value(m->bodyA->position+m->bodyA->orientation.rotate(c.localPointA)),value(m->bodyB->position+m->bodyB->orientation.rotate(c.localPointB)),c.penetration,c.accumulatedImpulse};
  }
  out=result; return true;
}
bool Physics3D::raycast(Vec3D origin,Vec3D direction,float max_distance,PhysicsRayHit3D& out,PhysicsError3D& e) const {
  e=PhysicsError3D::None;
  if(!valid(origin)||!valid(direction)||!positive(max_distance)) { e=PhysicsError3D::InvalidRay; return false; }
  const double dx=direction.x,dy=direction.y,dz=direction.z,length=std::sqrt(dx*dx+dy*dy+dz*dz);
  if(length==0) { e=PhysicsError3D::InvalidRay; return false; }
  const Vector3 dir(float(dx/length),float(dy/length),float(dz/length)); pip3D::RaycastHit hit;
  if(!impl_->world.raycast(pip3D::Ray(native(origin),dir),hit,max_distance)) return false;
  out={impl_->body_handle(hit.body),value(hit.point),value(hit.normal),hit.distance}; return true;
}
BLIT3D_VARIANT_END
}
