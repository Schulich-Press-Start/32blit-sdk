// Prices the spatial-query work a 3D scene pays per fixed step: refreshing the collider table, the
// TriggerVolume3D overlap pass, a ray and a swept sphere, a CharacterController3D move and a
// CameraRig3D wall pull-in. Scene3D calls this same header-only maths, and the loops below mirror the
// scene's own passes - a table of measured volumes held end to end in memory, a pose stamp per collider
// so only what moved is measured, and one row of words per trigger - so the numbers transfer.
//
// Not a GoogleTest case: EXCLUDE_FROM_ALL, so a normal test run never spends time on it, and its output
// is numbers for a performance record rather than pass/fail.
#include "camera_rig_3d.hpp"
#include "capsule_move_3d.hpp"
#include "collider_query_3d.hpp"
#include "physics_3d_components.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
using namespace sdk;

struct Options {
  unsigned colliders = 64;
  unsigned triggers = 8;
  unsigned frames = 240;
  unsigned passes = 5;
  // How many of the level's colliders a step drags along: a character, a door, a moving platform. The
  // refresh walks the whole table either way, and measures only these.
  unsigned movers = 4;
  // Off by default. Setting it asks the queries to skip the compact bounds reject, which is the shape
  // the code had before that reject existed; it is here so a record can name what the reject bought
  // instead of leaving that cost unpriced.
  bool unbounded_queries = false;
};

struct Level {
  std::vector<ColliderVolume3D> volumes;
  std::vector<Affine3D> poses;
  // The pose each volume was measured from, as the scene stamps it.
  std::vector<Affine3D> stamps;
  std::vector<Collider3D> authored;
  // Slot -> the volume's world-aligned bounds, six floats held apart from the volumes themselves, so
  // the overlap pass rejects a collider that is nowhere near without touching the volume.
  std::vector<float> aabbs;
  // The overlap baseline Scene3D keeps: one row of 64-bit words per trigger, one bit per collider.
  std::vector<uint64_t> contacts;
  std::vector<uint32_t> trigger_masks;
  size_t words = 0;
};

Affine3D placed(float x, float y, float z) noexcept {
  Affine3D matrix;
  matrix.m[3] = x; matrix.m[7] = y; matrix.m[11] = z;
  return matrix;
}

// Whether two world poses are the same matrix, as the scene's refresh compares them.
bool same_affine(const Affine3D &a, const Affine3D &b) {
  for(size_t index = 0; index < a.m.size(); ++index) if(a.m[index] != b.m[index]) return false;
  return true;
}

// The scene's refresh_collider_bounds: walk the whole table, re-measure only the colliders whose world
// pose changed since they were last measured. `movers` are the ones a played level drags along.
void refresh_table(Level &level, unsigned movers) {
  for(size_t index = 0; index < level.authored.size(); ++index) {
    if(index >= movers) {
      if(same_affine(level.stamps[index], level.poses[index])) continue;
    }
    prepare_collider3d(level.authored[index], level.poses[index], nullptr, 0, level.volumes[index]);
    level.stamps[index] = level.poses[index];
    auto *bounds = &level.aabbs[index*6];
    bounds[0] = level.volumes[index].bounds_low.x; bounds[1] = level.volumes[index].bounds_low.y;
    bounds[2] = level.volumes[index].bounds_low.z; bounds[3] = level.volumes[index].bounds_high.x;
    bounds[4] = level.volumes[index].bounds_high.y; bounds[5] = level.volumes[index].bounds_high.z;
  }
}

