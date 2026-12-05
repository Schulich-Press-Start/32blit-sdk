#include "physics_3d.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <new>

namespace {
size_t allocations=0;
void *allocate(size_t n) { ++allocations; void *p=std::malloc(n?n:1); if(!p) std::abort(); return p; }
void *allocate_aligned(size_t n,size_t alignment) {
  ++allocations; void *base=std::malloc((n?n:1)+alignment+sizeof(void*)); if(!base) std::abort();
  const uintptr_t address=(reinterpret_cast<uintptr_t>(base)+sizeof(void*)+alignment-1)&~(uintptr_t(alignment)-1);
  void *p=reinterpret_cast<void*>(address); static_cast<void**>(p)[-1]=base; return p;
}
void free_aligned(void *p) { if(p) std::free(static_cast<void**>(p)[-1]); }
}
void *operator new(size_t n) { return allocate(n); }
void *operator new[](size_t n) { return allocate(n); }
void *operator new(size_t n,const std::nothrow_t&) noexcept { return allocate(n); }
void *operator new[](size_t n,const std::nothrow_t&) noexcept { return allocate(n); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p,size_t) noexcept { std::free(p); }
void operator delete[](void *p,size_t) noexcept { std::free(p); }
void operator delete(void *p,const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void *p,const std::nothrow_t&) noexcept { std::free(p); }
void *operator new(size_t n,std::align_val_t a) { return allocate_aligned(n,size_t(a)); }
void *operator new[](size_t n,std::align_val_t a) { return allocate_aligned(n,size_t(a)); }
void *operator new(size_t n,std::align_val_t a,const std::nothrow_t&) noexcept { return allocate_aligned(n,size_t(a)); }
void *operator new[](size_t n,std::align_val_t a,const std::nothrow_t&) noexcept { return allocate_aligned(n,size_t(a)); }
void operator delete(void *p,std::align_val_t) noexcept { free_aligned(p); }
void operator delete[](void *p,std::align_val_t) noexcept { free_aligned(p); }
void operator delete(void *p,size_t,std::align_val_t) noexcept { free_aligned(p); }
void operator delete[](void *p,size_t,std::align_val_t) noexcept { free_aligned(p); }
void operator delete(void *p,std::align_val_t,const std::nothrow_t&) noexcept { free_aligned(p); }
void operator delete[](void *p,std::align_val_t,const std::nothrow_t&) noexcept { free_aligned(p); }

