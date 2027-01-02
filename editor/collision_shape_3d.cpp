#include "collision_shape_3d.hpp"

#ifndef __EMSCRIPTEN__
#include "../libs/world/collider_query_3d.hpp"

#include <algorithm>
#include <cmath>

namespace editor {
  namespace {
    using namespace view3d;
    constexpr float pi = 3.14159265358979323846f;
    constexpr size_t smallest_hull = 4, largest_hull = 32;
    // The physics builds a cylinder as a prism with this many sides, the first corner on the local x axis.
    constexpr int cylinder_sides = 12;
    constexpr int ring_segments = 32;
    constexpr uint8_t box_edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};

    void segment(std::vector<Vec> &lines, Vec a, Vec b) { lines.push_back(a); lines.push_back(b); }

    // An arc from u towards v.
    void arc(std::vector<Vec> &lines, Vec centre, Vec u, Vec v, float radius, float turn, int segments) {
      Vec previous = add(centre, mul(u, radius));
      for(int i = 1; i <= segments; ++i) {
        const float angle = turn * float(i) / float(segments);
        const Vec next = add(centre, add(mul(u, radius * std::cos(angle)), mul(v, radius * std::sin(angle))));
        segment(lines, previous, next);
        previous = next;
      }
    }

    template<class Corner> void box(std::vector<Vec> &lines, const Corner &corner) {
      Vec corners[8];
      for(unsigned i = 0; i < 8; ++i) corners[i] = corner(Vec{i & 1 ? 1.f : -1.f, i & 2 ? 1.f : -1.f, i & 4 ? 1.f : -1.f});
      for(const auto &edge : box_edges) segment(lines, corners[edge[0]], corners[edge[1]]);
    }

    void aligned_box(std::vector<Vec> &lines, Vec low, Vec high) {
      box(lines, [&](Vec s) { return Vec{s.x < 0 ? low.x : high.x, s.y < 0 ? low.y : high.y, s.z < 0 ? low.z : high.z}; });
    }

    void capsule(std::vector<Vec> &lines, Vec centre, Vec x, Vec y, Vec z, float radius, float half_height) {
      for(const float side : {1.f, -1.f}) {
        const Vec cap = add(centre, mul(y, side * half_height));
        arc(lines, cap, x, z, radius, 2 * pi, ring_segments);
        arc(lines, cap, x, mul(y, side), radius, pi, ring_segments / 2);
        arc(lines, cap, z, mul(y, side), radius, pi, ring_segments / 2);
      }
      for(const Vec side : {x, mul(x, -1), z, mul(z, -1)})
        segment(lines, add(centre, add(mul(side, radius), mul(y, half_height))), add(centre, add(mul(side, radius), mul(y, -half_height))));
    }

