#include "physics_3d_components.hpp"
#include "scene.hpp"
#include <gtest/gtest.h>
#include <cstring>
#include <limits>

namespace {
using namespace sdk;
bool edit(void *component,const char *name,const char *field,const char *text) {
  const auto *descriptor=find_component(name); if(!descriptor) return false;
  const auto *member=find_field(*descriptor,field); if(!member) return false;
  return parse_value(member->type,text,static_cast<char*>(component)+member->offset);
}
}

TEST(Physics3DComponents, ReflectedEditsHitValidationBoundaries) {
  RigidBody3D rigid;
  ASSERT_TRUE(edit(&rigid,"RigidBody3D","mass","0")); ASSERT_TRUE(validate_rigidbody3d(rigid));
  ASSERT_TRUE(edit(&rigid,"RigidBody3D","mode","0")); ASSERT_TRUE(!validate_rigidbody3d(rigid));
  ASSERT_TRUE(edit(&rigid,"RigidBody3D","mode","2")); ASSERT_TRUE(!validate_rigidbody3d(rigid));
  ASSERT_TRUE(edit(&rigid,"RigidBody3D","mode","1")); ASSERT_TRUE(validate_rigidbody3d(rigid));
  ASSERT_TRUE(edit(&rigid,"RigidBody3D","mass","0.0001")); ASSERT_TRUE(!validate_rigidbody3d(rigid));
  ASSERT_TRUE(edit(&rigid,"RigidBody3D","restitution","1.01")); ASSERT_TRUE(validate_rigidbody3d(rigid));
  ASSERT_TRUE(edit(&rigid,"RigidBody3D","restitution","1")); ASSERT_TRUE(!validate_rigidbody3d(rigid));
  ASSERT_TRUE(edit(&rigid,"RigidBody3D","gravity_scale","-2")); ASSERT_TRUE(!validate_rigidbody3d(rigid));
  ASSERT_TRUE(!edit(&rigid,"RigidBody3D","mass","nan")); ASSERT_TRUE(!validate_rigidbody3d(rigid));

  Collider3D collider;
  ASSERT_TRUE(edit(&collider,"Collider3D","shape","3")); ASSERT_TRUE(edit(&collider,"Collider3D","half_height","0.049")); ASSERT_TRUE(validate_collider3d(collider));
  ASSERT_TRUE(edit(&collider,"Collider3D","half_height","0.05")); ASSERT_TRUE(!validate_collider3d(collider));
  ASSERT_TRUE(edit(&collider,"Collider3D","shape","2")); ASSERT_TRUE(edit(&collider,"Collider3D","half_height","0")); ASSERT_TRUE(!validate_collider3d(collider));
  ASSERT_TRUE(edit(&collider,"Collider3D","shape","4")); ASSERT_TRUE(validate_collider3d(collider));
  ASSERT_TRUE(edit(&collider,"Collider3D","convex_mesh","meshes/tetra.mesh3d")); ASSERT_TRUE(!validate_collider3d(collider));
  ASSERT_TRUE(!edit(&collider,"Collider3D","convex_mesh","../outside.mesh3d")); ASSERT_TRUE(!validate_collider3d(collider));
  ASSERT_TRUE(edit(&collider,"Collider3D","convex_mesh","")); ASSERT_TRUE(validate_collider3d(collider));

  Velocity3D velocity;
  ASSERT_TRUE(edit(&velocity,"Velocity3D","angular_z","1000001")); ASSERT_TRUE(validate_velocity3d(velocity));
  ASSERT_TRUE(edit(&velocity,"Velocity3D","angular_z","-1000000")); ASSERT_TRUE(!validate_velocity3d(velocity));
  ASSERT_TRUE(!edit(&velocity,"Velocity3D","angular_z","inf")); ASSERT_TRUE(!validate_velocity3d(velocity));

  Joint3D joint;
  ASSERT_TRUE(edit(&joint,"Joint3D","frequency","-1")); ASSERT_TRUE(validate_joint3d(joint));
  ASSERT_TRUE(edit(&joint,"Joint3D","frequency","0")); ASSERT_TRUE(edit(&joint,"Joint3D","kind","1")); ASSERT_TRUE(!validate_joint3d(joint));
  ASSERT_TRUE(edit(&joint,"Joint3D","kind","2")); ASSERT_TRUE(validate_joint3d(joint));

  Rope3D rope;
  ASSERT_TRUE(edit(&rope,"Rope3D","segments","64")); ASSERT_TRUE(validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","segments","63")); ASSERT_TRUE(!validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","iterations","0")); ASSERT_TRUE(validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","iterations","32")); ASSERT_TRUE(!validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","radius","0")); ASSERT_TRUE(validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","radius","0.0001")); ASSERT_TRUE(!validate_rope3d(rope));
  // The drawn appearance a rope owns: the same shading modes MeshRenderer3D accepts, and an
  // out-of-range mode or tint channel rejected rather than passed through to the renderer.
  ASSERT_TRUE(edit(&rope,"Rope3D","lighting","0")); ASSERT_TRUE(!validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","lighting","2")); ASSERT_TRUE(!validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","lighting","3")); ASSERT_TRUE(validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","lighting","2")); ASSERT_TRUE(!validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","r","0")); ASSERT_TRUE(edit(&rope,"Rope3D","b","255")); ASSERT_TRUE(!validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","g","256")); ASSERT_TRUE(validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","g","115")); ASSERT_TRUE(!validate_rope3d(rope));
  ASSERT_TRUE(edit(&rope,"Rope3D","b","256")); ASSERT_TRUE(validate_rope3d(rope));

  BuoyancyZone3D zone;
  ASSERT_TRUE(edit(&zone,"BuoyancyZone3D","min_x","1")); ASSERT_TRUE(validate_buoyancyzone3d(zone));
  ASSERT_TRUE(edit(&zone,"BuoyancyZone3D","min_x","-1")); ASSERT_TRUE(!validate_buoyancyzone3d(zone));
  ASSERT_TRUE(edit(&zone,"BuoyancyZone3D","surface","1.01")); ASSERT_TRUE(validate_buoyancyzone3d(zone));
  ASSERT_TRUE(edit(&zone,"BuoyancyZone3D","surface","-1")); ASSERT_TRUE(!validate_buoyancyzone3d(zone));
  ASSERT_TRUE(edit(&zone,"BuoyancyZone3D","linear_drag","-1")); ASSERT_TRUE(validate_buoyancyzone3d(zone));
  ASSERT_TRUE(edit(&zone,"BuoyancyZone3D","linear_drag","0")); ASSERT_TRUE(!validate_buoyancyzone3d(zone));
}
TEST(Physics3DComponents, JointReferencesSurviveRenameSaveAndReload) {
  SceneDocument document(SceneLimits{8,16,96,1}); SceneError error;
  ASSERT_TRUE(read_scene(document,
    "scene 1 Physics\nentity anchor name=anchor\n RigidBody3D mode=0 mass=0\n"
    "entity bob name=bob\n RigidBody3D mass=2\n Collider3D shape=1 radius=0.25\n Velocity3D y=-2\n"
    "entity joint name=joint\n Joint3D a=@anchor b=@bob rest_length=2\n", "physics.scene",{},error));
  ASSERT_TRUE(!set_scene_field(document,"joint","Joint3D","a","@missing",error));
  ASSERT_TRUE(!document.delete_entity(0,error));
  ASSERT_TRUE(rename_scene_entity(document,"anchor","support",error));
  ASSERT_TRUE(set_scene_field(document,"bob","RigidBody3D","mass","3.25",error));
  ASSERT_TRUE(!set_scene_field(document,"bob","RigidBody3D","mass","nan",error));
  ASSERT_TRUE(set_scene_field(document,"joint","Joint3D","b","@anchor",error));
  ASSERT_TRUE(set_scene_field(document,"joint","Joint3D","b","@bob",error));
  char text[2048]; const int size=write_scene(document,text,sizeof(text)); ASSERT_TRUE(size>0);
  SceneDocument replay(SceneLimits{8,16,96,1}); ASSERT_TRUE(read_scene(replay,{text,size_t(size)},"physics.scene",{},error));
  World world(8);
  ComponentPool<Name> names(world,8); ComponentPool<RigidBody3D> bodies(world,8);
  ComponentPool<Collider3D> colliders(world,8); ComponentPool<Velocity3D> velocities(world,8); ComponentPool<Joint3D> joints(world,8);
  Entity bindings[8]; ASSERT_TRUE(instantiate_scene(world,replay,bindings,8,error));
  auto verify=[&] {
    const auto anchor=world.find("support"),bob=world.find("bob");
    const auto *joint=world.get<Joint3D>(world.find("joint")); ASSERT_TRUE(joint);
    ASSERT_TRUE(world.alive(joint->a)&&world.alive(joint->b));
    ASSERT_TRUE(joint->a.index()==anchor.index()&&joint->a.generation()==anchor.generation());
    ASSERT_TRUE(joint->b.index()==bob.index()&&joint->b.generation()==bob.generation());
    const auto *body=world.get<RigidBody3D>(bob); ASSERT_TRUE(body); ASSERT_TRUE(!validate_rigidbody3d(*body)); ASSERT_TRUE(body->mass==3.25f);
  };
  verify(); const auto old=world.find("support");
  const int snapshot_size=save_world(world,text,sizeof(text)); ASSERT_TRUE(snapshot_size>0);
  ASSERT_TRUE(load_world(world,{text,size_t(snapshot_size)},replay,bindings,8,error));
  ASSERT_TRUE(!world.alive(old)); verify();
}
TEST(Physics3DComponents, RejectsInvalidAuthoredData) {
  RigidBody3D b; b.mode=PhysicsMode3D(3); ASSERT_TRUE(validate_rigidbody3d(b)); b={}; b.mass=0; ASSERT_TRUE(validate_rigidbody3d(b)); b.mode=PhysicsMode3D::Static; ASSERT_TRUE(!validate_rigidbody3d(b));
  b={}; b.friction=1.01f; ASSERT_TRUE(validate_rigidbody3d(b)); b={}; b.angular_damping=-1; ASSERT_TRUE(validate_rigidbody3d(b));
  b={}; b.gravity_scale=std::numeric_limits<float>::infinity(); ASSERT_TRUE(validate_rigidbody3d(b));
  Collider3D c; c.shape=PhysicsShape3D(5); ASSERT_TRUE(validate_collider3d(c)); c={}; c.size_x=0; ASSERT_TRUE(validate_collider3d(c));
  c={}; c.shape=PhysicsShape3D::Cylinder; c.half_height=.01f; ASSERT_TRUE(validate_collider3d(c)); c.half_height=.05f; ASSERT_TRUE(!validate_collider3d(c));
  c={}; c.shape=PhysicsShape3D::Capsule; c.half_height=0; ASSERT_TRUE(!validate_collider3d(c)); c.shape=PhysicsShape3D::Convex; ASSERT_TRUE(validate_collider3d(c));
  std::strcpy(c.convex_mesh,"meshes/tetra.mesh3d"); ASSERT_TRUE(!validate_collider3d(c)); std::strcpy(c.convex_mesh,"../outside.mesh3d"); ASSERT_TRUE(validate_collider3d(c));
  std::memset(c.convex_mesh,'x',sizeof(c.convex_mesh)); ASSERT_TRUE(validate_collider3d(c));
  Velocity3D v; v.angular_z=std::numeric_limits<float>::quiet_NaN(); ASSERT_TRUE(validate_velocity3d(v));
  Joint3D j; j.kind=PhysicsJointKind3D(2); ASSERT_TRUE(validate_joint3d(j)); j={}; j.frequency=-1; ASSERT_TRUE(validate_joint3d(j)); j={}; j.anchor_a_x=std::numeric_limits<float>::infinity(); ASSERT_TRUE(validate_joint3d(j));
  Rope3D r; r.segments=64; ASSERT_TRUE(validate_rope3d(r)); r.segments=0; ASSERT_TRUE(validate_rope3d(r)); r={}; r.iterations=33; ASSERT_TRUE(validate_rope3d(r));
  r={}; r.end_x=r.start_x; r.end_y=r.start_y; r.end_z=r.start_z; ASSERT_TRUE(validate_rope3d(r)); r={}; r.air_damping=1.1f; ASSERT_TRUE(validate_rope3d(r)); r={}; r.radius=0; ASSERT_TRUE(validate_rope3d(r));
  BuoyancyZone3D z; z.min_x=z.max_x; ASSERT_TRUE(validate_buoyancyzone3d(z)); z={}; z.surface=z.max_y+1; ASSERT_TRUE(validate_buoyancyzone3d(z)); z={}; z.linear_drag=-1; ASSERT_TRUE(validate_buoyancyzone3d(z));
}