// A level laid out the way a slice's rooms are: one floor, then wall-length boxes in a grid, in a mix
// of shapes so the box and non-box paths are both priced in the ratio a level uses them.
void build(Level &level, const Options &options) {
  const unsigned side = static_cast<unsigned>(std::ceil(std::sqrt(double(options.colliders))));
  level.authored.resize(options.colliders);
  level.poses.resize(options.colliders);
  level.volumes.resize(options.colliders);
  for(unsigned index = 0; index < options.colliders; ++index) {
    const unsigned column = index % side, row = index / side;
    Collider3D shape;
    if(index == 0) {
      shape.size_x = 80.0f; shape.size_y = 1.0f; shape.size_z = 80.0f;
    } else if(index % 16 == 1) {
      shape.shape = PhysicsShape3D::Sphere; shape.radius = .5f;
    } else if(index % 16 == 2) {
      shape.shape = PhysicsShape3D::Capsule; shape.radius = .4f; shape.half_height = .6f;
    } else {
      shape.size_x = 4.0f; shape.size_y = 3.0f; shape.size_z = .5f;
    }
    shape.category = index % 8;
    const float x = float(column) * 5.0f, z = float(row) * 5.0f;
    level.authored[index] = shape;
    level.poses[index] = placed(x, index == 0 ? -.5f : 1.5f, z);
  }
  level.words = (options.colliders + 63) / 64;
  level.contacts.assign(size_t(options.triggers) * level.words, 0);
  level.trigger_masks.assign(options.triggers, UINT32_MAX);
  level.stamps.resize(options.colliders);
  level.aabbs.assign(size_t(options.colliders)*6, NAN);
  // An all-NaN stamp cannot equal a real pose, so the first refresh measures the level once, the way
  // prepare does.
  for(auto &stamp:level.stamps) for(auto &value:stamp.m) value = NAN;
  refresh_table(level, 0);
}

// The overlap pass, walked as run_trigger_pass walks it. Returns how many overlap changes it reported.
unsigned overlap_pass(Level &level) {
  unsigned reported = 0;
  for(size_t slot = 0; slot < level.trigger_masks.size(); ++slot) {
    auto *contacts = &level.contacts[slot * level.words];
    const uint32_t mask = level.trigger_masks[slot];
    // Triggers spaced along the level, so some rows do meet some colliders: the pass has real work to
    // do rather than comparing empty words forever.
    const float at = float(slot % 8) * 5.0f;
    const Vec3D low{at - 1.0f, 0.0f, at - 1.0f}, high{at + 1.0f, 2.0f, at + 1.0f};
    for(size_t index = 0; index < level.volumes.size(); ++index) {
      auto &word = contacts[index / 64];
      const uint64_t bit = UINT64_C(1) << (index % 64);
      const auto *bounds = &level.aabbs[index*6];
      const bool near = bounds[0] <= high.x && bounds[3] >= low.x && bounds[1] <= high.y &&
        bounds[4] >= low.y && bounds[2] <= high.z && bounds[5] >= low.z;
      if(!near && !bool(word & bit)) continue;
      const auto &volume = level.volumes[index];
      const bool inside = near && volume.valid && (mask & (UINT32_C(1) << volume.category)) &&
        shape_overlaps_box3d(volume, low, high);
      if(inside == bool(word & bit)) continue;
      word = inside ? word | bit : word & ~bit;
      ++reported;
    }
  }
  return reported;
}

// The nearest-touch scan LevelQuery3D does for one query. `sink` keeps the answer live so the compiler
// cannot delete the maths being measured.
bool query(const Level &level, Vec3D origin, Vec3D direction, float distance, float radius,
           unsigned long long &sink, bool reject) {
  float best = -1.0f;
  ShapeContact3D found;
  // The same sweep the scene's LevelQuery3D does: reject on the compact bounds, then ask the shape.
  const Vec3D reach_low{origin.x - (distance + radius), origin.y - (distance + radius),
                        origin.z - (distance + radius)};
  const Vec3D reach_high{origin.x + (distance + radius), origin.y + (distance + radius),
                         origin.z + (distance + radius)};
  for(size_t index = 0; index < level.volumes.size(); ++index) {
    if(reject) {
      const auto *bounds = &level.aabbs[index*6];
      if(bounds[0] > reach_high.x || bounds[3] < reach_low.x || bounds[1] > reach_high.y ||
         bounds[4] < reach_low.y || bounds[2] > reach_high.z || bounds[5] < reach_low.z) continue;
    }
    const auto &volume = level.volumes[index];
    ShapeContact3D hit;
    if(!ray_collider3d(volume, origin, direction, distance, radius, hit)) continue;
    if(best < 0.0f || hit.distance < best) { best = hit.distance; found = hit; }
  }
  if(best < 0.0f) return false;
  sink += static_cast<unsigned long long>(found.distance * 1000.0f) +
          static_cast<unsigned long long>(std::fabs(found.normal.y) * 1000.0f);
  return true;
}

