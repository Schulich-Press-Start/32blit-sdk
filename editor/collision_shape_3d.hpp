#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"
#include "../libs/three_d/affine_3d.hpp"
#include "../libs/world/physics_3d_components.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace editor {
  /// @brief The corners of a convex collider's mesh, and the edges of the solid they span.
  struct ConvexHull3D {
    /// @brief Every vertex of the mesh, in mesh space.
    std::vector<view3d::Vec> points;
    /// @brief Pairs of indices into points, one for each edge of the solid. Empty for a mesh the physics refuses.
    std::vector<std::pair<uint16_t, uint16_t>> edges;
  };
  /// @brief Finds the edges of the solid that a convex collider's vertices span.
  /// @param points Mesh vertices. Only 4 to 32 of them give edges, the range the physics accepts.
  /// @return The hull.
  ConvexHull3D convex_hull3d(std::vector<view3d::Vec> points);

  /// @brief What the physics does with a collider, from the RigidBody3D beside it.
  enum class ColliderBody3D {
    /// A RigidBody3D that is switched off: no physics body, but queries still find the collider.
    Off,
    /// No RigidBody3D, or a static one.
    Static,
    /// A dynamic or kinematic body.
    Moving
  };

  /// @brief The lines that show one collision component as the game uses it, in world space.
  struct CollisionOutline3D {
    /// @brief Point pairs of the shape itself.
    std::vector<view3d::Vec> lines;
    /// @brief Point pairs of the world-aligned box that characters, triggers and rays test, when it is not the shape.
    std::vector<view3d::Vec> query_lines;
    /// @brief Point pairs of the box as authored, when the game uses another one. Shown while it is edited.
    std::vector<view3d::Vec> guide_lines;
    /// @brief What the game ignores, replaces or refuses; the first note_count are set.
    std::array<const char *, 3> notes{};
    size_t note_count = 0;
    /// @brief The game does not load a scene with this collider, so there are no lines.
    bool refused = false;
    /// @brief Empties the outline, keeping its storage.
    void clear();
    /// @brief Adds a note.
    /// @param text Static text.
    void note(const char *text) { if(note_count < notes.size()) notes[note_count++] = text; }
  };

  /// @brief Outlines a Collider3D: the physics body, and the query box where the two differ.
  /// @param collider The component.
  /// @param body What the RigidBody3D beside it makes of it.
  /// @param hull The convex mesh; only read for a convex collider.
  /// @param world The entity's world transform.
  /// @param out Receives the lines and notes.
  void collider_outline3d(const sdk::Collider3D &collider, ColliderBody3D body, const ConvexHull3D &hull,
                          const sdk::Affine3D &world, CollisionOutline3D &out);
  /// @brief Outlines a CharacterController3D: an upright capsule that stands on the entity's own position.
  /// @param controller The component.
  /// @param world The entity's world transform.
  /// @param parent Its parent's world transform; identity without a parent.
  /// @param out Receives the lines and notes.
  void character_outline3d(const sdk::CharacterController3D &controller, const sdk::Affine3D &world,
                           const sdk::Affine3D &parent, CollisionOutline3D &out);
  /// @brief Outlines a TriggerVolume3D: the world-aligned box around the turned volume.
  /// @param trigger The component.
  /// @param world The entity's world transform.
  /// @param out Receives the lines and notes.
  void trigger_outline3d(const sdk::TriggerVolume3D &trigger, const sdk::Affine3D &world, CollisionOutline3D &out);
  /// @brief Where a character stands: the position in its Transform3D, which the game reads as a world position.
  /// @param world The entity's world transform.
  /// @param parent Its parent's world transform.
  /// @return The bottom of the capsule.
  view3d::Vec character_feet3d(const sdk::Affine3D &world, const sdk::Affine3D &parent) noexcept;
}
#endif
