#include "../camera_rig_3d.hpp"
#include "../collider_query_3d.hpp"

#include <cmath>
#include <vector>

#include "gtest/gtest.h"

namespace sdk {
namespace {
  bool close(float value,float expected,float tolerance=1e-4f) {
    return std::fabs(value-expected)<=tolerance;
  }
  bool close(Vec3D value,Vec3D expected,float tolerance=1e-4f) {
    return close(value.x,expected.x,tolerance)&&close(value.y,expected.y,tolerance)&&
      close(value.z,expected.z,tolerance);
  }
  // A handful of hand-placed colliders, answering the same question Scene3D's does: the nearest touch
  // along a ray, grown by the query radius.
  struct Level {
    std::vector<ColliderVolume3D> volumes;
    bool operator()(Vec3D centre,Vec3D direction,float distance,float radius,ShapeContact3D &contact) const {
      float best=-1;
      ShapeContact3D found;
      for(const auto &volume:volumes) {
        ShapeContact3D hit;
        if(!ray_collider3d(volume,centre,direction,distance,radius,hit)) continue;
        if(best<0||hit.distance<best) {best=hit.distance;found=hit;}
      }
      if(best<0) return false;
      contact=found;
      return true;
    }
  };
  Affine3D placed(float x,float y,float z) {
    Affine3D pose{};
    pose.m[3]=x;pose.m[7]=y;pose.m[11]=z;
    return pose;
  }
  ColliderVolume3D box_at(float x,float y,float z,float sx,float sy,float sz) {
    Collider3D shape;
    shape.size_x=sx;shape.size_y=sy;shape.size_z=sz;
    ColliderVolume3D volume;
    prepare_collider3d(shape,placed(x,y,z),nullptr,0,volume);
    return volume;
  }

