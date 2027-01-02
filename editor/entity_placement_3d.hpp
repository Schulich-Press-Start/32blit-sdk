#pragma once

#include "three_d_view_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace editor {
  /// @brief What the 3D view can add to a scene. Mesh, Sprite, WorldUi, ScreenUi and Effect show a project file.
  enum class Placement3D { Mesh, Sprite, WorldUi, ScreenUi, Camera, DirectionalLight, PointLight, SpotLight, Room, Door, Effect };

  /// @brief The point of the ground (y = 0) at the centre of a 3D view.
  /// @param camera The view's camera.
  /// @return The point, or nothing when the view does not look down at the ground, or the ground there is more than
  /// four times as far away as the point the view orbits.
  inline std::optional<view3d::Vec> ground_in_view(const sdk::Camera3DValue &camera) {
    const auto look = view3d::sub(camera.target, camera.position);
    if(camera.position.y <= 0 || look.y >= 0) return std::nullopt;
    const float reach = camera.position.y / -look.y;
    if(!(reach <= 4)) return std::nullopt;
    const auto point = view3d::add(camera.position, view3d::mul(look, reach));
    return view3d::Vec{point.x, 0, point.z};
  }

  /// @brief Where a new entity stands: on the ground in the middle of the view, or at the point the view orbits when
  /// the view does not look at the ground.
  /// @param camera The view's camera.
  /// @param base_height Height of the entity's origin above its lowest point.
  /// @return The entity's position, in whole centimetres along the ground.
  inline view3d::Vec standing_point(const sdk::Camera3DValue &camera, float base_height) {
    auto point = ground_in_view(camera);
    if(!point) return camera.target;
    // Adding zero turns -0 into 0.
    const auto tidy = [](float value) { return std::round(value * 100) / 100 + 0.f; };
    return {tidy(point->x), base_height, tidy(point->z)};
  }

  /// @brief Height at which a new mesh's origin goes, so that the mesh stands on the ground or is the ground.
  ///
  /// A mesh stands on its lowest vertex. A floor does not: a mesh that is wider and deeper than it is tall and has its
  /// origin in its top surface is modelled to be walked on at the origin's height, so the origin stays on the ground.
  /// Raising such a slab by its thickness would put it above the feet of everything that stands at height 0.
  /// @param vertices The mesh's vertices; at least one.
  /// @return The height; negative when the whole mesh is above its origin.
  template<class Vertices> float mesh_base_height(const Vertices &vertices) {
    constexpr float limit = std::numeric_limits<float>::max();
    view3d::Vec low{limit, limit, limit}, high{-limit, -limit, -limit};
    for(const auto &vertex : vertices) {
      const auto &p = vertex.position;
      low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
      high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const float height = high.y - low.y;
    if(std::fabs(high.y) <= .001f && height < high.x - low.x && height < high.z - low.z) return 0;
    return 0 - low.y;
  }

  /// @brief Reports whether the user can see an object without moving the view.
  /// @param camera The view's camera.
  /// @param aspect Width of the view over its height.
  /// @param center Centre of the object.
  /// @param radius Radius around the centre that holds the object.
  /// @return False when the centre is outside the view, or the camera is too close to show the object whole.
  inline bool seen_whole(const sdk::Camera3DValue &camera, float aspect, view3d::Vec center, float radius) {
    const auto offset = view3d::sub(center, camera.position);
    // The distance from which a lens of 60 degrees shows as much as a flat view.
    constexpr float lens = .8660254f;
    const float distance = camera.projection == sdk::Projection3D::Flat ? camera.view_height * lens : std::sqrt(view3d::dot(offset, offset));
    if(distance <= radius * 1.5f) return false;
    const ImVec2 size(1000 * std::max(aspect, .1f), 1000);
    const view3d::Projection projection({camera, {0, 0}, size});
    ImVec2 pixel;
    return projection.valid && projection.project(center, pixel) && pixel.x > 0 && pixel.y > 0 && pixel.x < size.x && pixel.y < size.y;
  }
}
