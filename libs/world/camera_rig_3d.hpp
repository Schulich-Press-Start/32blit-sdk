/// @file camera_rig_3d.hpp
/// @brief The maths a CameraRig3D answers with: where the eye goes, how it is aimed, and how far a
/// wall pulls it in.
///
/// A first-person or third-person camera is the same four questions every time: what do "yaw and
/// pitch" mean as a rotation, where does the eye sit relative to the character, how does the eye ease
/// towards that place, and what happens when the level is in the way. Left in game code each slice
/// re-derives the quaternion and re-invents the wall test, usually inconsistently, so they live here.
///
/// The convention is the scene's: a camera looks along -Z of its own Transform3D, which is what
/// to_camera3d_value() already assumes, so a rig asked for yaw 0 and pitch 0 leaves the view pointing
/// down -Z exactly as an authored camera does. Yaw turns about the world +Y axis; pitch turns about the
/// camera's own X axis and is clamped to the rig's own limits before it becomes a rotation, which is
/// what stops a third-person view from rolling through the floor.
///
/// Nothing here touches the scene or the world: the wall test arrives as a callable, the same shape
/// move_capsule3d() takes, so Scene3D supplies its colliders and a unit test supplies hand-placed
/// boxes. No allocation, and no virtual call.
#pragma once

#include "collider_query_3d.hpp"
#include "three_d_components.hpp"

#include "../three_d/vec3d_math.hpp"

#include <cmath>

namespace sdk {
  /// @brief Where a CameraRig3D wants the eye and how it is aimed, for one step.
  struct CameraRigPose3D {
    /// @brief Eye position the rig asks for, after any wall pull-in.
    Vec3D eye{};
    /// @brief The point the eye looks at: the followed entity's origin plus eye_height.
    Vec3D focus{};
    /// @brief Rotation quaternion x for the camera's Transform3D.
    float rotation_x = 0;
    /// @brief Rotation quaternion y.
    float rotation_y = 0;
    /// @brief Rotation quaternion z.
    float rotation_z = 0;
    /// @brief Rotation quaternion w; (0,0,0,1) is the unrotated view, looking down -Z.
    float rotation_w = 1;
    /// @brief Distance from focus to eye after any pull-in, in world units; 0 in FirstPerson.
    float eye_distance = 0;
    /// @brief True when a surface pulled the eye closer than orbit_distance this step.
    bool pushed_in = false;
  };

  namespace camera_rig {
  namespace detail {
    /// @brief The eye is tested as a small sphere, so it stops short of a surface instead of ending up
    /// inside it. Small enough that a doorway wider than this never pushes the view in.
    constexpr float eye_radius = .2f;
    /// @brief How close the eye may come to the point it looks at. A wall flush against the character
    /// would otherwise put the eye inside its head and the view would be the character's insides.
    constexpr float min_eye_distance = .05f;
    /// @brief Half-angle radians per degree: a quaternion needs half the angle.
    constexpr double half_radians_per_degree = .5 * 3.14159265358979323846 / 180.0;
    /// @brief Radians per degree.
    constexpr double radians_per_degree = 3.14159265358979323846 / 180.0;

    inline float clamp_angle(float value, float low, float high) noexcept {
      return value < low ? low : (value > high ? high : value);
    }
  }
  }

  /// @brief The rotation a rig's yaw and pitch ask for, as a Transform3D quaternion.
  ///
  /// Built as a yaw about the world Y axis followed by a pitch about the camera's own X axis, which is
  /// the order that keeps the horizon level while yawing and lets pitch look straight up without
  /// rolling. The result is unit length by construction; both angles go through double so a rig driven
  /// by a large accumulated yaw stays accurate.
  /// @param yaw Yaw in degrees.
  /// @param pitch Pitch in degrees, already clamped to the rig's limits.
  /// @param rotation_x Receives quaternion x.
  /// @param rotation_y Receives quaternion y.
  /// @param rotation_z Receives quaternion z.
  /// @param rotation_w Receives quaternion w.
  inline void camera_rig_quaternion3d(float yaw, float pitch, float &rotation_x, float &rotation_y,
                                      float &rotation_z, float &rotation_w) noexcept {
    using namespace camera_rig::detail;
    const double yaw_r = double(yaw) * half_radians_per_degree;
    const double pitch_r = double(pitch) * half_radians_per_degree;
    const double cy = std::cos(yaw_r), sy = std::sin(yaw_r);
    const double cp = std::cos(pitch_r), sp = std::sin(pitch_r);
    // (yaw about Y) then (pitch about X), multiplied out: the cross terms land in z.
    rotation_x = float(cy * sp);
    rotation_y = float(sy * cp);
    rotation_z = float(-sy * sp);
    rotation_w = float(cy * cp);
  }

