#pragma once

#ifndef __EMSCRIPTEN__
#include "collision_handles_3d.hpp"
#include "collision_shape_3d.hpp"
#include "scene.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sdk { class ProjectAssets; }

namespace editor {
  class PreviewScene3D;

  /// @brief The object whose collision a 3D view shows and edits.
  struct CollisionSubject3D {
    /// @brief The document the view prepared.
    const sdk::SceneDocument &document;
    /// @brief Selected object in that document, or scene_end.
    uint32_t object;
    /// @brief Changes with the document and its assets.
    uint64_t revision;
  };

  /// @brief The collision overlay of one scene's 3D view, with the components it read last.
  class CollisionTools3D {
  public:
    /// @brief Runs the handles of one collision component of the selected object. Call before the view reads the mouse.
    /// @param frame Camera and screen rectangle of the view.
    /// @param subject What is shown.
    /// @param component Component to edit; empty for none, which cancels a drag.
    /// @param scene The prepared scene, for the world transforms.
    /// @param assets Loads convex meshes.
    /// @return What the handles did; after `committed`, gizmo() has the values.
    CollisionEdit3D edit(const view3d::Frame &frame, const CollisionSubject3D &subject, std::string_view component,
                         const PreviewScene3D &scene, sdk::ProjectAssets &assets);
    /// @brief The handles, with the component as it was and as dragged.
    const CollisionGizmo3D &gizmo() const { return gizmo_; }
    /// @brief Draws the collision of the selected object, and of every other one when asked.
    /// @param draw Target draw list.
    /// @param frame Camera and screen rectangle the image was drawn with.
    /// @param subject What is shown.
    /// @param all Show every placed entity too.
    /// @param scene The prepared scene, for the world transforms.
    /// @param assets Loads convex meshes.
    void draw(ImDrawList *draw, const view3d::Frame &frame, const CollisionSubject3D &subject, bool all,
              const PreviewScene3D &scene, sdk::ProjectAssets &assets);
    /// @brief Measures the outlines of the selected object, to frame one that has no model.
    /// @param subject What is shown.
    /// @param scene The prepared scene, for the world transforms.
    /// @param assets Loads convex meshes.
    /// @param low Receives the lower corner.
    /// @param high Receives the upper corner.
    /// @return False when the object has no collision.
    bool bounds(const CollisionSubject3D &subject, const PreviewScene3D &scene, sdk::ProjectAssets &assets, view3d::Vec &low,
                view3d::Vec &high);
    /// @brief What the game ignores or replaces in one collision component of the selected object, as drawn last.
    /// @param component Component name.
    /// @return Notes; empty when the component is used as it is.
    const std::vector<std::string> &notes(std::string_view component) const;
    /// @brief Forgets the notes, for a selection the view does not show.
    void clear_notes();

  private:
    struct Entry {
      uint32_t object;
      std::optional<sdk::Collider3D> collider;
      std::optional<sdk::CharacterController3D> character;
      std::optional<sdk::TriggerVolume3D> trigger;
      ColliderBody3D body = ColliderBody3D::Static;
      ConvexHull3D hull;
    };
    void read(const CollisionSubject3D &subject, bool all, sdk::ProjectAssets &assets);
    CollisionGizmo3D gizmo_;
    // Component the handles are shown for, as an index into the component list; 3 for none.
    size_t edited_ = 3;
    std::vector<Entry> entries_;
    const sdk::SceneDocument *document_ = nullptr;
    uint64_t revision_ = UINT64_MAX;
    uint32_t object_ = sdk::scene_end;
    bool all_ = false;
    CollisionOutline3D outline_;
    std::array<std::vector<std::string>, 3> notes_;
  };
}
#endif