// One move's answer, kept alive so the loop does not pay for a fresh object per frame.
CapsuleStep3D step;

// One CharacterController3D move over the whole level.
bool move_character(const Level &level, const CapsuleRules3D &rules, unsigned long long &sink,
                    bool reject) {
  const auto sweep = [&](Vec3D centre, Vec3D direction, float distance, float radius, ShapeContact3D &contact) {
    float best = -1.0f;
    ShapeContact3D found;
    for(size_t index = 0; index < level.volumes.size(); ++index) {
      if(reject) {
        const auto *bounds = &level.aabbs[index*6];
        if(bounds[0] > centre.x + distance + radius || bounds[3] < centre.x - distance - radius ||
           bounds[1] > centre.y + distance + radius || bounds[4] < centre.y - distance - radius ||
           bounds[2] > centre.z + distance + radius || bounds[5] < centre.z - distance - radius) continue;
      }
      const auto &volume = level.volumes[index];
      ShapeContact3D hit;
      if(!ray_collider3d(volume, centre, direction, distance, radius, hit)) continue;
      if(best < 0.0f || hit.distance < best) { best = hit.distance; found = hit; }
    }
    if(best < 0.0f) return false;
    contact = found;
    return true;
  };
  const bool moved = move_capsule3d(rules, {0.0f, 3.0f, 0.0f}, {4.0f, -2.0f, 0.0f}, .1f, sweep, step);
  sink += static_cast<unsigned long long>(step.feet.y * 1000.0f);
  return moved;
}

unsigned long long median(std::vector<unsigned long long> values) {
  std::sort(values.begin(), values.end());
  return values[values.size() / 2];
}

template<class Clock>
unsigned long long elapsed_ns(typename Clock::time_point begin, typename Clock::time_point end) {
  return static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(end - begin).count());
}

using tick = std::chrono::steady_clock;

}

