#pragma once

#include "three_d.hpp"
#include "vec3d_math.hpp"

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <vector>

// Objects to try shiny metal on, shared by its test, its pictures and its benchmark.
namespace reflection_shapes {

struct Shape {
  std::vector<sdk::Vertex3D> vertices;
  std::vector<uint32_t> indices;

  sdk::Mesh3DView view() const { return {vertices.data(), vertices.size(), indices.data(), indices.size()}; }

  // A flat polygon whose corners share the face's own normal, for hard edges.
  void face(std::initializer_list<sdk::Vec3D> corners) {
    const auto *at = corners.begin();
    auto normal = sdk::vec3d_cross(sdk::vec3d_subtract(at[1], at[0]), sdk::vec3d_subtract(at[2], at[0]));
    sdk::vec3d_normalize(normal);
    const auto first = uint32_t(vertices.size());
    for(const auto &corner : corners) vertices.push_back({corner, normal, corner.x, corner.y});
    for(uint32_t i = 1; i + 1 < corners.size(); ++i) indices.insert(indices.end(), {first, first + i, first + i + 1});
  }
  // A box between two corners.
  void box(sdk::Vec3D a, sdk::Vec3D b) {
    face({{a.x, a.y, b.z}, {b.x, a.y, b.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}});
    face({{b.x, a.y, a.z}, {a.x, a.y, a.z}, {a.x, b.y, a.z}, {b.x, b.y, a.z}});
    face({{b.x, a.y, b.z}, {b.x, a.y, a.z}, {b.x, b.y, a.z}, {b.x, b.y, b.z}});
    face({{a.x, a.y, a.z}, {a.x, a.y, b.z}, {a.x, b.y, b.z}, {a.x, b.y, a.z}});
    face({{a.x, b.y, b.z}, {b.x, b.y, b.z}, {b.x, b.y, a.z}, {a.x, b.y, a.z}});
    face({{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z}});
  }
};

// A ball of radius 1 with smooth normals; its texture wraps around it once.
inline Shape ball(unsigned columns, unsigned rows) {
  Shape shape;
  constexpr float pi = 3.14159265f;
  for(unsigned row = 0; row <= rows; ++row)
    for(unsigned column = 0; column <= columns; ++column) {
      const float down = pi * float(row) / float(rows), around = 2 * pi * float(column % columns) / float(columns);
      const sdk::Vec3D at{std::sin(down) * std::cos(around), std::cos(down), std::sin(down) * std::sin(around)};
      shape.vertices.push_back({at, at, float(column) / float(columns), float(row) / float(rows)});
    }
  for(unsigned row = 0; row < rows; ++row)
    for(unsigned column = 0; column < columns; ++column) {
      const uint32_t a = row * (columns + 1) + column, b = a + 1, c = a + columns + 1, d = c + 1;
      if(row) shape.indices.insert(shape.indices.end(), {a, b, c});
      if(row + 1 < rows) shape.indices.insert(shape.indices.end(), {b, d, c});
    }
  return shape;
}

// A short sword pointing up: a blade with four ground faces and a tip, a crossguard, a grip and a pommel.
inline Shape sword() {
  Shape shape;
  constexpr float wide = 0.13f, thick = 0.055f, low = -0.35f, high = 0.95f, tip = 1.25f;
  const sdk::Vec3D right{wide, low, 0}, front{0, low, thick}, left{-wide, low, 0}, back{0, low, -thick};
  const auto raised = [high](sdk::Vec3D p) { return sdk::Vec3D{p.x, high, p.z}; };
  const sdk::Vec3D ring[] = {right, front, left, back};
  for(int i = 0; i < 4; ++i) {
    const auto a = ring[(i + 1) % 4], b = ring[i];
    shape.face({a, b, raised(b), raised(a)});
    shape.face({raised(a), raised(b), {0, tip, 0}});
  }
  shape.box({-0.34f, -0.45f, -0.07f}, {0.34f, -0.35f, 0.07f});
  const Shape round = ball(10, 6);
  const auto add = [&](sdk::Vec3D centre, sdk::Vec3D size) {
    const auto first = uint32_t(shape.vertices.size());
    for(auto vertex : round.vertices) {
      const auto at = vertex.position;
      vertex.position = {centre.x + at.x * size.x, centre.y + at.y * size.y, centre.z + at.z * size.z};
      vertex.normal = {at.x / size.x, at.y / size.y, at.z / size.z};
      sdk::vec3d_normalize(vertex.normal);
      shape.vertices.push_back(vertex);
    }
    for(const auto index : round.indices) shape.indices.push_back(first + index);
  };
  add({0, -0.72f, 0}, {0.06f, 0.29f, 0.06f});
  add({0, -1.05f, 0}, {0.1f, 0.1f, 0.1f});
  return shape;
}

// The camera on a circle around the origin.
inline sdk::Camera3DValue orbit(float yaw, float pitch, float distance) {
  constexpr float radians = 3.14159265f / 180.0f;
  const float flat = std::cos(pitch * radians) * distance;
  sdk::Camera3DValue camera;
  camera.position = {std::sin(yaw * radians) * flat, std::sin(pitch * radians) * distance, std::cos(yaw * radians) * flat};
  camera.fov_degrees = 50;
  return camera;
}

}
