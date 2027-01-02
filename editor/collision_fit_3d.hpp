#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"
#include "../libs/game_scene/scene_3d_assets.hpp"
#include "../libs/three_d/affine_3d.hpp"
#include "../libs/world/physics_3d_components.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief A mesh's vertices as the scene shows them before any animation plays.
  /// @param mesh The mesh.
  /// @param skeleton Skeleton of the entity's Animator3D, or null. A skinned mesh is then put in its rest pose.
  /// @return One point for each vertex, in the entity's own space.
  std::vector<view3d::Vec> resting_points3d(const sdk::MeshAsset3D &mesh, const sdk::SkeletonAsset3D *skeleton);

  /// @brief Sets a collider's size and offset so that its chosen shape encloses the mesh. Convex takes the mesh itself.
  /// @param points Mesh vertices in the entity's own space.
  /// @param mesh_path Project-relative path of the mesh, for a convex collider.
  /// @param collider Collider to change; only the fields of its shape and the offset are written.
  /// @return Why it cannot be fitted, or an empty string on success.
  std::string fit_collider3d(const std::vector<view3d::Vec> &points, std::string_view mesh_path, sdk::Collider3D &collider);

  /// @brief Sets a character's radius and height from its mesh.
  ///
  /// The height reaches the top of the mesh. The radius lies between half the width and half the depth, so arms stick
  /// out a little but the character still fits through doors; it never exceeds a quarter of the height.
  /// @param points Mesh vertices in the entity's own space.
  /// @param world The entity's world transform. The capsule ignores scale, so the mesh is measured with it.
  /// @param controller Controller to change. step_height is only lowered when the new height needs it.
  /// @return Why it cannot be fitted, or an empty string on success.
  std::string fit_character3d(const std::vector<view3d::Vec> &points, const sdk::Affine3D &world,
                              sdk::CharacterController3D &controller);
}
#endif
