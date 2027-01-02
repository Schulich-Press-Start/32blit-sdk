#include "collision_fit_3d.hpp"

#ifndef __EMSCRIPTEN__
#include "../libs/three_d/skeleton_3d.hpp"

#include <algorithm>
#include <cmath>

namespace editor {
  namespace {
    using namespace view3d;
    // A flat mesh still needs a collider with some thickness.
    constexpr float thinnest = .01f;
    // The physics refuses a lower cylinder.
    constexpr float lowest_cylinder = .05f;

    struct Extent { Vec centre, size; };
    Extent extent(const std::vector<Vec> &points) {
      Vec low = points[0], high = points[0];
      for(const Vec &p : points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
      }
      return {mul(add(low, high), .5f), sub(high, low)};
    }
    // Whole millimetres read better in the inspector than the mesh's own rounding errors. Small shapes stay exact.
    float tidy(float value) { return std::fabs(value) < .1f ? value : std::round(value * 1000) / 1000; }
    float tidy_offset(float value) { return std::fabs(value) < .0005f ? 0 : std::round(value * 1000) / 1000; }
  }

  std::vector<Vec> resting_points3d(const sdk::MeshAsset3D &mesh, const sdk::SkeletonAsset3D *skeleton) {
    std::vector<Vec> points;
    points.reserve(mesh.vertices.size());
    for(const auto &vertex : mesh.vertices) points.push_back(vertex.position);
    if(!skeleton || mesh.skin.size() != points.size()) return points;
    std::vector<sdk::SkeletonBone3D> bones(skeleton->bones.size());
    for(size_t i = 0; i < bones.size(); ++i) {
      const auto &bone = skeleton->bones[i];
      bones[i].parent = bone.parent;
      bones[i].rest = bone.rest;
      bones[i].has_inverse_bind = bone.has_bind;
      std::copy(std::begin(bone.bind), std::end(bone.bind), bones[i].inverse_bind.m.begin());
    }
    std::vector<sdk::Affine3D> palette(bones.size());
    if(!sdk::build_bone_palette3d(bones.data(), bones.size(), nullptr, {}, palette.data())) return points;
    for(size_t i = 0; i < points.size(); ++i) {
      const auto &skin = mesh.skin[i];
      if(skin.bones[0] >= bones.size() || skin.bones[1] >= bones.size()) continue;
      Vec position, normal;
      sdk::skin_vertex3d(palette.data(), skin.bones[0], skin.bones[1], float(skin.weights[0]) / 255, points[i], {0, 1, 0}, position, normal);
      points[i] = position;
    }
    return points;
  }

  std::string fit_collider3d(const std::vector<Vec> &points, std::string_view mesh_path, sdk::Collider3D &collider) {
    using Shape = sdk::PhysicsShape3D;
    if(points.empty()) return "This mesh has no vertices to measure.";
    if(collider.shape == Shape::Convex) {
      if(points.size() > 32 || points.size() < 4)
        return "This mesh has " + std::to_string(points.size()) + " vertices, and a convex collider takes 4 to 32. Choose a simpler mesh as convex_mesh, or another shape.";
      if(mesh_path.size() >= sizeof(collider.convex_mesh)) return "The path of this mesh is too long.";
      std::fill(std::begin(collider.convex_mesh), std::end(collider.convex_mesh), '\0');
      std::copy(mesh_path.begin(), mesh_path.end(), collider.convex_mesh);
      collider.offset_x = collider.offset_y = collider.offset_z = 0;
      return {};
    }
    const auto [centre, size] = extent(points);
    // How far the mesh reaches from its centre, in all directions and around the upright axis.
    float reach = 0, around = 0;
    for(const Vec &p : points) {
      const Vec d = sub(p, centre);
      reach = std::max(reach, std::sqrt(dot(d, d)));
      around = std::max(around, std::sqrt(d.x * d.x + d.z * d.z));
    }
    around = tidy(std::max(around, thinnest / 2));
    switch(collider.shape) {
      case Shape::Box:
        collider.size_x = tidy(std::max(size.x, thinnest));
        collider.size_y = tidy(std::max(size.y, thinnest));
        collider.size_z = tidy(std::max(size.z, thinnest));
        break;
      case Shape::Sphere:
        collider.radius = tidy(std::max(reach, thinnest / 2));
        break;
      case Shape::Capsule:
        collider.radius = around;
        collider.half_height = tidy(std::max(size.y * .5f - around, 0.f));
        break;
      default:
        collider.radius = around;
        collider.half_height = tidy(std::max(size.y * .5f, lowest_cylinder));
        break;
    }
    collider.offset_x = tidy_offset(centre.x);
    collider.offset_y = tidy_offset(centre.y);
    collider.offset_z = tidy_offset(centre.z);
    return {};
  }

  std::string fit_character3d(const std::vector<Vec> &points, const sdk::Affine3D &world, sdk::CharacterController3D &controller) {
    if(points.empty()) return "This mesh has no vertices to measure.";
    std::vector<Vec> placed;
    placed.reserve(points.size());
    for(const Vec &p : points) placed.push_back(sdk::affine3d_vector(world, p));
    const auto [centre, size] = extent(placed);
    // The capsule stands on the entity's position, so it is as high as the mesh reaches above that.
    const float height = tidy(centre.y + size.y * .5f);
    if(height < thinnest) return "This mesh lies below the entity's position, where a character's feet are. Raise the mesh first.";
    controller.height = height;
    controller.radius = std::min(tidy(std::clamp((size.x + size.z) * .25f, height * .05f, height * .25f)), height * .49f);
    if(controller.step_height >= height) controller.step_height = height * .25f;
    return {};
  }
}
#endif