    void cylinder(std::vector<Vec> &lines, Vec centre, Vec x, Vec y, Vec z, float radius, float half_height) {
      const Vec up = mul(y, half_height);
      Vec previous = add(centre, mul(x, radius));
      for(int i = 1; i <= cylinder_sides; ++i) {
        const float angle = 2 * pi * float(i) / float(cylinder_sides);
        const Vec next = add(centre, add(mul(x, radius * std::cos(angle)), mul(z, radius * std::sin(angle))));
        segment(lines, add(previous, up), add(next, up));
        segment(lines, sub(previous, up), sub(next, up));
        segment(lines, add(next, up), sub(next, up));
        previous = next;
      }
    }
  }

  void CollisionOutline3D::clear() {
    lines.clear();
    query_lines.clear();
    guide_lines.clear();
    note_count = 0;
    refused = false;
  }

  ConvexHull3D convex_hull3d(std::vector<Vec> points) {
    ConvexHull3D hull;
    hull.points = std::move(points);
    const auto &all = hull.points;
    if(all.size() < smallest_hull || all.size() > largest_hull) return hull;
    // A mesh repeats a corner for every face that meets there.
    std::vector<uint16_t> corners;
    for(uint16_t i = 0; i < all.size(); ++i)
      if(std::none_of(corners.begin(), corners.end(), [&](uint16_t j) { return all[i].x == all[j].x && all[i].y == all[j].y && all[i].z == all[j].z; }))
        corners.push_back(i);
    float size = 0;
    for(const auto i : corners) { const Vec d = sub(all[i], all[corners[0]]); size = std::max(size, std::sqrt(dot(d, d))); }
    const float flat = size * 1e-4f;
    std::vector<uint32_t> faces;
    const size_t count = corners.size();
    // At most 32 corners, so trying every plane through three of them is cheap, and exact about flat faces.
    for(size_t a = 0; a < count; ++a) for(size_t b = a + 1; b < count; ++b) for(size_t c = b + 1; c < count; ++c) {
      const Vec origin = all[corners[a]];
      const Vec across = cross(sub(all[corners[b]], origin), sub(all[corners[c]], origin));
      if(dot(across, across) <= flat * flat * size * size) continue;
      const Vec normal = unit(across);
      uint32_t face = 0;
      bool above = false, below = false;
      for(size_t i = 0; i < count; ++i) {
        const float height = dot(sub(all[corners[i]], origin), normal);
        if(height > flat) above = true;
        else if(height < -flat) below = true;
        else face |= uint32_t(1) << i;
      }
      if((above && below) || std::find(faces.begin(), faces.end(), face) != faces.end()) continue;
      faces.push_back(face);
      // Walk around the face from an outermost corner, always to the next outermost one.
      size_t start = a;
      for(size_t i = 0; i < count; ++i) if(face >> i & 1) {
        const Vec &p = all[corners[i]], &q = all[corners[start]];
        if(p.x < q.x || (p.x == q.x && (p.y < q.y || (p.y == q.y && p.z < q.z)))) start = i;
      }
      size_t at = start;
      for(size_t guard = 0; guard < count; ++guard) {
        size_t next = count;
        for(size_t i = 0; i < count; ++i) {
          if(i == at || !(face >> i & 1)) continue;
          if(next == count) { next = i; continue; }
          const Vec to_next = sub(all[corners[next]], all[corners[at]]), to_i = sub(all[corners[i]], all[corners[at]]);
          const float turn = dot(cross(to_next, to_i), normal);
          if(turn < -flat * size || (turn <= flat * size && dot(to_i, to_i) > dot(to_next, to_next))) next = i;
        }
        if(next == count) break;
        const std::pair<uint16_t, uint16_t> edge{std::min(corners[at], corners[next]), std::max(corners[at], corners[next])};
        if(std::find(hull.edges.begin(), hull.edges.end(), edge) == hull.edges.end()) hull.edges.push_back(edge);
        at = next;
        if(at == start) break;
      }
    }
    return hull;
  }

  void collider_outline3d(const sdk::Collider3D &collider, ColliderBody3D body, const ConvexHull3D &hull,
                          const sdk::Affine3D &world, CollisionOutline3D &out) {
    using Shape = sdk::PhysicsShape3D;
    out.clear();
    const bool solid = body != ColliderBody3D::Off, convex = collider.shape == Shape::Convex;
    const bool round = collider.shape == Shape::Sphere || collider.shape == Shape::Capsule || collider.shape == Shape::Cylinder;
    sdk::Transform3DValue pose;
    const bool straight = sdk::affine3d_to_trs(world, pose);
    const auto refuse = [&](const char *reason) {
      out.refused = solid;
      out.note(reason);
    };
    if(!straight && (round || body == ColliderBody3D::Moving)) {
      refuse("A stretched parent skews this shape, and the game refuses that. Use a box that does not move, or even out the parent's scale.");
      return;
    }
    if(round && !sdk::spatial_query::detail::uniform_scale(pose.scale)) {
      refuse("A sphere, capsule or cylinder needs the same scale on X, Y and Z. The game refuses this one.");
      return;
    }
    if(convex && (hull.points.size() < smallest_hull || hull.points.size() > largest_hull)) {
      refuse("A convex mesh needs 4 to 32 vertices. The game refuses this one.");
      if(solid) return;
    }
    sdk::ColliderVolume3D volume;
    // The game's own placement: every query tests exactly this volume.
    const bool queried = sdk::prepare_collider3d(collider, world, hull.points.data(), hull.points.size(), volume);
    const Vec offset{collider.offset_x, collider.offset_y, collider.offset_z};
    const bool boxed = convex || collider.shape == Shape::Cylinder || !straight;
    if(solid || !boxed) switch(collider.shape) {
      case Shape::Box:
        box(out.lines, [&](Vec s) {
          return sdk::affine3d_point(world, add(offset, {s.x * collider.size_x * .5f, s.y * collider.size_y * .5f, s.z * collider.size_z * .5f}));
        });
        break;
      case Shape::Sphere:
        arc(out.lines, volume.centre, volume.axis_x, volume.axis_z, volume.radius, 2 * pi, ring_segments);
        arc(out.lines, volume.centre, volume.axis_x, volume.axis_y, volume.radius, 2 * pi, ring_segments);
        arc(out.lines, volume.centre, volume.axis_z, volume.axis_y, volume.radius, 2 * pi, ring_segments);
        break;
      case Shape::Capsule:
        capsule(out.lines, volume.centre, volume.axis_x, volume.axis_y, volume.axis_z, volume.radius, volume.half_height);
        break;
      case Shape::Cylinder:
        cylinder(out.lines, volume.centre, volume.axis_x, volume.axis_y, volume.axis_z, volume.radius, volume.half_height);
        break;
      case Shape::Convex:
        for(const auto &[a, b] : hull.edges)
          segment(out.lines, sdk::affine3d_point(world, add(offset, hull.points[a])), sdk::affine3d_point(world, add(offset, hull.points[b])));
        break;
    }
    if(!solid) out.note("RigidBody3D is switched off, so nothing bounces off this. Characters, triggers and rays still find it.");
    if(boxed && queried) {
      aligned_box(out.query_lines, volume.bounds_low, volume.bounds_high);
      out.note("Physics uses the exact shape. Characters, triggers and rays use the thin box around it.");
    }
  }

  Vec character_feet3d(const sdk::Affine3D &world, const sdk::Affine3D &parent) noexcept {
    const Vec position{world.m[3], world.m[7], world.m[11]};
    sdk::Affine3D inverse;
    return sdk::affine3d_inverse(parent, inverse) ? sdk::affine3d_point(inverse, position) : position;
  }

  void character_outline3d(const sdk::CharacterController3D &controller, const sdk::Affine3D &world,
                           const sdk::Affine3D &parent, CollisionOutline3D &out) {
    out.clear();
    const Vec feet = character_feet3d(world, parent);
    capsule(out.lines, add(feet, {0, controller.height * .5f, 0}), {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, controller.radius,
            controller.height * .5f - controller.radius);
    if(parent.m != sdk::Affine3D{}.m)
      out.note("The game ignores the parent of a character: it reads Position as a place in the world. Move this entity to the root.");
    const auto column = [&](int axis) { return Vec{world.m[size_t(axis)], world.m[size_t(axis) + 4], world.m[size_t(axis) + 8]}; };
    bool scaled = false;
    for(int axis = 0; axis < 3; ++axis) scaled |= std::fabs(dot(column(axis), column(axis)) - 1) > .002f;
    const bool tilted = unit(column(1)).y < .9999f;
    if(scaled || tilted)
      out.note(scaled && tilted ? "Scale and tilt do not change a character's capsule. Set radius and height instead."
               : scaled ? "Scale does not change a character's capsule. Set radius and height instead."
                        : "A character's capsule always stands upright, also when the entity is tilted.");
  }

  void trigger_outline3d(const sdk::TriggerVolume3D &trigger, const sdk::Affine3D &world, CollisionOutline3D &out) {
    out.clear();
    const Vec axes[3]{sdk::affine3d_vector(world, {trigger.half_x, 0, 0}), sdk::affine3d_vector(world, {0, trigger.half_y, 0}),
                      sdk::affine3d_vector(world, {0, 0, trigger.half_z})};
    const Vec centre{world.m[3], world.m[7], world.m[11]};
    Vec reach{};
    float own = 1;
    for(const Vec &axis : axes) {
      reach = add(reach, {std::fabs(axis.x), std::fabs(axis.y), std::fabs(axis.z)});
      own *= std::sqrt(dot(axis, axis));
    }
    aligned_box(out.lines, sub(centre, reach), add(centre, reach));
    if(reach.x * reach.y * reach.z > own * 1.001f) {
      box(out.guide_lines, [&](Vec s) { return add(centre, add(mul(axes[0], s.x), add(mul(axes[1], s.y), mul(axes[2], s.z)))); });
      out.note("A trigger does not turn. The game uses this larger box around the turned one.");
    }
    if(!trigger.enabled) out.note("This trigger is switched off.");
  }
}
#endif
