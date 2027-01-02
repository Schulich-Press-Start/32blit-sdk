#include "shapes_3d.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <initializer_list>
#include <vector>

namespace editor {
  namespace {
    using Json = nlohmann::json;
    constexpr double pi = 3.14159265358979323846;
    // Sides of a round shape. A game draws these without a GPU, so they stay low.
    constexpr int sides = 12;

    struct Point { double x, y, z; };

    // One ring of a round shape: its radius and height, the normal's outward and upward parts, and the texture's v.
    struct Ring { double radius, y, out, up, v; };

    class MeshBuilder {
    public:
      int vertex(Point p, Point n, double u, double v) {
        // Five decimals keep the file short and turn the rounding noise of sin() into 0.
        const auto tidy = [](double value) { return std::round(value * 1e5) / 1e5 + 0.0; };
        vertices_.push_back({tidy(p.x), tidy(p.y), tidy(p.z), tidy(n.x), tidy(n.y), tidy(n.z), tidy(u), tidy(v)});
        return int(vertices_.size()) - 1;
      }

      // The front of a triangle is the side from which its corners run counter-clockwise.
      void triangle(int a, int b, int c) { indices_.insert(indices_.end(), {a, b, c}); }

      // A 1 m square seen from the front, with the texture's top left corner at its top left.
      void square(Point center, Point normal, Point right, Point up) {
        const auto corner = [&](double x, double y) {
          return vertex({center.x + right.x * x + up.x * y, center.y + right.y * x + up.y * y, center.z + right.z * x + up.z * y},
                        normal, .5 + x, .5 - y);
        };
        const int top_left = corner(-.5, .5), bottom_left = corner(-.5, -.5), bottom_right = corner(.5, -.5), top_right = corner(.5, .5);
        triangle(top_left, bottom_left, bottom_right);
        triangle(top_left, bottom_right, top_right);
      }

      // A surface around the y axis through the rings, from the top down. The texture wraps around once; on a flat cap it
      // lies on the surface instead.
      void around(const std::vector<Ring> &rings, bool cap = false) {
        const int first = int(vertices_.size()), row = sides + 1;
        for(const auto &ring : rings) for(int side = 0; side <= sides; ++side) {
          const double angle = 2 * pi * side / sides, x = std::sin(angle), z = std::cos(angle);
          const Point point{ring.radius * x, ring.y, ring.radius * z};
          vertex(point, {ring.out * x, ring.up, ring.out * z}, cap ? .5 + point.x : double(side) / sides,
                 cap ? .5 + point.z * ring.up : ring.v);
        }
        for(int ring = 0; ring + 1 < int(rings.size()); ++ring) for(int side = 0; side < sides; ++side) {
          const int top = first + ring * row + side, bottom = top + row;
          // A ring without a radius is a point, where one of the two triangles has no area.
          if(rings[size_t(ring) + 1].radius > 0) triangle(top, bottom, bottom + 1);
          if(rings[size_t(ring)].radius > 0) triangle(top, bottom + 1, top + 1);
        }
      }

      std::string json() const {
        return Json{{"version", 1}, {"vertices", vertices_}, {"primitives", Json::array({Json{{"indices", indices_}}})}}.dump() + '\n';
      }

    private:
      std::vector<std::array<double, 8>> vertices_;
      std::vector<int> indices_;
    };

    // Two half spheres of `steps` bands each, `straight` metres apart, standing on the ground. A sphere has no straight part.
    std::vector<Ring> rounded(double radius, double straight, int steps) {
      std::vector<Ring> rings;
      const double length = pi * radius + straight;
      for(const bool upper : {true, false}) for(int step = 0; step <= steps; ++step) {
        if(!upper && step == 0 && straight == 0) continue;
        const double angle = pi / 2 * (upper ? step : steps + step) / steps;
        const bool pole = upper ? step == 0 : step == steps;
        const double out = pole ? 0 : std::sin(angle), up = std::cos(angle);
        rings.push_back({radius * out, radius + (upper ? straight : 0) + radius * up, out, up,
                         (radius * angle + (upper ? 0 : straight)) / length});
      }
      return rings;
    }
  }

  std::string shape_mesh_json(Shape3D shape) {
    MeshBuilder mesh;
    switch(shape) {
      case Shape3D::Cube:
        mesh.square({0, .5, .5}, {0, 0, 1}, {1, 0, 0}, {0, 1, 0});
        mesh.square({0, .5, -.5}, {0, 0, -1}, {-1, 0, 0}, {0, 1, 0});
        mesh.square({.5, .5, 0}, {1, 0, 0}, {0, 0, -1}, {0, 1, 0});
        mesh.square({-.5, .5, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 1, 0});
        mesh.square({0, 1, 0}, {0, 1, 0}, {1, 0, 0}, {0, 0, -1});
        mesh.square({0, 0, 0}, {0, -1, 0}, {1, 0, 0}, {0, 0, 1});
        break;
      case Shape3D::Sphere: mesh.around(rounded(.5, 0, 4)); break;
      case Shape3D::Plane: mesh.square({0, 0, 0}, {0, 1, 0}, {1, 0, 0}, {0, 0, -1}); break;
      case Shape3D::Cylinder:
        mesh.around({{.5, 1, 1, 0, 0}, {.5, 0, 1, 0, 1}});
        mesh.around({{0, 1, 0, 1, 0}, {.5, 1, 0, 1, 0}}, true);
        mesh.around({{.5, 0, 0, -1, 0}, {0, 0, 0, -1, 0}}, true);
        break;
      case Shape3D::Capsule: mesh.around(rounded(.25, .5, 3)); break;
    }
    return mesh.json();
  }

  sdk::Collider3D shape_collider(Shape3D shape) {
    sdk::Collider3D collider;
    collider.offset_y = .5f;
    switch(shape) {
      case Shape3D::Cube: break;
      case Shape3D::Sphere: collider.shape = sdk::PhysicsShape3D::Sphere; break;
      case Shape3D::Plane:
        collider.size_y = .1f;
        collider.offset_y = -.05f;
        break;
      case Shape3D::Cylinder: collider.shape = sdk::PhysicsShape3D::Cylinder; break;
      case Shape3D::Capsule:
        collider.shape = sdk::PhysicsShape3D::Capsule;
        collider.radius = .25f;
        collider.half_height = .25f;
        break;
    }
    return collider;
  }
}