namespace {
using namespace sdk;
[[noreturn]] void fail(const char *expression,int line) { std::fprintf(stderr,"physics_3d_test.cpp:%d: %s\n",line,expression); std::exit(1); }
#define CHECK(x) do { if(!(x)) fail(#x,__LINE__); } while(false)
#define OK(x) do { CHECK(x); CHECK(error==PhysicsError3D::None); } while(false)
bool near(float a,float b,float epsilon=.003f) { return std::fabs(a-b)<=epsilon; }
std::unique_ptr<Physics3D> world(PhysicsConfig3D config={}) {
  PhysicsError3D error; auto result=Physics3D::create(config,error); CHECK(result); CHECK(error==PhysicsError3D::None); return result;
}
PhysicsBodyState3D state(Physics3D& w,PhysicsBody3D b) { PhysicsError3D error; PhysicsBodyState3D s; OK(w.body_state(b,s,error)); return s; }
void steps(Physics3D& w,unsigned n) { PhysicsError3D error; for(unsigned i=0;i<n;++i) OK(w.update(w.fixed_step(),error)); }
PhysicsBodyDesc3D body(Vec3D position={}) { PhysicsBodyDesc3D d; d.pose.position=position; d.linear_damping=0; d.angular_damping=0; d.can_sleep=false; return d; }
void restitution_impulse_and_relaxation() {
  struct Impact { float floor_restitution, body_restitution, incoming, outgoing; };
  const Impact impacts[]={{.7f,.7f,-2,1.4f},{.81f,.25f,-2,.9f},
    {0,.7f,-2,0},{.7f,0,-2,0},{.7f,.7f,-.1f,0},
    {.7f,.7f,2,2},{.7f,.7f,.1f,.1f}};
  for(unsigned order=0;order<2;++order) for(const auto& impact:impacts) {
    PhysicsError3D error; PhysicsConfig3D c; c.gravity={}; auto w=world(c);
    auto floor=body({0,-.5f,0}); floor.mode=PhysicsMode3D::Static; floor.size={4,1,4}; floor.restitution=impact.floor_restitution;
    // A central sphere contact has no angular impulse. Small real penetration
    // exercises native contact solving, without injecting correction velocity.
    auto sphere=body({0,.49f,0}); sphere.shape=PhysicsShape3D::Sphere; sphere.mass=2;
    sphere.restitution=impact.body_restitution; sphere.velocity={0,impact.incoming,0};
    PhysicsBody3D f,b;
    if(order==0) { f=w->create_body(floor,error); b=w->create_body(sphere,error); }
    else { b=w->create_body(sphere,error); f=w->create_body(floor,error); }
    CHECK(f&&b); steps(*w,1);
    // Mixed restitution is sqrt(e_floor * e_body); below the native threshold
    // inward motion stops, while an already separating body is not rebounded.
    const auto s=state(*w,b); CHECK(near(s.velocity.y,impact.outgoing,.02f));
    CHECK(near(s.velocity.x,0)&&near(s.velocity.z,0));
    CHECK(near(s.angular_velocity.x,0)&&near(s.angular_velocity.y,0)&&near(s.angular_velocity.z,0));
    CHECK(w->contact_count()==1); PhysicsContact3D contact; CHECK(w->contact(0,contact));
    CHECK(contact.real&&!contact.trigger&&contact.point_count==1);
    CHECK(near(contact.points[0].normal_impulse,2*(impact.outgoing-impact.incoming),.03f));
    steps(*w,4); CHECK(near(state(*w,b).velocity.y,impact.outgoing,.02f));
    CHECK(near(state(*w,f).pose.position.y,-.5f)&&near(state(*w,f).velocity.y,0));
  }
}
void fall_bounce_rest_all_shapes() {
  PhysicsError3D error; auto w=world();
  auto floor=body({0,-.5f,0}); floor.mode=PhysicsMode3D::Static; floor.size={30,1,30}; floor.restitution=.7f;
  const auto f=w->create_body(floor,error); CHECK(f);
  const Vec3D convex[]={{-.5f,-.5f,-.5f},{.5f,-.5f,-.5f},{0,-.5f,.5f},{0,.5f,0}};
  PhysicsBody3D bodies[5];
  for(unsigned i=0;i<5;++i) { auto d=body({float(i*3)-6,3,0}); d.shape=PhysicsShape3D(i); d.restitution=.7f; d.convex_points=convex; d.convex_count=4; bodies[i]=w->create_body(d,error); CHECK(bodies[i]); }
  bool fell[5]={},bounced[5]={};
  for(unsigned t=0;t<250;++t) {
    OK(w->update(.01f,error));
    for(unsigned i=0;i<5;++i) { const auto s=state(*w,bodies[i]); fell[i]|=s.pose.position.y<2; bounced[i]|=s.velocity.y>.4f&&s.pose.position.y<2; CHECK(s.pose.position.y>-.2f); }
  }
  for(unsigned i=0;i<5;++i) {
    if(!bounced[i]) std::fprintf(stderr,"shape %u failed to rebound from the floor\n",i);
    CHECK(fell[i]); CHECK(bounced[i]); OK(w->set_properties(bodies[i],PhysicsMode3D::Dynamic,1,.8f,0,.05f,.1f,1,true,false,error));
  }
  steps(*w,400);
  for(unsigned i=0;i<5;++i) {
    const auto s=state(*w,bodies[i]);
    if(!(s.pose.position.y>.1f&&s.pose.position.y<1.3f&&std::fabs(s.velocity.y)<.2f))
      std::fprintf(stderr,"shape %u rest position=(%g,%g,%g) velocity=(%g,%g,%g)\n",i,s.pose.position.x,s.pose.position.y,s.pose.position.z,s.velocity.x,s.velocity.y,s.velocity.z);
    CHECK(s.pose.position.y>.1f&&s.pose.position.y<1.3f); CHECK(std::fabs(s.velocity.y)<.2f);
  }
  CHECK(near(state(*w,f).pose.position.y,-.5f));
}
void force_impulse_substeps_and_clock() {
  PhysicsError3D error; PhysicsConfig3D c; c.gravity={}; auto w=world(c);
  auto d=body(); d.mass=2; const auto b=w->create_body(d,error); CHECK(b);
  OK(w->apply_force(b,{100,0,0},error)); OK(w->update(.005f,error)); CHECK(near(state(*w,b).velocity.x,0));
  CHECK(!w->update(.17f,error)); CHECK(error==PhysicsError3D::InvalidTimeStep); CHECK(near(state(*w,b).velocity.x,0));
  OK(w->update(.005f,error)); CHECK(near(state(*w,b).velocity.x,.5f));
  OK(w->update(.01f,error)); CHECK(near(state(*w,b).velocity.x,.5f));
  OK(w->apply_impulse(b,{2,0,0},error)); CHECK(near(state(*w,b).velocity.x,1.5f));
  OK(w->apply_angular_impulse(b,{0,0,.1f},error)); CHECK(state(*w,b).angular_velocity.z>.1f);
  OK(w->apply_impulse_at(b,{0,.1f,0},{1,0,0},error)); CHECK(state(*w,b).angular_velocity.z>.5f);
  OK(w->set_velocity(b,{},{},error)); OK(w->apply_torque(b,{0,0,2},error)); OK(w->update(.01f,error)); CHECK(state(*w,b).angular_velocity.z>.05f);
  OK(w->set_velocity(b,{},{},error)); OK(w->apply_force_at(b,{0,2,0},{1,0,0},error)); OK(w->update(.01f,error)); CHECK(state(*w,b).velocity.y>.005f); CHECK(state(*w,b).angular_velocity.z>.05f);
  // Tiny collider at high speed forces several native CCD subdivisions. A
  // pre-update forwarding implementation loses the force; applying in just one
  // subdivision under-integrates it. Both defects must fail this test.
  auto tiny=body({0,10,0}); tiny.shape=PhysicsShape3D::Sphere; tiny.radius=.01f; tiny.mass=2; tiny.velocity={10,0,0};
  const auto fast=w->create_body(tiny,error); CHECK(fast); OK(w->apply_force(fast,{100,0,0},error)); OK(w->update(.01f,error)); CHECK(near(state(*w,fast).velocity.x,10.5f,.02f));
  const auto before=state(*w,fast); OK(w->update(0,error)); CHECK(near(state(*w,fast).pose.position.x,before.pose.position.x));
  CHECK(!w->update(-1,error)); CHECK(!w->update(std::numeric_limits<float>::quiet_NaN(),error));
  OK(w->update(.16f,error));
  PhysicsConfig3D invalid; invalid.max_bodies=49; CHECK(!Physics3D::create(invalid,error)); invalid={}; invalid.fixed_step=0; CHECK(!Physics3D::create(invalid,error));
  invalid={}; invalid.fixed_step=.1001f; CHECK(!Physics3D::create(invalid,error));
  invalid={}; invalid.max_constraints=25; CHECK(!Physics3D::create(invalid,error)); invalid={}; invalid.max_ropes=65; CHECK(!Physics3D::create(invalid,error));
  PhysicsConfig3D boundary; boundary.max_constraints=0; boundary.max_ropes=0; boundary.fixed_step=.0001f; CHECK(Physics3D::create(boundary,error)); boundary.fixed_step=.1f; CHECK(Physics3D::create(boundary,error));
}
void modes_triggers_and_capacity() {
  PhysicsError3D error; PhysicsConfig3D c; c.gravity={}; auto w=world(c);
  auto sensor=body(); sensor.mode=PhysicsMode3D::Static; sensor.trigger=true; sensor.size={4,4,4}; auto s=w->create_body(sensor,error); CHECK(s);
  auto moving=body(); moving.velocity={1,0,0}; auto b=w->create_body(moving,error); CHECK(b);
  OK(w->update(.01f,error)); CHECK(near(state(*w,b).velocity.x,1)); CHECK(near(state(*w,b).pose.position.x,.01f));
  CHECK(w->contact_count()>0); PhysicsContact3D contact; CHECK(w->contact(0,contact)); CHECK(contact.trigger&&contact.real);
  CHECK(!w->apply_force(s,{1,0,0},error));
  // Dynamic deep-overlap trigger pairs must not halve velocity or separate.
  auto dynamic_sensor=body(); dynamic_sensor.trigger=true; auto ds=w->create_body(dynamic_sensor,error); CHECK(ds);
  OK(w->update(.01f,error)); CHECK(near(state(*w,b).velocity.x,1)); CHECK(near(state(*w,ds).pose.position.x,0));
  // A low-speed sensor-floor overlap must neither zero the inward velocity nor
  // count as sleep support. This specifically covers the native resting path.
  auto sensor_floor=body({20,-.5f,0}); sensor_floor.mode=PhysicsMode3D::Static; sensor_floor.trigger=true; sensor_floor.size={4,1,4}; CHECK(w->create_body(sensor_floor,error));
  auto slow=body({20,.49f,0}); slow.shape=PhysicsShape3D::Sphere; slow.velocity={0,-.1f,0}; slow.can_sleep=true; auto slow_body=w->create_body(slow,error); CHECK(slow_body);
  steps(*w,40); CHECK(near(state(*w,slow_body).velocity.y,-.1f)); CHECK(!state(*w,slow_body).sleeping); CHECK(state(*w,slow_body).pose.position.y<.46f);
  auto k=body({10,0,0}); k.mode=PhysicsMode3D::Kinematic; auto kh=w->create_body(k,error); CHECK(kh);
  auto pushed_desc=body({11,0,0}); pushed_desc.shape=PhysicsShape3D::Sphere; auto pushed=w->create_body(pushed_desc,error); CHECK(pushed);
  PhysicsPose3D target; target.position={10.05f,0,0}; OK(w->set_kinematic_target(kh,target,error)); OK(w->update(.01f,error)); CHECK(near(state(*w,kh).pose.position.x,10.05f)); CHECK(near(state(*w,kh).velocity.x,5,.03f));
  CHECK(state(*w,pushed).pose.position.x>11.001f); CHECK(state(*w,pushed).velocity.x>.1f);
  target.position={10.05f,.01f,0}; auto kt=body(target.position); kt.mode=PhysicsMode3D::Kinematic; kt.trigger=true; auto kth=w->create_body(kt,error); CHECK(kth);
  OK(w->update(.01f,error)); bool kinematic_contact=false; for(uint16_t i=0;i<w->contact_count();++i) { CHECK(w->contact(i,contact)); kinematic_contact|=contact.trigger&&((contact.a.value.slot==kh.value.slot&&contact.b.value.slot==kth.value.slot)||(contact.b.value.slot==kh.value.slot&&contact.a.value.slot==kth.value.slot)); } CHECK(kinematic_contact);
  auto dense=world(c); PhysicsBody3D dense_bodies[48]; auto d=body(); d.shape=PhysicsShape3D::Sphere; d.trigger=true;
  for(auto& h:dense_bodies) { h=dense->create_body(d,error); CHECK(h); }
  CHECK(!dense->create_body(d,error)); CHECK(error==PhysicsError3D::CapacityExceeded);
  OK(dense->update(.01f,error)); CHECK(dense->contact_count()==48*47/2);
  for(uint16_t i=0;i<dense->contact_count();++i) { CHECK(dense->contact(i,contact)); CHECK(contact.trigger&&contact.real); }
  OK(dense->destroy(dense_bodies[0],error)); CHECK(dense->contact_count()==0);
  PhysicsBodyState3D moving_state;
  CHECK(!dense->body_state(dense_bodies[0],moving_state,error));
}
void handles_offsets_and_queries() {
  PhysicsError3D error; PhysicsConfig3D c; c.max_bodies=1; c.gravity={}; auto a=world(c),b=world(c);
  auto d=body({2,3,4}); d.offset={1,0,0}; auto h=a->create_body(d,error); CHECK(h); CHECK(near(state(*a,h).pose.position.x,2));
  PhysicsBodyState3D output; output.pose.position.x=123; CHECK(!b->body_state(h,output,error)); CHECK(error==PhysicsError3D::InvalidHandle); CHECK(output.pose.position.x==123);
  PhysicsRayHit3D hit; OK(a->raycast({3,3,0},{0,0,10},10,hit,error)); CHECK(hit.body.value.owner==h.value.owner); CHECK(near(hit.distance,3.5f,.02f));
  hit.distance=123; CHECK(!a->raycast({30,30,0},{0,0,1},10,hit,error)); CHECK(error==PhysicsError3D::None&&hit.distance==123);
  CHECK(!a->raycast({},{},10,hit,error)); CHECK(error==PhysicsError3D::InvalidRay);
  PhysicsPose3D invalid; invalid.rotation_w=0; CHECK(!a->set_pose(h,invalid,error)); CHECK(near(state(*a,h).pose.position.x,2));
  PhysicsPose3D rotated; rotated.position={2,3,4}; rotated.rotation_z=.70710678f; rotated.rotation_w=.70710678f;
  OK(a->set_pose(h,rotated,error)); OK(a->raycast({2,4,0},{0,0,1},10,hit,error)); CHECK(near(hit.distance,3.5f,.02f));
  CHECK(near(state(*a,h).pose.position.x,2)&&near(state(*a,h).pose.position.y,3));
  OK(a->set_velocity(h,{},{0,0,1},error)); OK(a->update(.01f,error));
  CHECK(state(*a,h).pose.position.x>2.005f); CHECK(near(state(*a,h).velocity.x,0));
  OK(a->raycast({2,4,0},{0,0,1},10,hit,error)); CHECK(near(hit.distance,3.5f,.02f));
  OK(a->destroy(h,error)); auto newer=a->create_body(d,error); CHECK(newer); CHECK(newer.value.generation!=h.value.generation); CHECK(!a->destroy(h,error));
  OK(a->destroy(newer,error));
  Vec3D points[]={{0,0,0},{1,0,0},{0,1,0},{0,0,1}}; d.shape=PhysicsShape3D::Convex; d.offset={}; d.convex_points=points; d.convex_count=4;
  h=a->create_body(d,error); CHECK(h);
  points[0]={100,100,100}; points[1]={101,100,100}; points[2]={100,101,100}; points[3]={100,100,101};
  OK(a->raycast({2.5f,3.5f,0},{0,0,1},10,hit,error)); CHECK(near(hit.distance,4,.02f));
  CHECK(hit.body.value.owner==h.value.owner&&hit.body.value.slot==h.value.slot);
  OK(a->destroy(h,error)); Vec3D flat[]={{0,0,0},{1,0,0},{0,1,0},{1,1,0}}; d.convex_points=flat; CHECK(!a->create_body(d,error)); CHECK(error==PhysicsError3D::InvalidBody);
}
void constraints_ropes_and_no_allocations() {
  PhysicsError3D error; PhysicsConfig3D c; c.max_constraints=2; c.max_ropes=2; auto w=world(c);
  auto anchor=body({0,3,0}); anchor.mode=PhysicsMode3D::Static; anchor.trigger=true; auto a=w->create_body(anchor,error); CHECK(a);
  auto bob=body({0,1,0}); bob.trigger=true; auto b=w->create_body(bob,error); CHECK(b);
  PhysicsConstraintDesc3D jd; jd.a=a; jd.b=b; jd.rest_length=2; auto joint=w->create_constraint(jd,error); CHECK(joint);
  CHECK(!w->destroy(a,error)); CHECK(error==PhysicsError3D::ResourceInUse);
  steps(*w,150); CHECK(near(state(*w,b).pose.position.y,1,.08f));
  jd.kind=PhysicsJointKind3D::Point; jd.anchor_a={0,-1,0}; OK(w->set_constraint(joint,jd,error)); steps(*w,150); CHECK(near(state(*w,b).pose.position.y,2,.08f));
  jd.enabled=false; OK(w->set_constraint(joint,jd,error)); const float old=state(*w,b).pose.position.y; steps(*w,20); CHECK(state(*w,b).pose.position.y<old-.1f);
  jd.enabled=true; auto second=w->create_constraint(jd,error); CHECK(second); CHECK(!w->create_constraint(jd,error)); CHECK(error==PhysicsError3D::CapacityExceeded);
  PhysicsBodyState3D moving_state;
  CHECK(!w->body_state(PhysicsBody3D{joint.value},moving_state,error)); CHECK(error==PhysicsError3D::InvalidHandle);
  OK(w->destroy(second,error)); OK(w->destroy(joint,error)); CHECK(!w->destroy(joint,error));
  PhysicsRopeDesc3D rd; rd.start={-2,3,0}; rd.end={2,3,0}; rd.segments=63; rd.floor_height=0; auto rope=w->create_rope(rd,error); CHECK(rope); CHECK(w->rope_node_count(rope)==64);
  steps(*w,100); PhysicsRopeNode3D node; OK(w->rope_node(rope,31,node,error)); CHECK(node.position.y<2.98f); OK(w->rope_node(rope,0,node,error)); CHECK(node.fixed&&near(node.position.x,-2));
  // Two neighbouring free nodes start inside a box. Constraint relaxation
  // cannot move them outside; only actual native collision projection can.
  auto obstacle=body({0,1,0}); obstacle.mode=PhysicsMode3D::Static; auto box=w->create_body(obstacle,error); CHECK(box);
  PhysicsRopeDesc3D inside; inside.start={-.1f,1,0}; inside.end={.1f,1,0}; inside.segments=1; inside.fixed_start=false; inside.fixed_end=false;
  auto projected=w->create_rope(inside,error); CHECK(projected);
  OK(w->update(.01f,error)); OK(w->rope_node(projected,0,node,error)); CHECK(std::fabs(node.position.x)>=.49f||std::fabs(node.position.y-1)>=.49f||std::fabs(node.position.z)>=.49f);
  CHECK(near(state(*w,box).pose.position.y,1)); OK(w->destroy(projected,error));
  auto free_rope=rd; free_rope.start={10,2,0}; free_rope.end={12,2,0}; free_rope.fixed_start=false; free_rope.fixed_end=false; auto falling=w->create_rope(free_rope,error); CHECK(falling); CHECK(!w->create_rope(rd,error));
  steps(*w,200); OK(w->rope_node(falling,20,node,error)); CHECK(node.position.y>=0&&node.position.y<.1f);
  OK(w->destroy(falling,error));
  PhysicsPose3D reset; reset.position={0,1,0}; OK(w->set_pose(b,reset,error)); OK(w->set_velocity(b,{},{},error));
  jd.kind=PhysicsJointKind3D::Distance; jd.anchor_a={}; jd.rest_length=2; joint=w->create_constraint(jd,error); CHECK(joint);
  const size_t before=allocations;
  for(unsigned i=0;i<100;++i) {
    const auto transient=w->create_body(body({30,10,0}),error); CHECK(transient); OK(w->destroy(transient,error));
    const auto transient_rope=w->create_rope(free_rope,error); CHECK(transient_rope); OK(w->destroy(transient_rope,error));
    const auto transient_joint=w->create_constraint(jd,error); CHECK(transient_joint); OK(w->destroy(transient_joint,error));
    OK(w->set_constraint(joint,jd,error));
    OK(w->set_rope_properties(rope,8,.99f,0,.8f,.3f,error));
    OK(w->set_buoyancy_zones(nullptr,0,error));
    OK(w->set_velocity(b,{.1f,0,0},{},error)); OK(w->apply_force(b,{.1f,0,0},error)); OK(w->update(.01f,error));
    (void)state(*w,b); OK(w->rope_node(rope,1,node,error)); PhysicsContact3D contact; for(uint16_t j=0;j<w->contact_count();++j) CHECK(w->contact(j,contact));
    PhysicsRayHit3D hit; (void)w->raycast({0,5,0},{0,-1,0},10,hit,error);
  }
  CHECK(allocations==before); OK(w->destroy(rope,error)); CHECK(!w->rope_node(rope,0,node,error));
  OK(w->destroy(joint,error));
}
void replaceable_buoyancy_and_drag_timestep() {
  PhysicsError3D error; PhysicsConfig3D c; c.gravity={}; c.fixed_step=.02f; auto w=world(c); auto d=body(); d.velocity={1,0,0}; auto b=w->create_body(d,error); CHECK(b);
  PhysicsBuoyancyZone3D z; z.minimum={-10,-10,-10}; z.maximum={10,10,10}; z.surface=5; z.density=0; z.linear_drag=2; z.angular_drag=0;
  OK(w->set_buoyancy_zones(&z,1,error)); OK(w->update(.02f,error)); CHECK(near(state(*w,b).velocity.x,.96f,.002f));
  OK(w->set_buoyancy_zones(&z,1,error)); OK(w->update(.02f,error)); CHECK(near(state(*w,b).velocity.x,.9216f,.003f));
  OK(w->set_buoyancy_zones(nullptr,0,error)); OK(w->update(.02f,error)); CHECK(near(state(*w,b).velocity.x,.9216f,.003f));
  z.minimum.x=z.maximum.x; CHECK(!w->set_buoyancy_zones(&z,1,error)); CHECK(error==PhysicsError3D::InvalidZone);
  z.minimum.x=-10; z.density=2; z.linear_drag=0; OK(w->set_gravity({0,-9.81f,0},error)); OK(w->set_buoyancy_zones(&z,1,error)); OK(w->set_velocity(b,{},{},error)); OK(w->update(.02f,error)); CHECK(state(*w,b).velocity.y>.15f);
}
}
int main() {
  restitution_impulse_and_relaxation(); fall_bounce_rest_all_shapes(); force_impulse_substeps_and_clock(); modes_triggers_and_capacity(); handles_offsets_and_queries(); constraints_ropes_and_no_allocations(); replaceable_buoyancy_and_drag_timestep();
  std::puts("physics_3d_test passed");
}