  /// @brief Answer the rig's question for one step: the eye it wants and the rotation it needs.
  ///
  /// FirstPerson puts the eye at the followed origin plus eye_height and aims it with yaw and pitch.
  /// ThirdPersonOrbit aims at that same point from orbit_distance away, back along the view, and with
  /// collide_walls the eye is pulled in to the first surface between the focus and that place, so the
  /// level never comes between the player and the character. The pull-in is a swept sphere, which is why
  /// a wall has to carry a Collider3D to be felt by the camera - the same rule every other query follows.
  /// @param rig The component, already validated.
  /// @param anchor The followed entity's Transform3D position, which CharacterController3D keeps at the
  /// character's feet.
  /// @param query Answers "what is the first collider along this ray, from this centre, out to this
  /// distance, grown by this radius", in the callable shape move_capsule3d() takes. Not called for a
  /// FirstPerson rig or one with collide_walls off.
  /// @param pose Receives the answer; untouched on a bad input.
  /// @return false when a field is not finite, so the caller leaves the camera where it is.
  template<class Query>
  bool camera_rig_pose3d(const CameraRig3D &rig, Vec3D anchor, Query query, CameraRigPose3D &pose) noexcept {
    using namespace camera_rig::detail;
    if(!vec3d_finite(anchor) || !std::isfinite(rig.yaw) || !std::isfinite(rig.pitch) ||
       !std::isfinite(rig.min_pitch) || !std::isfinite(rig.max_pitch) || rig.min_pitch > rig.max_pitch ||
       !std::isfinite(rig.eye_height) || !std::isfinite(rig.orbit_distance)) return false;
    const bool third_person = rig.mode == CameraRigMode3D::ThirdPersonOrbit;
    if(third_person && !(rig.orbit_distance > 0)) return false;
    const float pitch = clamp_angle(rig.pitch, rig.min_pitch, rig.max_pitch);
    camera_rig_quaternion3d(rig.yaw, pitch, pose.rotation_x, pose.rotation_y, pose.rotation_z, pose.rotation_w);
    // -Z of the rig's own frame is its forward, which is the scene's camera convention.
    const double yaw_r = double(rig.yaw) * radians_per_degree;
    const double pitch_r = double(pitch) * radians_per_degree;
    const double cy = std::cos(yaw_r), sy = std::sin(yaw_r);
    const double cp = std::cos(pitch_r), sp = std::sin(pitch_r);
    const Vec3D forward{float(-sy * cp), float(sp), float(-cy * cp)};
    const Vec3D focus{anchor.x, anchor.y + rig.eye_height, anchor.z};
    CameraRigPose3D answer;
    answer.focus = focus;
    answer.eye = focus;
    answer.rotation_x = pose.rotation_x;
    answer.rotation_y = pose.rotation_y;
    answer.rotation_z = pose.rotation_z;
    answer.rotation_w = pose.rotation_w;
    if(third_person) {
      float distance = rig.orbit_distance;
      if(rig.collide_walls) {
        // Back along the view, away from what the camera looks at. The cast grows the level by the eye's
        // own radius, so the travel it reports already leaves the eye that radius off the real surface;
        // applying the radius a second time would hold the view a whole diameter clear of every wall.
        // A contact at zero travel means the eye's sphere is already inside something, which the floor
        // below turns into the closest usable distance rather than a view inside the level.
        const Vec3D away{-forward.x, -forward.y, -forward.z};
        ShapeContact3D contact;
        if(query(focus, away, distance, eye_radius, contact)) {
          distance = contact.distance;
          answer.pushed_in = true;
        }
      }
      if(!(distance > min_eye_distance)) distance = min_eye_distance;
      answer.eye = {focus.x - forward.x * distance, focus.y - forward.y * distance,
                    focus.z - forward.z * distance};
      answer.eye_distance = distance;
    }
    if(!vec3d_finite(answer.eye) || !vec3d_finite(answer.focus)) return false;
    pose = answer;
    return true;
  }

  /// @brief Ease the eye from where it is to where the rig wants it, for one step.
  ///
  /// smoothing is a rate in 1/s, so 12 closes about 63% of the gap in a twelfth of a second and the
  /// result is frame-rate independent: the same wall pull-in resolves over the same time whether the
  /// game runs at 30 or 60 FPS. 0 (or a smoothing below it) snaps, which is what a first-person view
  /// usually wants, since lag between the player's aim and what they see feels wrong.
  /// @param from Where the eye is now.
  /// @param to Where the rig asked for.
  /// @param smoothing The component's smoothing, in 1/s.
  /// @param seconds Elapsed time this step, in seconds.
  /// @return The eased position, or to itself when smoothing is 0 or the step is not a positive span.
  inline Vec3D camera_rig_smooth3d(Vec3D from, Vec3D to, float smoothing, float seconds) noexcept {
    if(!(smoothing > 0) || !(seconds > 0) || !vec3d_finite(from)) return to;
    // 1 - e^(-rate*dt), evaluated as a series for the tiny exponents a 10 ms step gives, where the
    // direct form loses the whole term to rounding.
    const double span = double(smoothing) * double(seconds);
    const double factor = span < .01 ? span - span * span * .5 : 1.0 - std::exp(-span);
    return {float(from.x + (to.x - from.x) * factor), float(from.y + (to.y - from.y) * factor),
            float(from.z + (to.z - from.z) * factor)};
  }
}
