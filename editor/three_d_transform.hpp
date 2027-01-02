#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_rotation.hpp"
#include <array>

namespace editor {
  /// @brief Which transform the arrow gizmo edits.
  enum class LinearGizmoMode3D { Move, Scale };

  /// @brief One frame of pointer input for the arrow gizmo.
  ///
  /// draw_linear3d() fills this from ImGui; tests and tools pass it directly, so both use the same deterministic path.
  struct LinearGizmoInput3D {
    /// Pointer position in screen pixels.
    ImVec2 mouse{};
    /// Left button held, pressed this frame, released this frame.
    bool down = false, pressed = false, released = false;
    /// Shift snaps; cancel is Escape; focused is false when the app lost focus, which also cancels.
    bool shift = false, cancel = false, focused = true;
    /// Gizmo shown and usable; pointer over the canvas (not a selection hit); a new drag may start.
    bool enabled = true, hovered = true, allow_begin = true;
  };

  /// @brief State of the arrow gizmo between frames; one per view.
  struct LinearGizmo3D {
    /// XYZ = 0..2, uniform scale = 3, or -1 when idle.
    int axis = -1;
    /// Object being edited; on cancellation, the object to restore.
    uint32_t object = sdk::scene_end;
    /// Mode of the current drag.
    LinearGizmoMode3D mode = LinearGizmoMode3D::Move;
    /// Transform when the drag began, and the transform shown now.
    sdk::Transform3D start{}, preview{};
    /// Parent's world transform and its inverse, frozen for the drag.
    sdk::Affine3D parent_world{}, inverse_parent{};
    /// Ignore the held button until it is released, after Escape cancelled a drag.
    bool suppress_until_release = false;

    /// Frozen ray and axis geometry: dragging never reprojects the moving target.
    view3d::Vec pivot{}, direction{}, plane_normal{}, camera_position{};
    /// Frozen camera basis.
    view3d::Vec forward{}, right{}, up{};
    /// Frozen projection centre, and pointer position when the drag began.
    ImVec2 projection_center{}, start_mouse{};
    /// Frozen kind of view, see view3d::Projection::flat.
    bool flat = false;
    /// Frozen focal length (pixels), depth range (metres) and handle length (pixels).
    float focal = 0, near_plane = 0, far_plane = 0, radius = 0;
    /// Axis coordinate when the drag began, and the offset or multiplier applied to the preview.
    double start_coordinate = 0, applied = 0;

    /// Current compact layout, consumed directly by the drawing wrapper: the centre box and the three handle ends.
    ImVec2 center{};
    /// Screen position of each axis handle.
    std::array<ImVec2,3> handles{};
    /// Which handles are on screen.
    std::array<bool,3> visible{};
    /// Whether the centre box is on screen.
    bool center_visible = false;
    /// Handle under the pointer, or -1.
    int hovered_axis = -1;
  };

  /// @brief Runs the arrow gizmo for one frame of input, without drawing.
  ///
  /// Move uses world XYZ axes and returns the local translation through the inverse parent. Scale uses the
  /// affine-transformed local axes and keeps translation and rotation. Shift snaps a Move to 0.25 world units and a
  /// Scale multiplier to 0.1; the centre box scales all three components by the same multiplier. Scales stay finite
  /// and positive (a dragged component has a 0.0001 floor).
  ///
  /// As with draw_rotation3d(), call even when disabled or hidden, and restore the ORIGINAL gizmo.object on
  /// cancellation. `committed` is reported once per release; an unchanged click returns its exact authored pose and
  /// needs no Undo step.
  /// @param frame Current view.
  /// @param object Selected object, or scene_end to cancel.
  /// @param transform The object's local transform.
  /// @param parent_world The parent's world transform; identity at the root.
  /// @param mode Move or Scale.
  /// @param input This frame's pointer input.
  /// @param gizmo Persistent gizmo state.
  /// @return This frame's result.
  RotationResult3D update_linear3d(const view3d::Frame &frame, uint32_t object,
                                 const sdk::Transform3D &transform, const sdk::Affine3D &parent_world,
                                 LinearGizmoMode3D mode, const LinearGizmoInput3D &input, LinearGizmo3D &gizmo);
  /// @brief Reads ImGui input, runs update_linear3d() and draws the gizmo.
  /// @param draw Target draw list, or null to cancel.
  /// @param frame Current view.
  /// @param object Selected object, or scene_end to cancel.
  /// @param transform The object's local transform.
  /// @param parent_world The parent's world transform; identity at the root.
  /// @param mode Move or Scale.
  /// @param gizmo Persistent gizmo state.
  /// @return This frame's result.
  RotationResult3D draw_linear3d(ImDrawList *draw, const view3d::Frame &frame, uint32_t object,
                               const sdk::Transform3D &transform, const sdk::Affine3D &parent_world,
                               LinearGizmoMode3D mode, LinearGizmo3D &gizmo);
  /// @brief Converts a saved world pose into the local TRS needed under a new parent, for Keep World reparenting.
  /// @param world The object's world transform.
  /// @param parent_world The new parent's world transform.
  /// @param output Receives the local transform; unchanged on failure.
  /// @return False for a singular parent, shear, reflection or invalid scale.
  bool local_transform_for_world_pose(const sdk::Affine3D &world, const sdk::Affine3D &parent_world,
                                      sdk::Transform3D &output) noexcept;

}
#endif