int main(int argc, char **argv) {
  Options options;
  for(int index = 1; index < argc; ++index) {
    const auto match = [&](const char *name, unsigned *field) {
      if(std::strncmp(argv[index], name, std::strlen(name)) != 0) return false;
      *field = static_cast<unsigned>(std::strtoul(argv[index] + std::strlen(name), nullptr, 10));
      return true;
    };
    if(match("--colliders=", &options.colliders)) continue;
    if(match("--triggers=", &options.triggers)) continue;
    if(match("--frames=", &options.frames)) continue;
    if(match("--passes=", &options.passes)) continue;
    if(match("--movers=", &options.movers)) continue;
    if(std::strcmp(argv[index], "--unbounded-queries") == 0) options.unbounded_queries = true;
    else { std::fprintf(stderr, "unknown argument %s\n", argv[index]); return 2; }
  }
  if(options.colliders < 1 || options.triggers > 64 || options.frames < 1 || options.passes < 1 ||
     options.movers > options.colliders) {
    std::fprintf(stderr, "need colliders>=1, movers<=colliders, triggers<=64, frames>=1, passes>=1\n");
    return 2;
  }
  Level level;
  build(level, options);
  CapsuleRules3D rules;
  rules.radius = .35f; rules.height = 1.6f; rules.step_height = .3f; rules.max_slope_cos = .7071068f;
  // The rig's wall test is the same nearest-touch scan, from the point it looks at, back along the view.
  CameraRig3D rig_view;
  rig_view.mode = CameraRigMode3D::ThirdPersonOrbit;
  rig_view.orbit_distance = 3.5f;

  std::printf("blit-spatial-query-bench colliders=%u triggers=%u movers=%u frames=%u passes=%u "
    "bounds_reject=%d\n", options.colliders, options.triggers, options.movers, options.frames,
    options.passes, int(!options.unbounded_queries));
  unsigned events = 0;
  unsigned long long sink = 0;
  const bool reject = !options.unbounded_queries;
  for(unsigned pass = 0; pass < options.passes; ++pass) {
    std::vector<unsigned long long> refresh, overlaps, rays, casts, capsule, rig;
    const auto pass_start = tick::now();
    for(unsigned frame = 0; frame < options.frames; ++frame) {
      // A step where the level moved: the first `movers` colliders are dragged along and everything
      // else stands still, which is the shape of a played level - a character, a door, a platform, in a
      // room of static geometry. The refresh walks the table either way.
      if(options.movers > 0) {
        for(size_t index = 0; index < options.movers; ++index) {
          auto &pose = level.poses[index];
          pose.m[11] += .02f;
          if(pose.m[11] > 200.0f) pose.m[11] = 0.0f;
        }
        const auto begin = tick::now();
        refresh_table(level, options.movers);
        refresh.push_back(elapsed_ns<tick>(begin, tick::now()));
      }
      auto begin = tick::now();
      events = overlap_pass(level);
      overlaps.push_back(elapsed_ns<tick>(begin, tick::now()));
      begin = tick::now();
      query(level, {0.0f, 1.5f, 0.0f}, {1.0f, 0.0f, 0.0f}, 200.0f, 0.0f, sink, !options.unbounded_queries);
      rays.push_back(elapsed_ns<tick>(begin, tick::now()));
      begin = tick::now();
      query(level, {0.0f, 1.5f, 0.0f}, {0.0f, -1.0f, 0.0f}, 3.0f, .35f, sink, !options.unbounded_queries);
      casts.push_back(elapsed_ns<tick>(begin, tick::now()));
      begin = tick::now();
      move_character(level, rules, sink, !options.unbounded_queries);
      capsule.push_back(elapsed_ns<tick>(begin, tick::now()));
      begin = tick::now();
      CameraRigPose3D pose;
      camera_rig_pose3d(rig_view, {0.0f, 0.0f, 0.0f},
        [&](Vec3D centre, Vec3D direction, float distance, float radius, ShapeContact3D &contact) {
          float best = -1.0f;
          ShapeContact3D found;
          for(size_t index = 0; index < level.volumes.size(); ++index) {
            if(reject) {
              const auto *bounds = &level.aabbs[index*6];
              if(bounds[0] > centre.x + distance + radius || bounds[3] < centre.x - distance - radius ||
                 bounds[1] > centre.y + distance + radius || bounds[4] < centre.y - distance - radius ||
                 bounds[2] > centre.z + distance + radius || bounds[5] < centre.z - distance - radius) continue;
            }
            const auto &volume = level.volumes[index];
            ShapeContact3D hit;
            if(!ray_collider3d(volume, centre, direction, distance, radius, hit)) continue;
            if(best < 0.0f || hit.distance < best) { best = hit.distance; found = hit; }
          }
          if(best < 0.0f) return false;
          contact = found;
          return true;
        }, pose);
      sink += static_cast<unsigned long long>(pose.eye.z * 1000.0f);
      rig.push_back(elapsed_ns<tick>(begin, tick::now()));
    }
    const double total = std::chrono::duration<double, std::micro>(tick::now() - pass_start).count();
    std::printf("pass=%u wall_median_us=%.3f refresh_med_us=%.3f overlap_med_us=%.3f ray_med_us=%.3f "
      "sphere_cast_med_us=%.3f capsule_med_us=%.3f rig_pull_in_med_us=%.3f events=%u sink=%llu\n",
      pass, total / options.frames,
      refresh.empty() ? 0.0 : double(median(refresh)) / 1000.0, double(median(overlaps)) / 1000.0,
      double(median(rays)) / 1000.0, double(median(casts)) / 1000.0, double(median(capsule)) / 1000.0,
      double(median(rig)) / 1000.0, events, sink);
  }
  return 0;
}
