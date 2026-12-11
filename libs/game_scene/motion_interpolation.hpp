#pragma once

#include "../world/world.hpp"
#include "../world/three_d_components.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace sdk::detail {
  // Local render poses only. World/component pointers are never retained, and
  // each committed state is captured after Update, not from the previous draw.
  class MotionInterpolation {
  public:
    explicit MotionInterpolation(World &world)
      : world_(world), previous_(new Snapshot[world.capacity()]), current_(new Snapshot[world.capacity()]) {
      reset();
    }

    void reset() noexcept {
      capture();
      std::copy_n(current_.get(), world_.capacity(), previous_.get());
    }

    void commit() noexcept {
      previous_.swap(current_);
      capture();
    }

    bool sample(Entity entity, float alpha, Transform2D &output) const noexcept {
      const auto *live = world_.get<Transform2D>(entity);
      if(!live) return false;
      const auto &current = current_[entity.index()];
      const auto &previous = previous_[entity.index()];
      if(!matches(current, entity) || !current.has_2d) { output = *live; return true; }
      if(!matches(previous, entity) || !previous.has_2d) { output = current.two_d; return true; }
      // A pose unchanged between updates needs no blend, so static entities cost one comparison.
      if(std::memcmp(&previous.two_d, &current.two_d, sizeof(Transform2D)) == 0) { output = current.two_d; return true; }
      alpha = std::clamp(alpha, 0.0f, 1.0f);
      Transform2D value;
      value.x = blend(previous.two_d.x, current.two_d.x, alpha);
      value.y = blend(previous.two_d.y, current.two_d.y, alpha);
      // Transform2D rotations use radians, like the SDK's matrix/angle APIs.
      constexpr double turn = 6.28318530717958647692;
      const double delta = std::remainder(double(current.two_d.rotation) - double(previous.two_d.rotation), turn);
      value.rotation = float(double(previous.two_d.rotation) + delta * double(alpha));
      output = value;
      return true;
    }

    bool sample(Entity entity, float alpha, Transform3D &output) const noexcept {
      const auto *live = world_.get<Transform3D>(entity);
      if(!live) return false;
      const auto &current = current_[entity.index()];
      const auto &previous = previous_[entity.index()];
      if(!matches(current, entity) || !current.has_3d) { output = *live; return true; }
      if(!matches(previous, entity) || !previous.has_3d || !same_entity(previous.parent, current.parent)) {
        output = current.three_d;
        return true;
      }
      if(std::memcmp(&previous.three_d, &current.three_d, sizeof(Transform3D)) == 0) { output = current.three_d; return true; }
      alpha = std::clamp(alpha, 0.0f, 1.0f);
      Transform3D value = current.three_d;
      value.x = blend(previous.three_d.x, value.x, alpha);
      value.y = blend(previous.three_d.y, value.y, alpha);
      value.z = blend(previous.three_d.z, value.z, alpha);
      value.scale_x = blend(previous.three_d.scale_x, value.scale_x, alpha);
      value.scale_y = blend(previous.three_d.scale_y, value.scale_y, alpha);
      value.scale_z = blend(previous.three_d.scale_z, value.scale_z, alpha);
      double ax = previous.three_d.rotation_x, ay = previous.three_d.rotation_y;
      double az = previous.three_d.rotation_z, aw = previous.three_d.rotation_w;
      double bx = current.three_d.rotation_x, by = current.three_d.rotation_y;
      double bz = current.three_d.rotation_z, bw = current.three_d.rotation_w;
      if(!normalize(ax, ay, az, aw) || !normalize(bx, by, bz, bw)) return false;
      if(ax * bx + ay * by + az * bz + aw * bw < 0) { bx = -bx; by = -by; bz = -bz; bw = -bw; }
      ax += (bx - ax) * double(alpha); ay += (by - ay) * double(alpha);
      az += (bz - az) * double(alpha); aw += (bw - aw) * double(alpha);
      if(!normalize(ax, ay, az, aw)) return false;
      value.rotation_x = float(ax); value.rotation_y = float(ay);
      value.rotation_z = float(az); value.rotation_w = float(aw);
      output = value;
      return true;
    }

  private:
    struct Snapshot {
      Entity entity{}, parent{};
      Transform2D two_d{};
      Transform3D three_d{};
      bool has_2d = false, has_3d = false;
    };

    static float blend(float previous, float current, float alpha) noexcept {
      return float(double(previous) + (double(current) - double(previous)) * double(alpha));
    }
    // These handles all belong to world_; callers' foreign handles are rejected
    // by World::get before indexing either preallocated snapshot buffer.
    static bool same_entity(Entity a, Entity b) noexcept {
      return a.index() == b.index() && a.generation() == b.generation();
    }
    static bool matches(const Snapshot &snapshot, Entity entity) noexcept {
      return same_entity(snapshot.entity, entity);
    }
    static bool normalize(double &x, double &y, double &z, double &w) noexcept {
      const double magnitude = std::max({std::fabs(x), std::fabs(y), std::fabs(z), std::fabs(w)});
      if(!std::isfinite(magnitude) || magnitude == 0) return false;
      x /= magnitude; y /= magnitude; z /= magnitude; w /= magnitude;
      const double inverse = 1 / std::sqrt(x * x + y * y + z * z + w * w);
      x *= inverse; y *= inverse; z *= inverse; w *= inverse;
      return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && std::isfinite(w);
    }
    void capture() noexcept {
      for(uint16_t index = 0; index < world_.capacity(); ++index) {
        current_[index].has_2d = false;
        current_[index].has_3d = false;
      }
      world_.each<Transform2D>([&](Entity entity, const Transform2D &value) {
        auto &snapshot = current_[entity.index()];
        snapshot.entity = entity; snapshot.two_d = value; snapshot.has_2d = true;
      });
      world_.each<Transform3D>([&](Entity entity, const Transform3D &value) {
        auto &snapshot = current_[entity.index()];
        snapshot.entity = entity; snapshot.three_d = value; snapshot.has_3d = true;
        const auto *parent = world_.get<Parent3D>(entity);
        snapshot.parent = parent ? parent->parent : Entity{};
      });
    }

    World &world_;
    std::unique_ptr<Snapshot[]> previous_, current_;
  };
}
