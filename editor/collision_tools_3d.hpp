#pragma once

#ifndef __EMSCRIPTEN__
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
    /// @brief Draws the collision of the selected object, and of every other one when asked.
    /// @param draw Target draw list.
    /// @param frame Camera and screen rectangle the image was drawn with.
    /// @param subject What is shown.
    /// @param all Show every placed entity too.
    /// @param scene The prepared scene, for the world transforms.
    /// @param assets Loads convex meshes.
    void draw(ImDrawList *draw, const view3d::Frame &frame, const CollisionSubject3D &subject, bool all,
              const PreviewScene3D &scene, sdk::ProjectAssets &assets);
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
