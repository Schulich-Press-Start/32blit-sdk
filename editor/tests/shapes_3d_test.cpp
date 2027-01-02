#include "../shapes_3d.hpp"
#include "check.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
  bool same(double a, double b) { return std::fabs(a - b) < .001; }

  void every_shape_is_solid_textured_and_stands_on_the_ground() {
    for(const auto &choice : editor::shape_choices_3d) {
      const auto mesh = nlohmann::json::parse(editor::shape_mesh_json(choice.shape));
      const auto vertices = mesh.at("vertices").get<std::vector<std::array<double, 8>>>();
      const auto indices = mesh.at("primitives").at(0).at("indices").get<std::vector<size_t>>();
      CHECK(!indices.empty() && indices.size() % 3 == 0 && indices.size() / 3 <= 170);
      std::array<double, 3> low{9, 9, 9}, high{-9, -9, -9};
      for(const auto &v : vertices) {
        for(size_t axis = 0; axis < 3; ++axis) {
          low[axis] = std::min(low[axis], v[axis]);
          high[axis] = std::max(high[axis], v[axis]);
        }
        CHECK(same(std::hypot(v[3], v[4], v[5]), 1));
        CHECK(v[6] >= 0 && v[6] <= 1 && v[7] >= 0 && v[7] <= 1);
      }
      for(size_t i = 0; i < indices.size(); i += 3) {
        const auto &a = vertices.at(indices[i]), &b = vertices.at(indices[i + 1]), &c = vertices.at(indices[i + 2]);
        const double ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        const double x = uy * vz - uz * vy, y = uz * vx - ux * vz, z = ux * vy - uy * vx;
        CHECK(std::hypot(x, y, z) > .0001);
        // The front of each face is the side its normals point to, which is the outside.
        CHECK(x * (a[3] + b[3] + c[3]) + y * (a[4] + b[4] + c[4]) + z * (a[5] + b[5] + c[5]) > 0);
        if(choice.shape != editor::Shape3D::Plane)
          CHECK(x * (a[0] + b[0] + c[0]) + y * (a[1] + b[1] + c[1] - 1.5) + z * (a[2] + b[2] + c[2]) > 0);
      }

      // The collider covers the same box as the mesh; a plane's collider lies under it.
      const auto collider = editor::shape_collider(choice.shape);
      CHECK(!sdk::validate_collider3d(collider));
      double half_width = collider.radius, half_height = collider.radius;
      if(collider.shape == sdk::PhysicsShape3D::Box) half_width = collider.size_x / 2, half_height = collider.size_y / 2;
      if(collider.shape == sdk::PhysicsShape3D::Cylinder) half_height = collider.half_height;
      if(collider.shape == sdk::PhysicsShape3D::Capsule) half_height = collider.half_height + collider.radius;
      CHECK(same(high[0], half_width) && same(low[0], -half_width) && same(high[2], half_width) && same(low[2], -half_width));
      CHECK(same(high[1], collider.offset_y + half_height));
      if(choice.shape == editor::Shape3D::Plane) CHECK(same(low[1], 0) && same(high[1], 0));
      else CHECK(same(low[1], 0) && same(high[1], 1) && same(collider.offset_y - half_height, 0));
    }
  }
}

int main() {
  every_shape_is_solid_textured_and_stands_on_the_ground();
  std::puts("Shape tests passed");
}
