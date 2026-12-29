#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"
#include "../libs/three_d/affine_3d.hpp"
#include "../libs/world/three_d_components.hpp"
#include "../libs/world/scene.hpp"
#include <cstdint>

namespace editor {
  /// @brief State of the rotation gizmo between frames; one per view.
  struct RotationGizmo3D {
    /// Ring being dragged (0..2 for local X, Y, Z), or -1.
    int axis = -1;
    /// Transform when the drag began, and the transform shown now.
    sdk::Transform3D start{}, preview{};
    /// Pointer angle on the ring when the drag began, in radians.
    float start_angle = 0;
    /// Object being rotated; on cancellation, the object to restore.
    uint32_t object = sdk::scene_end;

    /// Frozen world-space basis of the selected local-axis plane during a drag.
    view3d::Vec normal{}, ring_u{}, ring_v{};
    /// World-space centre of the rings.
    view3d::Vec pivot{};
    /// Parent's world transform, frozen for the drag.
    sdk::Affine3D parent_world{};
    /// Previous pointer angle, for unwrapping, and the ring radius in pixels.
    float last_angle = 0, radius = 0;
    /// Unwrapped radians; Shift affects the preview, not this accumulator.
    double angle = 0;
    /// Angle of the current preview, after snapping.
    double applied_angle = 0;
    /// Ignore the held button until it is released, after Escape cancelled a drag.
    bool suppress_until_release = false;
  };

  /// @brief What a gizmo did this frame.
  struct RotationResult3D {
    /// A drag started; the drag produced a new preview; the drag ended with a change; the drag was cancelled; the
    /// gizmo owns the mouse this frame, so selection and navigation must ignore it.
    bool began = false, changed = false, committed = false, cancelled = false, captured = false;
    /// Transform to show: the preview while dragging, the exact start on cancellation.
    sdk::Transform3D transform{};
  };

  /// @brief Draws and runs the rotation rings for one object without a parent.
  ///
  /// Call every canvas frame, before selection and navigation handling. Pass scene_end (or a null draw list) when the
  /// selected transform or gizmo is hidden, to cancel. The input may be the authored start or the last applied
  /// preview during a drag; another object or transform cancels. No scene, World, file or Undo edits happen here.
  /// Capture includes the release or cancellation frame, and consumes a held button after Escape. On cancellation the
  /// transform is the exact start and gizmo.object keeps the ORIGINAL target: restore that object, never a new
  /// selection. `committed` is reported once on release; the caller can skip Undo for an unchanged result.
  /// @param draw Target draw list, or null to cancel.
  /// @param frame Current view.
  /// @param object Selected object, or scene_end to cancel.
  /// @param transform The object's local transform.
  /// @param gizmo Persistent gizmo state.
  /// @return This frame's result.
  RotationResult3D draw_rotation3d(ImDrawList *draw, const view3d::Frame &frame, uint32_t object,
                                 const sdk::Transform3D &transform, RotationGizmo3D &gizmo);
  /// @brief draw_rotation3d() for an object under a parent, whose world transform places and orients the rings.
  /// @param draw Target draw list, or null to cancel.
  /// @param frame Current view.
  /// @param object Selected object, or scene_end to cancel.
  /// @param transform The object's local transform.
  /// @param parent_world The parent's world transform.
  /// @param gizmo Persistent gizmo state.
  /// @return This frame's result.
  RotationResult3D draw_rotation3d(ImDrawList *draw, const view3d::Frame &frame, uint32_t object,
                                 const sdk::Transform3D &transform, const sdk::Affine3D &parent_world,
                                 RotationGizmo3D &gizmo);

  /// @brief Shows a transform's quaternion as fixed-axis XYZ degrees.
  ///
  /// Degree controls are a view of the quaternion, not a second source of truth. Fixed-axis XYZ means
  /// q = qZ * qY * qX, applying X, then Y, then Z to a vector. Readback uses Y in [-90, 90] and X, Z in [-180, 180]; at
  /// gimbal lock Z is zero. A finite nonzero quaternion is normalized first; an invalid one shows (0, 0, 0).
  /// @param transform Source rotation.
  /// @param out Receives X, Y and Z in degrees.
  void quaternion_to_xyz_degrees(const sdk::Transform3D &transform, float out[3]) noexcept;
  /// @brief Sets a transform's quaternion from fixed-axis XYZ degrees (see quaternion_to_xyz_degrees()).
  ///
  /// Non-finite input leaves the transform unchanged. Finite degrees wrap before trigonometry; translation and scale
  /// are preserved.
  /// @param degrees X, Y and Z in degrees.
  /// @param transform Transform whose rotation is replaced.
  void xyz_degrees_to_quaternion(const float degrees[3], sdk::Transform3D &transform) noexcept;
}
#endif
