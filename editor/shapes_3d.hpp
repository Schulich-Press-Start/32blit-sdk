#pragma once

#include "physics_3d_components.hpp"

#include <array>
#include <string>

namespace editor {
  /// @brief The shapes that Add shape puts in a scene. Each is 1 m high and wide and has its origin where it stands.
  enum class Shape3D { Cube, Sphere, Plane, Cylinder, Capsule };

  /// @brief What the Add shape list shows for one shape.
  struct ShapeChoice3D {
    Shape3D shape;
    /// @brief Name in the list.
    const char *label;
    /// @brief Project file that holds the mesh; every entity with this shape shares it.
    const char *path;
    /// @brief One sentence about the shape.
    const char *help;
  };

  /// @brief Every shape, in list order.
  inline constexpr std::array<ShapeChoice3D, 5> shape_choices_3d{{
    {Shape3D::Cube, "Cube", "assets/shapes/cube.mesh.json", "1 m on each side. Scale it into walls, steps and crates."},
    {Shape3D::Sphere, "Sphere", "assets/shapes/sphere.mesh.json", "1 m across."},
    {Shape3D::Plane, "Plane", "assets/shapes/plane.mesh.json", "A flat 1 m square. Scale x and z to make a floor.\nOn top of another floor, raise it a little or it cannot be seen."},
    {Shape3D::Cylinder, "Cylinder", "assets/shapes/cylinder.mesh.json", "1 m high and 1 m across."},
    {Shape3D::Capsule, "Capsule", "assets/shapes/capsule.mesh.json", "1 m high and 0.5 m across, for a simple character."},
  }};

  /// @brief Builds a shape's mesh: smooth normals on round sides, and texture coordinates from 0 to 1.
  /// @param shape The shape.
  /// @return The contents of its .mesh.json file.
  std::string shape_mesh_json(Shape3D shape);

  /// @brief The collider that fits a shape's mesh.
  /// @param shape The shape.
  /// @return The component. A plane gets a thin box whose top is the plane.
  sdk::Collider3D shape_collider(Shape3D shape);
}
