#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"
#include "../libs/three_d/affine_3d.hpp"
#include "../libs/world/physics_3d_components.hpp"
#include "../libs/world/scene.hpp"

#include <array>
#include <cstdint>
#include <variant>

namespace editor {
  /// @brief One collision component being edited.
  using CollisionValue3D = std::variant<sdk::Collider3D, sdk::CharacterController3D, sdk::TriggerVolume3D>;

  /// @brief A point that can be dragged to change a collision component.
  struct CollisionHandle3D {
    /// @brief axis * 2 for the side towards minus, axis * 2 + 1 towards plus; collision_centre moves the offset.
    int id = -1;
    /// @brief Position in the component's own space.
    view3d::Vec position{};
  };
  /// @brief CollisionHandle3D::id of the handle that moves a Collider3D's offset.
  constexpr int collision_centre = 6;
  /// @brief The handles of a component.
  struct CollisionHandles3D {
    std::array<CollisionHandle3D, 7> items{};
    size_t count = 0;
  };
  /// @brief Lists the handles of a component: one on each side that can move, and the centre of a Collider3D.
  /// @param value The component.
  /// @param hull_centre Centre of the convex mesh, for a convex collider, which only has an offset.
  /// @return The handles.
  CollisionHandles3D collision_handles3d(const CollisionValue3D &value, view3d::Vec hull_centre = {});

  /// @brief How a drag changes a component.
  struct CollisionDrag3D {
    /// @brief Handle being dragged.
    int handle = -1;
    /// @brief Movement in the component's own space. A side handle only reads its own axis.
    view3d::Vec delta{};
    /// @brief Move both sides, keeping the centre, instead of leaving the opposite side in place.
    bool both = false;
    /// @brief Round the dragged size or offset to a multiple of this; 0 does not round.
    float step = 0;
  };
  /// @brief Applies a drag. The result is always valid: sizes stop at one centimetre and a capsule keeps its caps.
  /// @param start The component when the drag began.
  /// @param drag The movement since then.
  /// @return The changed component.
  CollisionValue3D drag_collision3d(const CollisionValue3D &start, const CollisionDrag3D &drag);

  /// @brief One frame of pointer input for the handles. Tests pass it directly.
  struct CollisionInput3D {
    /// Pointer position in screen pixels.
    ImVec2 mouse{};
    /// Left button held, pressed this frame, released this frame.
    bool down = false, pressed = false, released = false;
    /// Shift snaps, both is Ctrl, cancel is Escape; focused is false when the app lost focus, which also cancels.
    bool shift = false, both = false, cancel = false, focused = true;
    /// Pointer over the view, and a new drag may start.
    bool hovered = true;
  };
  /// @brief What the handles did this frame.
  struct CollisionEdit3D {
    /// The drag ended with the button; it was cancelled; the handles own the mouse, so selection must ignore it.
    bool committed = false, cancelled = false, captured = false;
  };

  /// @brief State of the collision handles between frames; one per scene.
  class CollisionGizmo3D {
  public:
    /// @brief Runs the handles for one frame, without drawing. Call it every frame while the view is shown.
    /// @param frame Current view.
    /// @param object Object whose component is edited, or scene_end for none, which cancels a drag.
    /// @param revision Changes with the document; a change during a drag cancels it.
    /// @param value The component as saved.
    /// @param space Places the component's own space in the world.
    /// @param hull_centre Centre of the convex mesh.
    /// @param input This frame's pointer input.
    /// @return What happened.
    CollisionEdit3D update(const view3d::Frame &frame, uint32_t object, uint64_t revision, const CollisionValue3D &value,
                           const sdk::Affine3D &space, view3d::Vec hull_centre, const CollisionInput3D &input);
    /// @brief Draws the handles over the image, after update().
    /// @param draw Target draw list.
    /// @param frame View the handles were updated with.
    void draw(ImDrawList *draw, const view3d::Frame &frame) const;
    /// @brief Reports whether a drag is running.
    bool dragging() const { return drag_.handle >= 0; }
    /// @brief The component to show: as dragged, else as saved.
    const CollisionValue3D &value() const { return preview_; }
    /// @brief The component when the last drag began.
    const CollisionValue3D &start() const { return start_; }
    /// @brief The object of the last drag.
    uint32_t object() const { return object_; }

  private:
    bool measure(ImVec2 mouse, view3d::Vec &out) const;
    void place(const view3d::Projection &projection, view3d::Vec hull_centre);
    CollisionValue3D start_{}, preview_{};
    CollisionDrag3D drag_{};
    uint32_t object_ = sdk::scene_end;
    uint64_t revision_ = 0;
    sdk::Affine3D space_{}, inverse_{};
    // The view and plane a drag began with, so the handle never chases its own movement.
    view3d::Frame frame_{};
    view3d::Vec grabbed_{}, pivot_{}, direction_{}, normal_{};
    struct Spot { int id; ImVec2 at; view3d::Vec world; bool usable; };
    std::array<Spot, 7> spots_{};
    size_t spot_count_ = 0;
    int hovered_ = -1;
    // Ignore the held button after Escape.
    bool wait_for_release_ = false;
  };
}
#endif