  TEST(CameraRig3D, QuaternionIsYawAboutYThenPitchAboutItsOwnX) {
    float x,y,z,w;
    // The unrotated view is the authored camera's: it looks down -Z.
    camera_rig_quaternion3d(0,0,x,y,z,w);
    EXPECT_TRUE(close(x,0)&&close(y,0)&&close(z,0)&&close(w,1));
    // A quarter turn is a half-angle quaternion about Y.
    camera_rig_quaternion3d(90,0,x,y,z,w);
    EXPECT_TRUE(close(x,0)&&close(y,.7071068f)&&close(z,0)&&close(w,.7071068f));
    // Straight up is a quarter turn about X.
    camera_rig_quaternion3d(0,90,x,y,z,w);
    EXPECT_TRUE(close(x,.7071068f)&&close(y,0)&&close(z,0)&&close(w,.7071068f));
    // The built rotation must send -Z where the rig maths says the view points, or the camera would be
    // drawn through one rotation while the wall test used another. Rotating (0,0,-1) by the quaternion
    // is checked against the forward a pose reports for the same angles.
    struct Case { float yaw, pitch; };
    for(const auto test:{Case{0,0},Case{90,0},Case{-45,30},Case{170,-80},Case{20,-8},Case{400,45}}) {
      camera_rig_quaternion3d(test.yaw,test.pitch,x,y,z,w);
      const double norm=std::sqrt(double(x)*x+double(y)*y+double(z)*z+double(w)*w);
      EXPECT_NEAR(norm,1.0,1e-5) << "yaw " << test.yaw << " pitch " << test.pitch;
      // v' = q * v * q^-1, expanded for a unit quaternion.
      const Vec3D vector{0,0,-1};
      const Vec3D cross{y*vector.z-z*vector.y,z*vector.x-x*vector.z,x*vector.y-y*vector.x};
      const Vec3D rotated{vector.x+2*(w*cross.x+y*cross.z-z*cross.y),
                          vector.y+2*(w*cross.y+z*cross.x-x*cross.z),
                          vector.z+2*(w*cross.z+x*cross.y-y*cross.x)};
      CameraRig3D rig;
      rig.mode=CameraRigMode3D::ThirdPersonOrbit;
      // focus == anchor, so the pivot sits exactly -forward from the anchor.
      rig.eye_height=0;
      rig.yaw=test.yaw;
      rig.pitch=test.pitch;
      rig.orbit_distance=1;
      rig.collide_walls=false;
      CameraRigPose3D pose;
      ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},pose));
      EXPECT_TRUE(close(pose.eye,{-rotated.x,-rotated.y,-rotated.z},2e-4f))
        << "yaw " << test.yaw << " pitch " << test.pitch;
    }
  }
  TEST(CameraRig3D, FirstPersonSitsAtTheEyesAndThirdPersonBehindThem) {
    CameraRig3D rig;
    CameraRigPose3D pose;
    // FirstPerson: the eye is the anchor plus eye_height, and there is no pivot distance to test.
    rig.eye_height=1.4f;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{2,0,5},Level{},pose));
    EXPECT_TRUE(close(pose.eye,Vec3D{2,1.4f,5}));
    EXPECT_TRUE(close(pose.focus,Vec3D{2,1.4f,5}));
    EXPECT_EQ(pose.eye_distance,0);
    EXPECT_FALSE(pose.pushed_in);
    // ThirdPersonOrbit at yaw 0 looks down -Z, so the eye sits behind the focus along +Z.
    rig.mode=CameraRigMode3D::ThirdPersonOrbit;
    rig.orbit_distance=3.5f;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{2,0,5},Level{},pose));
    EXPECT_TRUE(close(pose.eye,Vec3D{2,1.4f,8.5f}));
    EXPECT_TRUE(close(pose.eye_distance,3.5f));
    EXPECT_FALSE(pose.pushed_in);
    // Turning the view moves the pivot with it: a quarter turn aims at -X, so the eye sits behind on
    // the +X side.
    rig.yaw=90;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{2,0,5},Level{},pose));
    EXPECT_TRUE(close(pose.eye,Vec3D{2+3.5f,1.4f,5}));
    // Looking up at 45 degrees puts the pivot below and behind the character: the eye stays the same
    // distance from the focus, on the far side of it from where the view points.
    rig.yaw=0;
    rig.pitch=45;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{2,0,5},Level{},pose));
    EXPECT_TRUE(close(pose.eye,Vec3D{2,1.4f-3.5f*0.7071068f,5+3.5f*0.7071068f}));
  }
  TEST(CameraRig3D, PitchIsClampedToTheRigsOwnWindow) {
    CameraRig3D rig;
    rig.mode=CameraRigMode3D::ThirdPersonOrbit;
    rig.orbit_distance=4;
    rig.collide_walls=false;
    rig.min_pitch=-30;
    rig.max_pitch=20;
    rig.eye_height=0;
    CameraRigPose3D over,under,at_limit;
    rig.pitch=85;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},over));
    rig.pitch=-85;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},under));
    rig.pitch=20;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},at_limit));
    EXPECT_TRUE(close(over.eye,at_limit.eye));
    // The clamped eye is 4 units away, 20 degrees up: sin(20) above the focus.
    // The clamped pivot is 4 units from the focus, on the far side of the view: looking up 20 degrees
    // puts it below, and looking down 30 puts it above.
    EXPECT_TRUE(close(over.eye.y,-4*std::sin(20.0*3.14159265358979323846/180.0)));
    EXPECT_TRUE(close(under.eye.y,4*std::sin(30.0*3.14159265358979323846/180.0)));
    // A window that crosses over cannot be aimed at all.
    rig.min_pitch=40;
    rig.max_pitch=-40;
    rig.pitch=0;
    EXPECT_FALSE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},over));
  }
  TEST(CameraRig3D, AWallPullsTheOrbitInAndNeverThroughItself) {
    Level level;
    // A wall whose near face is at z=1.5, so the pivot at z=3.5 is inside it.
    level.volumes.push_back(box_at(0,1.4f,2,1,3,1));
    CameraRig3D rig;
    rig.mode=CameraRigMode3D::ThirdPersonOrbit;
    rig.orbit_distance=3.5f;
    CameraRigPose3D pose;
    // The eye is tested as a sphere grown by its own radius, so the travel the cast reports already
    // leaves the eye that radius off the real surface: the grown face at z=1.3 is met at 1.3, the eye
    // lands at z=1.3, and the gap to the wall's real face at 1.5 is exactly the .2 tested with.
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{0,0,0},level,pose));
    EXPECT_TRUE(pose.pushed_in);
    EXPECT_TRUE(close(pose.eye,Vec3D{0,1.4f,1.3f}));
    EXPECT_TRUE(close(pose.eye_distance,1.3f));
    // With the test off, the same wall is invisible and the pivot keeps its distance - which is what
    // the collide_walls knob is for.
    rig.collide_walls=false;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{0,0,0},level,pose));
    EXPECT_FALSE(pose.pushed_in);
    EXPECT_TRUE(close(pose.eye,Vec3D{0,1.4f,3.5f}));
    // A wall the character is standing inside cannot put the eye at the focus: the pull-in floors at
    // the small minimum instead of reaching zero or going negative. Its grown face at z=-0.36 already
    // contains the focus, so the cast reports no travel at all.
    Level flush;
    flush.volumes.push_back(box_at(0,1.4f,-1.16f,1,3,2));
    rig.collide_walls=true;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{0,0,0},flush,pose));
    EXPECT_TRUE(pose.pushed_in);
    EXPECT_TRUE(close(pose.eye_distance,0.05f));
    EXPECT_TRUE(close(pose.eye.z,0.05f));
    // Nothing in the way, nothing pulled in.
    Level open;
    ASSERT_TRUE(camera_rig_pose3d(rig,Vec3D{0,0,0},open,pose));
    EXPECT_FALSE(pose.pushed_in);
    EXPECT_TRUE(close(pose.eye_distance,3.5f));
  }
  TEST(CameraRig3D, SmoothingIsFrameRateIndependentAndSnapsAtZero) {
    const Vec3D from{0,0,0},to{1,0,0};
    // 0 means no lag: the eye goes where the rig asks, which is what a first-person view needs.
    EXPECT_TRUE(close(camera_rig_smooth3d(from,to,0,0.01f),to));
    EXPECT_TRUE(close(camera_rig_smooth3d(from,to,-4,0.01f),to));
    // 12/s closes 1 - e^-0.12 of the gap in one 10 ms step. The series form the header uses for a small
    // exponent must land inside a hair of the direct one.
    const double exact=1.0-std::exp(-0.12);
    EXPECT_NEAR(camera_rig_smooth3d(from,to,12,0.01f).x,exact,2e-4);
    // Frame-rate independent, exactly: two 10 ms steps land where one 20 ms step does, so a wall
    // pull-in resolves over the same wall-clock time at 30 or 60 FPS. This is the property the
    // exponential form buys over a fixed lerp factor, and the only reason it is in the SDK.
    const auto one=camera_rig_smooth3d(from,to,12,0.02f);
    const auto half=camera_rig_smooth3d(camera_rig_smooth3d(from,to,12,0.01f),to,12,0.01f);
    EXPECT_NEAR(half.x,one.x,1e-5);
    EXPECT_NEAR(one.x,1.0-std::exp(-0.24),2e-4);
    EXPECT_GT(one.x,0);
    EXPECT_LT(one.x,to.x);
    // A rate this high is a snap for any real step, and a non-positive step is not a step.
    EXPECT_NEAR(camera_rig_smooth3d(from,to,1000,0.01f).x,1.0,1e-3);
    EXPECT_TRUE(close(camera_rig_smooth3d(from,to,12,0),to));
    EXPECT_TRUE(close(camera_rig_smooth3d(from,to,12,-1),to));
  }
  TEST(CameraRig3D, UnusableRigValuesAreRefusedBeforeTheViewIsBuilt) {
    CameraRig3D rig;
    rig.mode=CameraRigMode3D::ThirdPersonOrbit;
    CameraRigPose3D pose;
    pose.eye={9,9,9};
    rig.orbit_distance=0;
    EXPECT_FALSE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},pose));
    rig.orbit_distance=-1;
    EXPECT_FALSE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},pose));
    rig.orbit_distance=3.5f;
    EXPECT_FALSE(camera_rig_pose3d(rig,Vec3D{NAN,0,0},Level{},pose));
    EXPECT_FALSE(camera_rig_pose3d(rig,Vec3D{0,INFINITY,0},Level{},pose));
    rig.yaw=NAN;
    EXPECT_FALSE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},pose));
    rig.yaw=0;
    rig.eye_height=NAN;
    EXPECT_FALSE(camera_rig_pose3d(rig,Vec3D{0,0,0},Level{},pose));
    // A refused pose leaves the caller's pose alone, so a bad frame cannot teleport the view.
    EXPECT_TRUE(close(pose.eye,Vec3D{9,9,9}));
    // A FirstPerson rig needs no orbit distance at all.
    CameraRig3D first;
    ASSERT_TRUE(camera_rig_pose3d(first,Vec3D{1,2,3},Level{},pose));
    EXPECT_TRUE(close(pose.eye,Vec3D{1,3.4f,3}));
  }
}
}
