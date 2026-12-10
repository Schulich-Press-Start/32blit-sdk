#include "physics_3d_components.hpp"
#include "scene.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
using namespace sdk;
[[noreturn]] void fail(const char *expression,int line) { std::fprintf(stderr,"physics_3d_components_test.cpp:%d: %s\n",line,expression); std::exit(1); }
#define CHECK(x) do { if(!(x)) fail(#x,__LINE__); } while(false)
bool edit(void *component,const char *name,const char *field,const char *text) {
  const auto *descriptor=find_component(name); CHECK(descriptor);
  const auto *member=find_field(*descriptor,field); CHECK(member);
  return parse_value(member->type,text,static_cast<char*>(component)+member->offset);
}
void reflected_validation_boundaries() {
  RigidBody3D rigid;
  CHECK(edit(&rigid,"RigidBody3D","mass","0")); CHECK(validate_rigidbody3d(rigid));
  CHECK(edit(&rigid,"RigidBody3D","mode","0")); CHECK(!validate_rigidbody3d(rigid));
  CHECK(edit(&rigid,"RigidBody3D","mode","2")); CHECK(!validate_rigidbody3d(rigid));
  CHECK(edit(&rigid,"RigidBody3D","mode","1")); CHECK(validate_rigidbody3d(rigid));
  CHECK(edit(&rigid,"RigidBody3D","mass","0.0001")); CHECK(!validate_rigidbody3d(rigid));
  CHECK(edit(&rigid,"RigidBody3D","restitution","1.01")); CHECK(validate_rigidbody3d(rigid));
  CHECK(edit(&rigid,"RigidBody3D","restitution","1")); CHECK(!validate_rigidbody3d(rigid));
  CHECK(edit(&rigid,"RigidBody3D","gravity_scale","-2")); CHECK(!validate_rigidbody3d(rigid));
  CHECK(!edit(&rigid,"RigidBody3D","mass","nan")); CHECK(!validate_rigidbody3d(rigid));

  Collider3D collider;
  CHECK(edit(&collider,"Collider3D","shape","3")); CHECK(edit(&collider,"Collider3D","half_height","0.049")); CHECK(validate_collider3d(collider));
  CHECK(edit(&collider,"Collider3D","half_height","0.05")); CHECK(!validate_collider3d(collider));
  CHECK(edit(&collider,"Collider3D","shape","2")); CHECK(edit(&collider,"Collider3D","half_height","0")); CHECK(!validate_collider3d(collider));
  CHECK(edit(&collider,"Collider3D","shape","4")); CHECK(validate_collider3d(collider));
  CHECK(edit(&collider,"Collider3D","convex_mesh","meshes/tetra.mesh3d")); CHECK(!validate_collider3d(collider));
  CHECK(!edit(&collider,"Collider3D","convex_mesh","../outside.mesh3d")); CHECK(!validate_collider3d(collider));
  CHECK(edit(&collider,"Collider3D","convex_mesh","")); CHECK(validate_collider3d(collider));

  Velocity3D velocity;
  CHECK(edit(&velocity,"Velocity3D","angular_z","1000001")); CHECK(validate_velocity3d(velocity));
  CHECK(edit(&velocity,"Velocity3D","angular_z","-1000000")); CHECK(!validate_velocity3d(velocity));
  CHECK(!edit(&velocity,"Velocity3D","angular_z","inf")); CHECK(!validate_velocity3d(velocity));

  Joint3D joint;
  CHECK(edit(&joint,"Joint3D","frequency","-1")); CHECK(validate_joint3d(joint));
  CHECK(edit(&joint,"Joint3D","frequency","0")); CHECK(edit(&joint,"Joint3D","kind","1")); CHECK(!validate_joint3d(joint));
  CHECK(edit(&joint,"Joint3D","kind","2")); CHECK(validate_joint3d(joint));

  Rope3D rope;
  CHECK(edit(&rope,"Rope3D","segments","64")); CHECK(validate_rope3d(rope));
  CHECK(edit(&rope,"Rope3D","segments","63")); CHECK(!validate_rope3d(rope));
  CHECK(edit(&rope,"Rope3D","iterations","0")); CHECK(validate_rope3d(rope));
  CHECK(edit(&rope,"Rope3D","iterations","32")); CHECK(!validate_rope3d(rope));
  CHECK(edit(&rope,"Rope3D","radius","0")); CHECK(validate_rope3d(rope));
  CHECK(edit(&rope,"Rope3D","radius","0.0001")); CHECK(!validate_rope3d(rope));

  BuoyancyZone3D zone;
  CHECK(edit(&zone,"BuoyancyZone3D","min_x","1")); CHECK(validate_buoyancyzone3d(zone));
  CHECK(edit(&zone,"BuoyancyZone3D","min_x","-1")); CHECK(!validate_buoyancyzone3d(zone));
  CHECK(edit(&zone,"BuoyancyZone3D","surface","1.01")); CHECK(validate_buoyancyzone3d(zone));
  CHECK(edit(&zone,"BuoyancyZone3D","surface","-1")); CHECK(!validate_buoyancyzone3d(zone));
  CHECK(edit(&zone,"BuoyancyZone3D","linear_drag","-1")); CHECK(validate_buoyancyzone3d(zone));
  CHECK(edit(&zone,"BuoyancyZone3D","linear_drag","0")); CHECK(!validate_buoyancyzone3d(zone));
}
void scene_joint_reference_semantics() {
  SceneDocument document(SceneLimits{8,16,96,1}); SceneError error;
  CHECK(read_scene(document,
    "scene 1 Physics\nentity anchor name=anchor\n RigidBody3D mode=0 mass=0\n"
    "entity bob name=bob\n RigidBody3D mass=2\n Collider3D shape=1 radius=0.25\n Velocity3D y=-2\n"
    "entity joint name=joint\n Joint3D a=@anchor b=@bob rest_length=2\n", "physics.scene",{},error));
  CHECK(!set_scene_field(document,"joint","Joint3D","a","@missing",error));
  CHECK(!document.delete_entity(0,error));
  CHECK(rename_scene_entity(document,"anchor","support",error));
  CHECK(set_scene_field(document,"bob","RigidBody3D","mass","3.25",error));
  CHECK(!set_scene_field(document,"bob","RigidBody3D","mass","nan",error));
  CHECK(set_scene_field(document,"joint","Joint3D","b","@anchor",error));
  CHECK(set_scene_field(document,"joint","Joint3D","b","@bob",error));
  char text[2048]; const int size=write_scene(document,text,sizeof(text)); CHECK(size>0);
  SceneDocument replay(SceneLimits{8,16,96,1}); CHECK(read_scene(replay,{text,size_t(size)},"physics.scene",{},error));
  World world(8);
  ComponentPool<Name> names(world,8); ComponentPool<RigidBody3D> bodies(world,8);
  ComponentPool<Collider3D> colliders(world,8); ComponentPool<Velocity3D> velocities(world,8); ComponentPool<Joint3D> joints(world,8);
  Entity bindings[8]; CHECK(instantiate_scene(world,replay,bindings,8,error));
  auto verify=[&] {
    const auto anchor=world.find("support"),bob=world.find("bob");
    const auto *joint=world.get<Joint3D>(world.find("joint")); CHECK(joint);
    CHECK(world.alive(joint->a)&&world.alive(joint->b));
    CHECK(joint->a.index()==anchor.index()&&joint->a.generation()==anchor.generation());
    CHECK(joint->b.index()==bob.index()&&joint->b.generation()==bob.generation());
    const auto *body=world.get<RigidBody3D>(bob); CHECK(body); CHECK(!validate_rigidbody3d(*body)); CHECK(body->mass==3.25f);
  };
  verify(); const auto old=world.find("support");
  const int snapshot_size=save_world(world,text,sizeof(text)); CHECK(snapshot_size>0);
  CHECK(load_world(world,{text,size_t(snapshot_size)},replay,bindings,8,error));
  CHECK(!world.alive(old)); verify();
}
void invalid_authored_data() {
  RigidBody3D b; b.mode=PhysicsMode3D(3); CHECK(validate_rigidbody3d(b)); b={}; b.mass=0; CHECK(validate_rigidbody3d(b)); b.mode=PhysicsMode3D::Static; CHECK(!validate_rigidbody3d(b));
  b={}; b.friction=1.01f; CHECK(validate_rigidbody3d(b)); b={}; b.angular_damping=-1; CHECK(validate_rigidbody3d(b));
  b={}; b.gravity_scale=std::numeric_limits<float>::infinity(); CHECK(validate_rigidbody3d(b));
  Collider3D c; c.shape=PhysicsShape3D(5); CHECK(validate_collider3d(c)); c={}; c.size_x=0; CHECK(validate_collider3d(c));
  c={}; c.shape=PhysicsShape3D::Cylinder; c.half_height=.01f; CHECK(validate_collider3d(c)); c.half_height=.05f; CHECK(!validate_collider3d(c));
  c={}; c.shape=PhysicsShape3D::Capsule; c.half_height=0; CHECK(!validate_collider3d(c)); c.shape=PhysicsShape3D::Convex; CHECK(validate_collider3d(c));
  std::strcpy(c.convex_mesh,"meshes/tetra.mesh3d"); CHECK(!validate_collider3d(c)); std::strcpy(c.convex_mesh,"../outside.mesh3d"); CHECK(validate_collider3d(c));
  std::memset(c.convex_mesh,'x',sizeof(c.convex_mesh)); CHECK(validate_collider3d(c));
  Velocity3D v; v.angular_z=std::numeric_limits<float>::quiet_NaN(); CHECK(validate_velocity3d(v));
  Joint3D j; j.kind=PhysicsJointKind3D(2); CHECK(validate_joint3d(j)); j={}; j.frequency=-1; CHECK(validate_joint3d(j)); j={}; j.anchor_a_x=std::numeric_limits<float>::infinity(); CHECK(validate_joint3d(j));
  Rope3D r; r.segments=64; CHECK(validate_rope3d(r)); r.segments=0; CHECK(validate_rope3d(r)); r={}; r.iterations=33; CHECK(validate_rope3d(r));
  r={}; r.end_x=r.start_x; r.end_y=r.start_y; r.end_z=r.start_z; CHECK(validate_rope3d(r)); r={}; r.air_damping=1.1f; CHECK(validate_rope3d(r)); r={}; r.radius=0; CHECK(validate_rope3d(r));
  BuoyancyZone3D z; z.min_x=z.max_x; CHECK(validate_buoyancyzone3d(z)); z={}; z.surface=z.max_y+1; CHECK(validate_buoyancyzone3d(z)); z={}; z.linear_drag=-1; CHECK(validate_buoyancyzone3d(z));
}
}
int main() {
  reflected_validation_boundaries(); scene_joint_reference_semantics(); invalid_authored_data();
  std::puts("physics_3d_components_test passed");
}
