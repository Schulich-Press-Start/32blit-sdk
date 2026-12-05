#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"
#include "../libs/three_d/affine_3d.hpp"
#include "../libs/world/three_d_components.hpp"
#include "../libs/world/scene.hpp"
#include <cstdint>

namespace editor {
  struct RotationGizmo3D {
    int axis = -1;
    sdk::Transform3D start{}, preview{};
    float start_angle = 0;
    uint32_t object = sdk::scene_end;

    // Frozen world-space basis of the selected local-axis plane during a drag.
    view3d::Vec normal{}, ring_u{}, ring_v{};
    view3d::Vec pivot{};
    sdk::Affine3D parent_world{};
    float last_angle = 0, radius = 0;
    double angle = 0; // Unwrapped radians; Shift affects the preview, not this accumulator.
    double applied_angle = 0;
    bool suppress_until_release = false;
  };

  struct RotationResult3D {
    bool began = false, changed = false, committed = false, cancelled = false, captured = false;
    sdk::Transform3D transform{};
  };

  // Call every canvas frame, before selection/navigation handling. Pass scene_end
  // (or a null draw list) when the selected transform/gizmo is hidden, to cancel.
  // Input may be the authored start or the last applied preview during a drag;
  // another object/transform cancels. No scene, World, file or undo edits occur here.
  // Capture includes the release/cancellation frame and consumes a held button
  // after Escape. On cancellation transform is the exact start, and gizmo.object
  // retains the ORIGINAL target: restore that object, never a new selection.
  // committed is emitted once on release; the caller can omit unchanged undo edits.
  RotationResult3D draw_rotation3d(ImDrawList *, const view3d::Frame &, uint32_t object,
                                 const sdk::Transform3D &, RotationGizmo3D &);
  RotationResult3D draw_rotation3d(ImDrawList *, const view3d::Frame &, uint32_t object,
                                 const sdk::Transform3D &, const sdk::Affine3D &parent_world,
                                 RotationGizmo3D &);

  // Degree controls are a view of the quaternion, not an alternative source of truth.
  // Fixed-axis XYZ: q = qZ * qY * qX, applying X, then Y, then Z to a vector.
  // Readback uses Y in [-90,90], X/Z in [-180,180]; at gimbal lock Z is zero.
  // A finite nonzero quaternion is normalized with the CPU helper before conversion;
  // invalid quaternions display (0,0,0). Nonfinite degree input leaves the transform
  // unchanged. Finite degrees wrap before trig; translation and scale are preserved.
  void quaternion_to_xyz_degrees(const sdk::Transform3D &, float out[3]) noexcept;
  void xyz_degrees_to_quaternion(const float degrees[3], sdk::Transform3D &) noexcept;
}
#endif
