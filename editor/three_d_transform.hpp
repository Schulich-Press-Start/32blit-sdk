#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_rotation.hpp"
#include <array>

namespace editor {
  enum class LinearGizmoMode3D { Move, Scale };

  // The same deterministic interaction path is used by draw_linear3d and tools
  // without an ImGui frame. hovered means the canvas, not a selection hit.
  struct LinearGizmoInput3D {
    ImVec2 mouse{};
    bool down = false, pressed = false, released = false;
    bool shift = false, cancel = false, focused = true;
    bool enabled = true, hovered = true, allow_begin = true;
  };

  struct LinearGizmo3D {
    int axis = -1; // XYZ = 0..2, uniform scale = 3.
    uint32_t object = sdk::scene_end;
    LinearGizmoMode3D mode = LinearGizmoMode3D::Move;
    sdk::Transform3D start{}, preview{};
    sdk::Affine3D parent_world{}, inverse_parent{};
    bool suppress_until_release = false;

    // Frozen ray/axis geometry: dragging never reprojects the moving target.
    view3d::Vec pivot{}, direction{}, plane_normal{}, camera_position{};
    view3d::Vec forward{}, right{}, up{};
    ImVec2 projection_center{}, start_mouse{};
    float focal = 0, near_plane = 0, far_plane = 0, radius = 0;
    double start_coordinate = 0, applied = 0;

    // Current compact layout, consumed directly by the drawing wrapper.
    ImVec2 center{};
    std::array<ImVec2,3> handles{};
    std::array<bool,3> visible{};
    bool center_visible = false;
    int hovered_axis = -1;
  };

  // Move uses world XYZ axes and returns local translation through inverse parent.
  // Scale uses affine-transformed local axes and preserves translation/quaternion.
  // Shift snaps relative Move distance to 0.25 world units and Scale multipliers
  // to 0.1; the center box scales all three components by the same multiplier.
  // Scales remain finite and positive (a dragged component has a 0.0001 floor).

  // As with RotationGizmo3D, call even when disabled/hidden, and restore the
  // ORIGINAL gizmo.object on cancellation. committed is once per release; an
  // unchanged click returns its exact authored pose and needs no history entry.
  RotationResult3D update_linear3d(const view3d::Frame &, uint32_t object,
                                 const sdk::Transform3D &, const sdk::Affine3D &parent_world,
                                 LinearGizmoMode3D, const LinearGizmoInput3D &, LinearGizmo3D &);
  RotationResult3D draw_linear3d(ImDrawList *, const view3d::Frame &, uint32_t object,
                               const sdk::Transform3D &, const sdk::Affine3D &parent_world,
                               LinearGizmoMode3D, LinearGizmo3D &);
  // Convert a saved world pose into the local TRS needed under a new parent.
  // Rejects singular parents, shear, reflection and invalid scales without changing output.
  bool local_transform_for_world_pose(const sdk::Affine3D &world, const sdk::Affine3D &parent_world,
                                      sdk::Transform3D &output) noexcept;

}
#endif
