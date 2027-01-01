#pragma once
#include "affine_3d.hpp"
#include "skeleton_3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

// A limp body for a skinned character: points at the joints, held together by distances, moved by
// gravity and stopped by planes (Verlet integration, after Jakobsen's "Advanced Character
// Physics"). Like skeleton_3d.hpp this knows nothing about files, scenes or the renderer: a caller
// hands it bone matrices, answers "what does this sphere touch", and gets one rigid motion per bone
// back. Every bone moves rigidly, so the skin can bend at a joint but never stretch.
//
// The body is chosen from the hierarchy and the bone lengths alone. Names are never read, so any
// two-legged or four-legged rig works: the hips are the first bone whose children do not all hang
// from one of them, and a shoulder or hip pair is two limbs of matching length.
//
// Everything is fixed-size and runs in float. Nothing allocates, and equal input gives equal output.

namespace sdk {
  /// @brief Most joints and bone tips one ragdoll simulates. Helper bones share a neighbour's point.
  inline constexpr unsigned ragdoll3d_max_particles = 48;
  /// @brief Most distance rules one ragdoll holds: bones, torso braces and joint limits together.
  inline constexpr unsigned ragdoll3d_max_links = 192;
  /// @brief Most surfaces one joint can rest against at once: a floor and a corner.
  inline constexpr unsigned ragdoll3d_max_contacts = 3;

  /// @brief What pushes a body as it starts to fall. The default only lets go.
  struct Ragdoll3DHit {
    /// @brief Velocity added to the whole body, in world units per second. The movement of the clip
    /// that was playing is already included; pass a walking character's own velocity here.
    Vec3D velocity{};
    /// @brief Velocity a hit adds at `impulse_point`, in world units per second.
    Vec3D impulse{};
    /// @brief World position of the hit. Only read when `impulse_radius` is above 0.
    Vec3D impulse_point{};
  };

  /// @brief A hit, and how the body falls and behaves on the ground.
  struct Ragdoll3DSettings : Ragdoll3DHit {
    /// @brief Distance over which the hit fades to nothing, in world units. 0 pushes every joint
    /// alike, which slides the body; a radius around the chest topples it instead.
    float impulse_radius = 0;
    /// @brief Downward acceleration in world units per second squared.
    float gravity = 9.81f;
    /// @brief Share of the speed lost per second in the air, 0 to 1 or more.
    float damping = 0.6f;
    /// @brief Coulomb friction against surfaces; 0 is ice.
    float friction = 0.7f;
    /// @brief Collision radius of every joint in world units, or 0 to use each bone's own girth.
    float radius = 0;
    /// @brief The body rests once no joint has moved faster than this for a third of a second, in
    /// world units per second.
    float rest_speed = 0.06f;
    /// @brief Seconds after which the body rests wherever it is, so one that falls out of the level
    /// or keeps being squeezed cannot cost time forever.
    float max_seconds = 8;
    /// @brief Collider categories the body lands on, one bit per Collider3D::category.
    uint32_t collision_mask = UINT32_MAX;
  };

  /// @brief The pose a ragdoll starts from. All matrices and points are in world space.
  struct Ragdoll3DPose {
    /// @brief The skeleton, each parent earlier than its child.
    const SkeletonBone3D *bones = nullptr;
    /// @brief Entries in `bones`, `world`, `previous`, `tips` and `girths`.
    size_t bone_count = 0;
    /// @brief Where each bone is now.
    const Affine3D *world = nullptr;
    /// @brief Where each bone was `seconds` ago, or null for a body that was standing still.
    const Affine3D *previous = nullptr;
    /// @brief Time between `previous` and `world`.
    float seconds = 0;
    /// @brief The far end of what each bone carries (a hand's fingertips, the top of a head), or
    /// null to guess from the bone before it. A tip on its own bone's origin means the bone carries
    /// nothing. Only end bones read it.
    const Vec3D *tips = nullptr;
    /// @brief Half-thickness of what each bone carries, or null to guess from the body's size.
    const float *girths = nullptr;
  };

  /// @brief A surface a sphere must stay in front of: its centre is clear when
  /// `dot(normal, centre) >= offset`.
  struct Ragdoll3DContact {
    /// @brief Unit normal pointing away from the surface.
    Vec3D normal{};
    /// @brief Plane offset along the normal, already moved out by the sphere's radius.
    float offset = 0;
  };

  namespace ragdoll3d_detail {
    inline Vec3D add(Vec3D a, Vec3D b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    inline Vec3D sub(Vec3D a, Vec3D b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    inline Vec3D mul(Vec3D a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
    inline float dot(Vec3D a, Vec3D b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
    inline Vec3D cross(Vec3D a, Vec3D b) noexcept {
      return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }
    inline float length(Vec3D a) noexcept { return std::sqrt(dot(a, a)); }
    inline float distance(Vec3D a, Vec3D b) noexcept { return length(sub(a, b)); }
    inline bool unit(Vec3D &a) noexcept {
      const float size = length(a);
      if(!(size > 1e-6f) || !std::isfinite(size)) return false;
      a = mul(a, 1.0f / size);
      return true;
    }
    inline Vec3D origin(const Affine3D &m) noexcept { return {m.m[3], m.m[7], m.m[11]}; }

    struct Quat {
      float x = 0, y = 0, z = 0, w = 1;
    };
    inline Quat multiply(Quat a, Quat b) noexcept {
      return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
              a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    }
    inline Quat conjugate(Quat q) noexcept { return {-q.x, -q.y, -q.z, q.w}; }
    inline Quat normalized(Quat q) noexcept {
      const float s = 1.0f / std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
      return {q.x * s, q.y * s, q.z * s, q.w * s};
    }
    inline Vec3D rotate(Quat q, Vec3D v) noexcept {
      const Vec3D axis{q.x, q.y, q.z};
      const Vec3D t = mul(cross(axis, v), 2.0f);
      return add(add(v, mul(t, q.w)), cross(axis, t));
    }
    // The shortest turn from one unit vector to another. It adds no twist about the bone, which is
    // what keeps a forearm from spinning while the arm swings.
    inline Quat arc(Vec3D from, Vec3D to) noexcept {
      const float w = 1.0f + dot(from, to);
      if(w < 1e-4f) {
        // Exactly opposite: every perpendicular axis is equally short, so take a fixed one.
        Vec3D axis = std::fabs(from.x) < 0.7f ? cross(from, {1, 0, 0}) : cross(from, {0, 1, 0});
        unit(axis);
        return {axis.x, axis.y, axis.z, 0};
      }
      const Vec3D axis = cross(from, to);
      return normalized({axis.x, axis.y, axis.z, w});
    }
    inline Quat from_axes(Vec3D x, Vec3D y, Vec3D z) noexcept {
      const float trace = x.x + y.y + z.z;
      if(trace > 0) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        return normalized({(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s});
      }
      if(x.x > y.y && x.x > z.z) {
        const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
        return normalized({0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s});
      }
      if(y.y > z.z) {
        const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
        return normalized({(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s});
      }
      const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
      return normalized({(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s});
    }
    // The frame three points span: across from left to right, and away from the base. Fails when
    // they are close to one line, where the third axis would spin freely.
    inline bool frame(Vec3D left, Vec3D right, Vec3D base, Quat &out, Vec3D *depth = nullptr) noexcept {
      Vec3D x = sub(right, left);
      if(!unit(x)) return false;
      Vec3D y = sub(mul(add(left, right), 0.5f), base);
      const float reach = length(y);
      y = sub(y, mul(x, dot(x, y)));
      if(!(length(y) > reach * 0.1f) || !unit(y)) return false;
      const Vec3D z = cross(x, y);
      if(depth) *depth = z;
      out = from_axes(x, y, z);
      return true;
    }
  }

  /// @brief One character's limp body, from the moment it is let go until it lies still.
  ///
  /// start() picks the joints and the rules that hold them together, step() moves them, and
  /// motion() turns them back into one rigid motion per bone. The object owns all of its storage
  /// (about 10 KB), so it can live in a pool.
  class RagdollBody3D {
  public:
    /// @brief Let a body go from a pose.
    /// Bones shorter than a few percent of the body share their parent's joint, so helper bones of
    /// no length are harmless.
    /// @param pose The pose and how it was moving.
    /// @param settings Push, gravity, friction and resting rules.
    /// @return false, leaving the body unusable, for a bad bone count or parent chain, non-finite
    /// input, or a skeleton with no length in it.
    bool start(const Ragdoll3DPose &pose, const Ragdoll3DSettings &settings) noexcept {
      particle_count_ = structure_count_ = link_count_ = hinge_count_ = 0;
      bone_count_ = 0;
      resting_ = true;
      settings_ = settings;
      if(!pose.bones || !pose.world || pose.bone_count == 0 || pose.bone_count > skeleton3d_max_bones) return false;
      if(!valid(settings)) return false;
      Builder build{pose};
      if(!build.plan()) return false;
      assemble(build);
      bone_count_ = uint8_t(pose.bone_count);
      hub_ = uint8_t(build.hub);
      age_ = still_ = 0;
      resting_ = false;
      return true;
    }

    /// @brief Advance the body by one fixed step. A resting body returns at once.
    ///
    /// `surfaces` answers three questions, and is only asked while the body moves:
    /// `begin(low, high)` announces the box the whole step stays inside, so a level can shortlist
    /// its colliders once; `touching(centre, radius, contacts, capacity)` returns how many surfaces
    /// a sphere overlaps and fills them in; `sweep(centre, move, radius, contact)` returns whether a
    /// sphere moving by `move` meets a surface, and the nearest one.
    /// @param seconds Step length; the same value every call.
    /// @param surfaces The level to land on.
    template<class Surfaces> void step(float seconds, Surfaces &&surfaces) noexcept {
      using namespace ragdoll3d_detail;
      if(resting_ || !(seconds > 0)) return;
      age_ += seconds;
      integrate(seconds);
      find_contacts(surfaces);
      aim_hinges();
      for(unsigned pass = 0; pass < solver_passes; ++pass) {
        // Joint limits are rarely touched, so they run on every second pass and always before the
        // bones, which then have the last word on length.
        if(pass & 1) {
          solve_links(structure_count_, link_count_);
          solve_hinges();
        }
        solve_links(0, structure_count_);
        solve_contacts();
      }
      const float fastest = settle() / seconds;
      still_ = fastest < settings_.rest_speed ? still_ + seconds : 0;
      if(still_ >= rest_seconds || age_ >= settings_.max_seconds) resting_ = true;
    }

    /// @brief The rigid world-space motion of every bone since start().
    /// Multiply it in front of the bone's starting world matrix, or in front of any matrix that
    /// ended in world space at start(), to place the bone now.
    /// @param output Receives one matrix per bone: a rotation and a translation, never a scale.
    /// @return false, leaving `output` alone, when start() has not succeeded.
    bool motion(Affine3D *output) const noexcept {
      using namespace ragdoll3d_detail;
      if(!bone_count_ || !output) return false;
      Quat turn[skeleton3d_max_bones];
      Vec3D shift[skeleton3d_max_bones];
      place_hub(turn[hub_], shift[hub_]);
      for(unsigned index = 0; index < bone_count_; ++index) {
        const auto &bone = bones_[index];
        if(index != hub_) {
          // Everything that does not hang from the hips (a motion root above them, a loose prop)
          // moves with the hips.
          const unsigned parent = bone.parent;
          turn[index] = turn[parent];
          const Vec3D joint = add(rotate(turn[parent], bone.origin), shift[parent]);
          turn_bone(bone, joint, turn[index]);
          shift[index] = sub(joint, rotate(turn[index], bone.origin));
        }
        write(turn[index], shift[index], output[index]);
      }
      return true;
    }

    /// @brief Whether the body has stopped moving. step() then does nothing, and motion() keeps
    /// returning the pose it came to rest in.
    /// @return true once at rest, and before start() has succeeded.
    bool resting() const noexcept { return resting_; }
    /// @brief Seconds simulated since start().
    /// @return The time; it stops when the body rests.
    float age() const noexcept { return age_; }
    /// @brief How many joints and tips the body has.
    /// @return The count, at most ragdoll3d_max_particles.
    unsigned particle_count() const noexcept { return particle_count_; }
    /// @brief World position of one joint.
    /// @param index Joint number below particle_count().
    /// @return The centre of its collision sphere.
    Vec3D particle(unsigned index) const noexcept { return position_[index]; }
    /// @brief Collision radius of one joint.
    /// @param index Joint number below particle_count().
    /// @return The radius in world units.
    float particle_radius(unsigned index) const noexcept { return radius_[index]; }

  private:
    using Vec = Vec3D;
    using Quat = ragdoll3d_detail::Quat;
    static constexpr uint8_t none = UINT8_MAX;
    static constexpr float unlimited = 1e9f;
    // Enough passes to hold a 22-bone body within a few percent during a hard landing.
    static constexpr unsigned solver_passes = 6;
    static constexpr float rest_seconds = 0.3f;
    // Nothing a level holds needs more than 20 units per second at the 10 ms step.
    static constexpr float max_step_move = 0.2f;
    // How close a surface has to be before the solver watches it: a neighbour can push a joint this
    // far within one step without the sweep having seen it coming.
    static constexpr float contact_margin = 0.04f;
    // A joint that starts inside a surface is lifted out at no more than this per step.
    static constexpr float max_recovery = 0.01f;

    enum class Turn : uint8_t { Ride, Aim, Frame };
    struct Bone {
      uint8_t parent = 0;
      Turn turn = Turn::Ride;
      // Aim: the point in `a`. Frame: left, right and base points.
      uint8_t a = none, b = none, c = none;
      Vec origin{};
      // Starting direction towards `a`; for hips with a frame, the centre of its three points.
      Vec aim{};
      Quat start{};
    };
    // Keep two points between two distances. Equal distances are a bone; a large `high` is a limit
    // that only pushes apart.
    struct Link {
      // Both distances are squared: solve_links() is where a step spends its time, and it compares
      // without a square root.
      float low2, high2;
      // 1 / (sum of the two inverse masses).
      float share;
      uint8_t a, b;
    };
    // A knee or an elbow: the lower limb may only fold to one side of the upper one.
    struct Hinge {
      uint8_t left, right, base;
      uint8_t upper, joint, lower;
      Quat start;
      Vec upper_start;
      Vec pole_start;
      Vec pole;
      float low;
      // Legs only: +1 or -1 picks the hip frame's depth axis that points behind the body, and the
      // thigh may not swing further that way than `reach`. 0 leaves the upper limb free.
      float behind = 0;
      float reach = 0;
      Vec back{};
    };
    struct Contact {
      Vec normal{};
      float offset = 0;
      float push = 0;
    };

    static bool finite(Vec v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
    static bool valid(const Ragdoll3DSettings &s) noexcept {
      return finite(s.velocity) && finite(s.impulse) && finite(s.impulse_point) && std::isfinite(s.gravity) &&
             s.impulse_radius >= 0 && s.damping >= 0 && s.friction >= 0 && s.radius >= 0 && std::isfinite(s.radius) &&
             s.rest_speed >= 0 && s.max_seconds > 0;
    }

    // Reads the skeleton once and decides what each bone is. Lives on the stack during start().
    struct Builder {
      const Ragdoll3DPose &pose;
      int count = 0;
      int hub = 0, chest = -1;
      int hips[2] = {-1, -1}, shoulders[2] = {-1, -1};
      float size = 0, shortest = 0;
      Vec at[skeleton3d_max_bones];
      // Rest pose of the same skeleton: joint limits are measured from it, because the pose at the
      // moment of death may be bent any way.
      Affine3D rest[skeleton3d_max_bones];
      bool inside[skeleton3d_max_bones] = {};
      bool kept[skeleton3d_max_bones] = {};
      bool dropped[skeleton3d_max_bones] = {};
      // The kept bone whose point this bone shares, and for a kept bone the kept one above it.
      int anchor[skeleton3d_max_bones];
      int up[skeleton3d_max_bones];
      // Length of everything from `up` outwards, in kept bones.
      float limb[skeleton3d_max_bones];

      explicit Builder(const Ragdoll3DPose &source) : pose(source) {}

      int parent(int bone) const noexcept { return pose.bones[bone].parent; }

      bool plan() noexcept {
        using namespace ragdoll3d_detail;
        count = int(pose.bone_count);
        for(int bone = 0; bone < count; ++bone) {
          if(parent(bone) < -1 || parent(bone) >= bone || !affine3d_invertible(pose.world[bone])) return false;
          at[bone] = origin(pose.world[bone]);
          const Affine3D local = affine3d(pose.bones[bone].rest);
          if(!affine3d_finite(local)) return false;
          rest[bone] = parent(bone) < 0 ? local : affine3d_multiply(rest[parent(bone)], local);
          if(!affine3d_finite(rest[bone])) return false;
        }
        find_hub();
        for(int bone = 0; bone < count; ++bone) {
          inside[bone] = bone == hub || (parent(bone) >= 0 && inside[parent(bone)]);
          if(inside[bone]) size = std::max(size, distance(at[bone], at[hub]));
        }
        if(!(size > 1e-4f)) return false;
        // Long enough to skip twist bones and a clavicle's own offset, short enough to keep a
        // stubby cartoon arm.
        shortest = size * 0.08f;
        do {
          select();
          find_torso();
        } while(drop_connectors());
        thin_spine();
        return true;
      }

      // Walk down from the root past the bones a body merely hangs from: a motion root on the
      // floor, a pelvis with the spine and both legs below one child. The hips are where the body's
      // length first splits.
      void find_hub() noexcept {
        float below[skeleton3d_max_bones] = {};
        for(int bone = count - 1; bone > 0; --bone)
          if(parent(bone) >= 0) below[parent(bone)] += below[bone] + ragdoll3d_detail::distance(at[bone], at[parent(bone)]);
        int root = 0;
        for(int bone = 0; bone < count; ++bone) if(parent(bone) < 0 && below[bone] > below[root]) root = bone;
        hub = root;
        for(int current = root;;) {
          int next = -1;
          float most = 0;
          for(int bone = current + 1; bone < count; ++bone) {
            if(parent(bone) != current) continue;
            const float reach = below[bone] + ragdoll3d_detail::distance(at[bone], at[current]);
            if(reach > most) { most = reach; next = bone; }
          }
          // A rig that never splits is a chain: it hangs from its root.
          if(next < 0) { hub = root; return; }
          if(most < below[current] * 0.85f) { hub = current; return; }
          current = next;
        }
      }

      void select() noexcept {
        using namespace ragdoll3d_detail;
        for(int bone = 0; bone < count; ++bone) { anchor[bone] = up[bone] = -1; limb[bone] = 0; kept[bone] = false; }
        for(int bone = hub; bone < count; ++bone) {
          if(!inside[bone]) continue;
          const int above = bone == hub ? -1 : anchor[parent(bone)];
          kept[bone] = bone == hub || (!dropped[bone] && distance(at[bone], at[above]) >= shortest);
          anchor[bone] = kept[bone] ? bone : above;
          up[bone] = above;
        }
        for(int bone = count - 1; bone > hub; --bone) {
          if(!kept[bone]) continue;
          limb[bone] += distance(at[bone], at[up[bone]]);
          limb[up[bone]] += limb[bone];
        }
      }

      // The two longest limbs of matching length that leave one bone.
      bool find_pair(int bone, int *pair) const noexcept {
        using namespace ragdoll3d_detail;
        float best = size * 0.25f;
        bool found = false;
        for(int a = bone + 1; a < count; ++a) {
          if(!kept[a] || up[a] != bone) continue;
          for(int b = a + 1; b < count; ++b) {
            if(!kept[b] || up[b] != bone) continue;
            const float la = distance(at[a], at[bone]), lb = distance(at[b], at[bone]);
            const float mismatch = std::fabs(limb[a] - limb[b]) / (limb[a] + limb[b]) + std::fabs(la - lb) / (la + lb);
            const float reach = std::min(limb[a], limb[b]);
            if(mismatch > 0.3f || reach <= best || distance(at[a], at[b]) < shortest) continue;
            best = reach;
            pair[0] = a;
            pair[1] = b;
            found = true;
          }
        }
        return found;
      }

      int longest_child(int bone, const int *skip) const noexcept {
        int best = -1;
        for(int child = bone + 1; child < count; ++child)
          if(kept[child] && up[child] == bone && child != skip[0] && child != skip[1] &&
             (best < 0 || limb[child] > limb[best])) best = child;
        return best;
      }

      // A collarbone long enough to count would pass for an upper arm, and the shoulder for an
      // elbow. It gives itself away by being much shorter than the bone after it.
      bool drop_connectors() noexcept {
        using namespace ragdoll3d_detail;
        bool changed = false;
        for(const int *pair : {hips, shoulders}) for(int side = 0; side < 2; ++side) {
          int next[2], last[2];
          const int bone = pair[side];
          if(bone < 0 || children(bone, next) != 1 || children(next[0], last) != 1) continue;
          if(distance(at[bone], at[next[0]]) >= distance(at[next[0]], at[last[0]]) * 0.7f) continue;
          dropped[bone] = changed = true;
        }
        return changed;
      }

      void find_torso() noexcept {
        hips[0] = hips[1] = shoulders[0] = shoulders[1] = chest = -1;
        find_pair(hub, hips);
        for(int bone = longest_child(hub, hips); bone >= 0; bone = longest_child(bone, shoulders))
          if(find_pair(bone, shoulders)) { chest = bone; return; }
      }

      // One joint between hips and chest bends a back well enough; four would make it a rope.
      void thin_spine() noexcept {
        using namespace ragdoll3d_detail;
        if(chest < 0) return;
        int middle = -1, between = 0;
        float best = unlimited;
        for(int bone = up[chest]; bone != hub; bone = up[bone]) {
          ++between;
          const float off = std::fabs(distance(at[bone], at[hub]) - distance(at[bone], at[chest]));
          if(off < best) { best = off; middle = bone; }
        }
        if(between < 2) return;
        for(int bone = up[chest]; bone != hub; bone = up[bone]) dropped[bone] = dropped[bone] || bone != middle;
        select();
      }

      bool torso(int bone) const noexcept { return bone == hub || bone == chest || on_spine(bone); }
      bool on_spine(int bone) const noexcept {
        if(chest < 0 || bone == chest || bone == hub) return false;
        for(int step = parent(chest); step != hub && step >= 0; step = parent(step)) if(step == bone) return true;
        return false;
      }
      // Whether a kept bone hangs from `bone` with no other kept bone in between.
      bool carries(int bone, int child) const noexcept {
        if(!kept[child] || child == bone) return false;
        for(int step = parent(child); step >= 0; step = parent(step)) {
          if(step == bone) return true;
          if(kept[step]) return false;
        }
        return false;
      }
      int children(int bone, int *first) const noexcept {
        int found = 0;
        for(int child = bone + 1; child < count; ++child)
          if(carries(bone, child)) { if(found < 2) first[found] = child; ++found; }
        return found;
      }
      // A point fixed to a bone, moved from the starting pose to the rest pose.
      Vec at_rest(int bone, Vec world) const noexcept {
        Affine3D inverse;
        if(!affine3d_inverse(pose.world[bone], inverse)) return world;
        return affine3d_point(rest[bone], affine3d_point(inverse, world));
      }
      Vec rest_at(int bone) const noexcept { return ragdoll3d_detail::origin(rest[bone]); }
    };

    bool add_link(unsigned a, unsigned b, float low, float high) noexcept {
      if(a == b || link_count_ == ragdoll3d_max_links) return false;
      for(unsigned index = 0; index < link_count_; ++index) {
        auto &link = links_[index];
        if(!((link.a == a && link.b == b) || (link.a == b && link.b == a))) continue;
        // Two rules for one pair: keep the tighter of each. A fixed bone stays fixed.
        if(link.low2 == link.high2) return true;
        link.low2 = std::max(link.low2, low * low);
        link.high2 = std::max(link.low2, std::min(link.high2, high * high));
        return true;
      }
      links_[link_count_++] = {low * low, high * high, 1.0f / (inverse_mass_[a] + inverse_mass_[b]), uint8_t(a), uint8_t(b)};
      return true;
    }
    void add_bone(unsigned a, unsigned b) noexcept {
      const float length = ragdoll3d_detail::distance(position_[a], position_[b]);
      add_link(a, b, length, length);
    }
    // Keep the angle at `b` between two limits by limiting the distance across it. The pose the
    // body starts in is always allowed, so letting go never snaps a joint.
    void limit_angle(unsigned a, unsigned b, unsigned c, float low_degrees, float high_degrees) noexcept {
      using namespace ragdoll3d_detail;
      constexpr float radians = 0.0174532925f;
      const float first = distance(position_[a], position_[b]), second = distance(position_[b], position_[c]);
      const float now = distance(position_[a], position_[c]);
      const auto across = [&](float degrees) {
        const float squared = first * first + second * second - 2 * first * second * std::cos(degrees * radians);
        return std::sqrt(std::max(squared, 0.0f));
      };
      const float low = std::min(now, across(std::max(low_degrees, 0.0f)));
      const float high = high_degrees >= 175 ? unlimited : std::max(now, across(high_degrees));
      add_link(a, c, low, high);
    }
    static float angle(Vec a, Vec b, Vec c) noexcept {
      using namespace ragdoll3d_detail;
      Vec first = sub(a, b), second = sub(c, b);
      if(!unit(first) || !unit(second)) return 180;
      return std::acos(std::max(-1.0f, std::min(1.0f, dot(first, second)))) * 57.2957795f;
    }

    void assemble(const Builder &build) noexcept {
      using namespace ragdoll3d_detail;
      const auto &pose = build.pose;
      const int count = build.count;
      uint8_t point[skeleton3d_max_bones], tip[skeleton3d_max_bones];
      // The bone that placed each point, and the same point in the rest pose.
      int owner[ragdoll3d_max_particles];
      Vec rest_point[ragdoll3d_max_particles];
      Affine3D since[skeleton3d_max_bones];
      const bool moving = pose.previous && pose.seconds > 0;
      for(int bone = 0; bone < count; ++bone) {
        point[bone] = tip[bone] = none;
        Affine3D inverse;
        if(moving && affine3d_inverse(pose.world[bone], inverse)) since[bone] = affine3d_multiply(pose.previous[bone], inverse);
      }
      const auto add_point = [&](int bone, Vec world, float mass) {
        const auto index = particle_count_++;
        owner[index] = bone;
        rest_point[index] = build.at_rest(bone, world);
        position_[index] = world;
        previous_[index] = moving ? affine3d_point(since[bone], world) : world;
        inverse_mass_[index] = 1.0f / mass;
        // The trunk grips and the limbs slide out from under it: with equal friction a body can
        // come to rest propped up on its own feet.
        grip_[index] = mass > 2 ? 1.0f : 0.35f;
        radius_[index] = 0;
        return uint8_t(index);
      };
      for(int bone = build.hub; bone < count; ++bone)
        if(build.kept[bone]) {
          const bool heavy = build.torso(bone) || bone == build.hips[0] || bone == build.hips[1];
          point[bone] = add_point(bone, build.at[bone], heavy ? 2.5f : 1.0f);
        }
      for(int bone = build.hub; bone < count; ++bone) {
        if(!build.inside[bone] || particle_count_ == ragdoll3d_max_particles || !needs_tip(build, bone, tip)) continue;
        Vec end;
        if(find_tip(build, bone, end)) tip[bone] = add_point(bone, end, 0.8f);
      }
      const auto shared = [&](int bone) { return point[build.anchor[bone]]; };

      // Sphere sizes: a joint is as thick as the thickest bone that turns about it, and the far end
      // of a bone a little slimmer.
      for(int bone = build.hub; bone < count; ++bone) {
        if(!build.inside[bone]) continue;
        const float girth = pose.girths ? pose.girths[bone] : build.size * (build.torso(bone) ? 0.09f : 0.05f);
        const auto widen = [&](uint8_t index, float value) { radius_[index] = std::max(radius_[index], value); };
        widen(shared(bone), girth);
        if(tip[bone] != none) widen(tip[bone], girth * 0.6f);
        for(int child = bone + 1; child < count; ++child)
          if(build.carries(bone, child) && !build.torso(bone)) widen(point[child], girth * 0.6f);
      }
      for(unsigned index = 0; index < particle_count_; ++index)
        radius_[index] = settings_.radius > 0 ? settings_.radius
                         : std::max(build.size * 0.025f, std::min(radius_[index], build.size * 0.16f));

      // Bones first: they are the rules every solver pass applies.
      for(int bone = build.hub + 1; bone < count; ++bone)
        if(build.kept[bone]) add_bone(point[build.up[bone]], point[bone]);
      for(int bone = build.hub; bone < count; ++bone) if(tip[bone] != none) add_bone(shared(bone), tip[bone]);

      const int spine = build.chest < 0 ? build.longest_child(build.hub, build.hips) : first_spine(build);
      const int hub = build.hub, chest = build.chest;
      const bool has_hips = build.hips[0] >= 0;
      const auto box = [&](int a, int b, int c, int d) {
        const int corner[4] = {a, b, c, d};
        for(int i = 0; i < 4; ++i) for(int j = i + 1; j < 4; ++j)
          if(corner[i] >= 0 && corner[j] >= 0) add_bone(point[corner[i]], point[corner[j]]);
      };
      if(has_hips) box(hub, build.hips[0], build.hips[1], spine);
      if(chest >= 0) box(chest, build.shoulders[0], build.shoulders[1], build.up[chest]);
      // Whatever else is jointed straight to the hips or the chest (a neck, a tail) keeps its place
      // on them: the skin there is rigid, so its joint must be too.
      const auto seat = [&](int bone, const int *pair, int base) {
        for(int child = bone + 1; pair[0] >= 0 && child < count; ++child) {
          if(!build.kept[child] || build.parent(child) != bone) continue;
          for(const int corner : {pair[0], pair[1], base}) if(corner >= 0) add_bone(point[corner], point[child]);
        }
      };
      seat(hub, build.hips, spine);
      if(chest >= 0) seat(chest, build.shoulders, build.up[chest]);
      // A bone that is not part of the back but carries several others (a head with two ears, a
      // palm with fingers) keeps its shape too.
      for(int bone = hub + 1; bone < count; ++bone) {
        if(!build.inside[bone] || build.torso(bone)) continue;
        int first[2];
        if(build.children(bone, first) < 2) continue;
        int last = first[0];
        for(int child = first[0] + 1; child < count; ++child) {
          if(!build.carries(bone, child)) continue;
          add_bone(point[first[0]], point[child]);
          add_bone(point[last], point[child]);
          last = child;
        }
      }
      structure_count_ = link_count_;
      back_[0] = none;
      if(has_hips && chest >= 0) {
        const int part[4] = {hub, chest, build.shoulders[0], build.shoulders[1]};
        for(int entry = 0; entry < 4; ++entry) back_[entry] = point[part[entry]];
      }

      if(has_hips && chest >= 0) {
        for(const int hip : build.hips) for(const int shoulder : build.shoulders) {
          const float length = distance(build.at[hip], build.at[shoulder]);
          add_link(point[hip], point[shoulder], length * 0.92f, length * 1.06f);
        }
        const float back = distance(build.at[hub], build.at[chest]);
        add_link(point[hub], point[chest], back * 0.94f, back * 1.05f);
      }
      const auto member = [](const int *pair, int bone) { return bone >= 0 && (pair[0] == bone || pair[1] == bone); };
      for(unsigned c = 0; c < particle_count_; ++c) {
        const int bone = owner[c];
        const bool is_tip = point[bone] != c;
        if(!is_tip && bone == hub) continue;
        const int joint = is_tip ? build.anchor[bone] : build.up[bone];
        if(joint == hub || (joint != chest && build.torso(joint)) || (joint == chest && member(build.shoulders, bone))) continue;
        const unsigned b = point[joint], a = point[build.up[joint]];
        if(member(build.hips, joint)) {
          limit_angle(a, b, c, 65, 160);
          if(chest >= 0) limit_angle(point[chest], b, c, 80, 180);
        } else if(member(build.shoulders, joint)) {
          limit_angle(a, b, c, 60, 180);
        } else if(member(build.hips, build.up[joint]) || member(build.shoulders, build.up[joint])) {
          // A knee or an elbow folds until the limb meets itself; which way is the hinge's job.
          limit_angle(a, b, c, 55, 180);
        } else {
          const float rest = angle(rest_point[a], rest_point[b], rest_point[c]);
          limit_angle(a, b, c, rest - 45, rest + 45);
        }
      }
      add_hinges(build, point, tip, rest_point);
      keep_limbs_out(build, point, owner);
      plan_bones(build, point, tip);
      launch(pose.seconds);
    }

    static int first_spine(const Builder &build) noexcept {
      int bone = build.chest;
      while(build.up[bone] != build.hub) bone = build.up[bone];
      return bone;
    }

    // An end bone gets a far point to aim at. A short end bone that shares its parent's joint only
    // counts when it sits on the back, which is what a head on a short neck looks like; anywhere
    // else it is a twist or attachment helper and rides its parent.
    static bool needs_tip(const Builder &build, int bone, const uint8_t *tip) noexcept {
      int first[2];
      if(build.torso(bone) || build.children(bone, first) > 0) return false;
      if(build.kept[bone]) return true;
      if(!build.torso(build.anchor[bone])) return false;
      for(int step = build.parent(bone); !build.torso(step); step = build.parent(step))
        if(tip[step] != none || build.children(step, first) > 0) return false;
      return true;
    }
    static bool find_tip(const Builder &build, int bone, Vec &end) noexcept {
      using namespace ragdoll3d_detail;
      const Vec from = build.at[bone];
      if(build.pose.tips) {
        end = build.pose.tips[bone];
        return finite(end) && distance(end, from) >= build.shortest;
      }
      const int above = build.up[bone];
      if(above < 0) return false;
      Vec direction = sub(from, build.at[above]);
      const float reach = length(direction);
      if(!(reach > build.shortest * 0.25f) || !unit(direction)) return false;
      end = add(from, mul(direction, std::max(reach * 0.5f, build.size * 0.15f)));
      return true;
    }

    // Find which way each knee and elbow folds: from the bend the rig was modelled with, else from
    // the foot (a leg folds away from its toes), else from the pose the body died in.
    void add_hinges(const Builder &build, const uint8_t *point, const uint8_t *tip, const Vec *rest_point) noexcept {
      using namespace ragdoll3d_detail;
      const auto bend = [](Vec a, Vec b, Vec c, float least, Vec &side) {
        Vec upper = sub(b, a), lower = sub(c, b);
        if(!unit(upper) || !unit(lower)) return false;
        side = sub(lower, mul(upper, dot(upper, lower)));
        return length(side) >= least && unit(side);
      };
      for(const int *pair : {build.hips, build.shoulders}) {
        const bool hips = pair == build.hips;
        for(int side = 0; side < 2; ++side) {
          const int upper = pair[side];
          int next[2], last[2];
          if(upper < 0 || build.children(upper, next) != 1) continue;
          const int joint = next[0];
          const int below = build.children(joint, last);
          if(below > 1) continue;
          const uint8_t a = point[upper], b = point[joint], c = below ? point[last[0]] : tip[joint];
          if(c == none) continue;
          Vec pole;
          const uint8_t toe = below ? tip[last[0]] : none;
          const float foot = toe == none ? 180 : angle(rest_point[b], rest_point[c], rest_point[toe]);
          bool known = bend(rest_point[a], rest_point[b], rest_point[c], 0.1f, pole);
          if(!known && foot < 135) {
            Vec toes = sub(rest_point[c], rest_point[toe]), shin = sub(rest_point[c], rest_point[b]);
            known = unit(shin);
            pole = sub(toes, mul(shin, dot(toes, shin)));
            known = known && unit(pole);
          }
          // Which side of the hips is behind, read off the rest pose: the side the legs fold to.
          float behind = 0;
          if(known && hips) {
            Quat ignored;
            Vec depth;
            if(frame(rest_point[point[pair[0]]], rest_point[point[pair[1]]], rest_point[base_point(build, point, true)],
                     ignored, &depth)) {
              const float facing = dot(depth, pole);
              // A four-legged body folds its legs along the spine instead; it gets no such limit.
              if(std::fabs(facing) > 0.7f) behind = facing > 0 ? 1.0f : -1.0f;
            }
          }
          if(known) {
            // Carried from the rest pose to the starting pose by the upper bone itself.
            Affine3D inverse;
            if(!affine3d_inverse(build.rest[upper], inverse)) continue;
            pole = affine3d_vector(build.pose.world[upper], affine3d_vector(inverse, pole));
            Vec along = sub(position_[b], position_[a]);
            if(!unit(along)) continue;
            pole = sub(pole, mul(along, dot(along, pole)));
            known = unit(pole);
          }
          if(!known && !bend(position_[a], position_[b], position_[c], 0.17f, pole)) continue;
          Hinge hinge;
          hinge.left = point[pair[0]];
          hinge.right = point[pair[1]];
          hinge.base = base_point(build, point, hips);
          hinge.upper = a;
          hinge.joint = b;
          hinge.lower = c;
          Vec depth;
          if(!frame(position_[hinge.left], position_[hinge.right], position_[hinge.base], hinge.start, &depth)) continue;
          hinge.upper_start = sub(position_[b], position_[a]);
          if(!unit(hinge.upper_start)) continue;
          hinge.pole_start = pole;
          const Vec lower = sub(position_[c], position_[b]);
          // A limb may straighten and pass a few degrees beyond, no more.
          hinge.low = std::min(dot(lower, pole), -0.05f * length(lower));
          hinge.behind = behind;
          const Vec thigh = sub(position_[b], position_[a]);
          // About 17 degrees behind straight, or wherever the last stride left it.
          hinge.reach = std::max(dot(thigh, mul(depth, behind)), 0.3f * length(thigh));
          hinges_[hinge_count_++] = hinge;
        }
      }
    }

    static uint8_t base_point(const Builder &build, const uint8_t *point, bool hips) noexcept {
      if(!hips) return point[build.up[build.chest]];
      const int spine = build.chest >= 0 ? first_spine(build) : build.longest_child(build.hub, build.hips);
      return point[spine >= 0 ? spine : build.hub];
    }

    // Knees, elbows, hands and feet stay outside the back and the head, and the knees apart.
    void keep_limbs_out(const Builder &build, const uint8_t *point, const int *owner) noexcept {
      using namespace ragdoll3d_detail;
      const auto core = [&](unsigned index) {
        const int bone = owner[index];
        if(build.torso(bone)) return true;
        if(build.chest < 0 || bone == build.shoulders[0] || bone == build.shoulders[1]) return false;
        // The neck and the head: whatever leaves the chest and is not an arm, and where it ends.
        if(point[bone] == index) return build.up[bone] == build.chest;
        const int joint = build.anchor[bone];
        return joint == build.chest || (build.up[joint] == build.chest && joint != build.shoulders[0] && joint != build.shoulders[1]);
      };
      const auto limb = [&](unsigned index) {
        int bone = owner[index];
        const bool root = point[bone] == index;
        for(int step = bone; step > build.hub; step = build.up[step])
          for(const int *pair : {build.hips, build.shoulders})
            if(step == pair[0] || step == pair[1]) return !(root && step == bone);
        return false;
      };
      for(unsigned a = 0; a < particle_count_; ++a) {
        if(!limb(a)) continue;
        for(unsigned b = 0; b < particle_count_; ++b) {
          if(!core(b)) continue;
          const float now = distance(position_[a], position_[b]);
          add_link(a, b, std::min(now, (radius_[a] + radius_[b]) * 0.9f), unlimited);
        }
      }
      if(build.hips[0] >= 0) {
        int left[2], right[2];
        if(build.children(build.hips[0], left) == 1 && build.children(build.hips[1], right) == 1) {
          const unsigned a = point[left[0]], b = point[right[0]];
          const float apart = distance(build.at[build.hips[0]], build.at[build.hips[1]]) * 0.6f;
          add_link(a, b, std::min(distance(position_[a], position_[b]), apart), unlimited);
        }
      }
    }

    void plan_bones(const Builder &build, const uint8_t *point, const uint8_t *tip) noexcept {
      using namespace ragdoll3d_detail;
      for(int index = 0; index < build.count; ++index) {
        Bone bone;
        bone.origin = build.at[index];
        bone.parent = uint8_t(build.inside[index] && index != build.hub ? build.parent(index) : build.hub);
        const auto use_frame = [&](uint8_t a, uint8_t b, uint8_t c) {
          if(!frame(position_[a], position_[b], position_[c], bone.start)) return false;
          bone.turn = Turn::Frame;
          bone.a = a;
          bone.b = b;
          bone.c = c;
          return true;
        };
        const auto use_aim = [&](uint8_t target) {
          if(target == none) return;
          bone.aim = sub(position_[target], bone.origin);
          // Too short to give a direction: the bone rides its parent.
          if(length(bone.aim) < build.shortest * 0.5f || !unit(bone.aim)) return;
          bone.turn = Turn::Aim;
          bone.a = target;
        };
        if(build.inside[index]) {
          int first[2];
          const int children = build.children(index, first);
          bool placed = false;
          if(index == build.hub && build.hips[0] >= 0)
            placed = use_frame(point[build.hips[0]], point[build.hips[1]], base_point(build, point, true)) ||
                     use_frame(point[build.hips[0]], point[build.hips[1]], point[build.hub]);
          else if(index == build.chest)
            placed = use_frame(point[build.shoulders[0]], point[build.shoulders[1]], base_point(build, point, false));
          else if(build.on_spine(index)) {
            int next = build.chest;
            while(!build.carries(index, next)) next = build.up[next];
            use_aim(point[next]);
            placed = true;
          } else if(children >= 2)
            placed = use_frame(point[first[0]], point[first[1]], point[build.anchor[index]]);
          if(!placed) use_aim(children ? point[first[0]] : tip[index]);
          if(index == build.hub && bone.turn == Turn::Frame)
            bone.aim = mul(add(add(position_[bone.a], position_[bone.b]), position_[bone.c]), 1.0f / 3.0f);
        }
        bones_[index] = bone;
      }
    }

    void launch(float seconds) noexcept {
      using namespace ragdoll3d_detail;
      // previous_ holds velocities until the first step() says how long a step is.
      for(unsigned index = 0; index < particle_count_; ++index) {
        Vec velocity{};
        if(seconds > 0) velocity = mul(sub(position_[index], previous_[index]), 1.0f / seconds);
        // A clip may jump between two keys, and a strike moves a hand faster than a limp arm should
        // carry on.
        const float speed = length(velocity);
        constexpr float fastest = 3;
        if(speed > fastest) velocity = mul(velocity, fastest / speed);
        float share = 1;
        if(settings_.impulse_radius > 0)
          share = std::max(0.0f, 1.0f - distance(position_[index], settings_.impulse_point) / settings_.impulse_radius);
        velocity = add(velocity, add(settings_.velocity, mul(settings_.impulse, share)));
        previous_[index] = velocity;
      }
      launching_ = true;
    }

    void integrate(float seconds) noexcept {
      using namespace ragdoll3d_detail;
      if(launching_) {
        for(unsigned index = 0; index < particle_count_; ++index)
          previous_[index] = sub(position_[index], mul(previous_[index], seconds));
        launching_ = false;
      }
      // A body on the ground is not elastic: it loses its last wobble faster than it does in the air,
      // and once it has had time to fall over, whatever still moves is a wobble.
      const float loss = settings_.damping + (grounded_ ? 2.5f + std::max(0.0f, age_ - 1.5f) * 3.0f : 0.0f);
      const float keep = std::max(0.0f, 1.0f - loss * seconds);
      const float fall = settings_.gravity * seconds * seconds;
      for(unsigned index = 0; index < particle_count_; ++index) {
        Vec move = mul(sub(position_[index], previous_[index]), keep);
        move.y -= fall;
        const float far = dot(move, move);
        if(far > max_step_move * max_step_move) move = mul(move, max_step_move / std::sqrt(far));
        previous_[index] = position_[index];
        position_[index] = add(position_[index], move);
      }
      tip_over(fall);
    }

    // A stiff back can balance on the hips, and a dead body that sits up looks alive. Once it is on
    // the ground the chest is drawn the way it already leans, until it lies down.
    void tip_over(float fall) noexcept {
      using namespace ragdoll3d_detail;
      if(!grounded_ || back_[0] == none) return;
      const Vec back = sub(previous_[back_[1]], previous_[back_[0]]);
      const float upright = back.y / std::max(length(back), 1e-6f);
      if(upright < 0.3f) return;
      Vec lean{back.x, 0, back.z};
      if(length(lean) < 0.05f * back.y) lean = {settings_.impulse.x, 0, settings_.impulse.z};
      if(!unit(lean)) lean = {1, 0, 0};
      for(unsigned entry = 1; entry < 4; ++entry)
        position_[back_[entry]] = add(position_[back_[entry]], mul(lean, fall * upright * 0.6f));
    }

    template<class Surfaces> void find_contacts(Surfaces &&surfaces) noexcept {
      using namespace ragdoll3d_detail;
      Vec low = position_[0], high = position_[0];
      float widest = 0;
      for(unsigned index = 0; index < particle_count_; ++index) {
        for(const Vec &at : {position_[index], previous_[index]}) {
          low = {std::min(low.x, at.x), std::min(low.y, at.y), std::min(low.z, at.z)};
          high = {std::max(high.x, at.x), std::max(high.y, at.y), std::max(high.z, at.z)};
        }
        widest = std::max(widest, radius_[index]);
      }
      const float reach = widest + contact_margin;
      surfaces.begin(sub(low, {reach, reach, reach}), add(high, {reach, reach, reach}));
      for(unsigned index = 0; index < particle_count_; ++index) {
        Ragdoll3DContact found[ragdoll3d_max_contacts];
        const Vec from = previous_[index];
        unsigned count = surfaces.touching(from, radius_[index] + contact_margin, found, ragdoll3d_max_contacts);
        Vec move = sub(position_[index], from);
        for(unsigned entry = 0; entry < count; ++entry) {
          found[entry].offset -= contact_margin;
          // What is left of the move slides along the surfaces already known, so a body sliding
          // over two floor tiles does not trip on the edge between them.
          const float into = dot(found[entry].normal, add(from, move)) - found[entry].offset;
          if(into < 0) move = sub(move, mul(found[entry].normal, into));
        }
        if(count < ragdoll3d_max_contacts && dot(move, move) > contact_margin * contact_margin * 0.25f &&
           surfaces.sweep(from, move, radius_[index], found[count])) ++count;
        contact_count_[index] = uint8_t(count);
        for(unsigned entry = 0; entry < count; ++entry) {
          auto &contact = contacts_[index][entry];
          contact.normal = found[entry].normal;
          contact.offset = std::min(found[entry].offset, dot(contact.normal, from) + max_recovery);
          contact.push = 0;
        }
      }
    }

    void solve_links(unsigned first, unsigned last) noexcept {
      using namespace ragdoll3d_detail;
      for(unsigned index = first; index < last; ++index) {
        const Link &link = links_[index];
        Vec &a = position_[link.a], &b = position_[link.b];
        const Vec across = sub(b, a);
        const float squared = dot(across, across);
        float target;
        if(squared < link.low2) target = link.low2;
        else if(squared > link.high2) target = link.high2;
        else continue;
        // The square root's first-order expansion around the wanted length. Bones are always close
        // to it, and further away this corrects too little rather than too much.
        const float share = link.share * (1.0f - 2.0f * target / (squared + target));
        a = add(a, mul(across, share * inverse_mass_[link.a]));
        b = sub(b, mul(across, share * inverse_mass_[link.b]));
      }
    }

    // The side a limb folds to follows the torso and the upper limb. It turns little within one
    // step, so it is worked out once and not in every pass.
    void aim_hinges() noexcept {
      using namespace ragdoll3d_detail;
      for(unsigned index = 0; index < hinge_count_; ++index) {
        auto &hinge = hinges_[index];
        Quat now;
        Vec upper = sub(previous_[hinge.joint], previous_[hinge.upper]);
        Vec depth;
        if(!frame(previous_[hinge.left], previous_[hinge.right], previous_[hinge.base], now, &depth) || !unit(upper)) {
          hinge.pole = hinge.back = {};
          continue;
        }
        hinge.back = mul(depth, hinge.behind);
        const Quat turn = multiply(now, conjugate(hinge.start));
        hinge.pole = rotate(arc(rotate(turn, hinge.upper_start), upper), rotate(turn, hinge.pole_start));
      }
    }
    void solve_hinges() noexcept {
      using namespace ragdoll3d_detail;
      for(unsigned index = 0; index < hinge_count_; ++index) {
        const auto &hinge = hinges_[index];
        Vec &joint = position_[hinge.joint], &lower = position_[hinge.lower];
        Vec &upper = position_[hinge.upper];
        const float past = dot(sub(joint, upper), hinge.back) - hinge.reach;
        if(past > 0) {
          const float wj = inverse_mass_[hinge.joint], wu = inverse_mass_[hinge.upper];
          const float share = past / (wj + wu);
          joint = sub(joint, mul(hinge.back, share * wj));
          upper = add(upper, mul(hinge.back, share * wu));
        }
        const float off = dot(sub(lower, joint), hinge.pole) - hinge.low;
        if(off >= 0) continue;
        const float wa = inverse_mass_[hinge.joint], wb = inverse_mass_[hinge.lower];
        const float share = off / (wa + wb);
        joint = add(joint, mul(hinge.pole, share * wa));
        lower = sub(lower, mul(hinge.pole, share * wb));
      }
    }

    void solve_contacts() noexcept {
      using namespace ragdoll3d_detail;
      for(unsigned index = 0; index < particle_count_; ++index)
        for(unsigned entry = 0; entry < contact_count_[index]; ++entry) {
          auto &contact = contacts_[index][entry];
          const float off = contact.offset - dot(contact.normal, position_[index]);
          if(off <= 0) continue;
          position_[index] = add(position_[index], mul(contact.normal, off));
          contact.push += off;
        }
    }

    // Turn contact into friction and remove any bounce, then report the longest move of the step.
    float settle() noexcept {
      using namespace ragdoll3d_detail;
      float longest = 0;
      unsigned touching = 0;
      for(unsigned index = 0; index < particle_count_; ++index) {
        Vec move = sub(position_[index], previous_[index]);
        for(unsigned entry = 0; entry < contact_count_[index]; ++entry) {
          const auto &contact = contacts_[index][entry];
          if(contact.push <= 0) continue;
          ++touching;
          const float along = dot(move, contact.normal);
          Vec slide = sub(move, mul(contact.normal, along));
          const float speed = length(slide), grip = settings_.friction * grip_[index] * contact.push;
          slide = speed > grip ? mul(slide, 1.0f - grip / speed) : Vec{};
          move = add(slide, mul(contact.normal, std::min(along, 0.0f)));
        }
        previous_[index] = sub(position_[index], move);
        longest = std::max(longest, dot(move, move));
      }
      grounded_ = touching >= 3;
      return std::sqrt(longest);
    }

    void place_hub(Quat &turn, Vec &shift) const noexcept {
      using namespace ragdoll3d_detail;
      const auto &bone = bones_[hub_];
      turn = {};
      Vec joint = position_[0];
      if(bone.turn == Turn::Frame) {
        turn_bone(bone, joint, turn);
        // The hips sit where all three of their points agree, not where one of them happens to be.
        const Vec now = mul(add(add(position_[bone.a], position_[bone.b]), position_[bone.c]), 1.0f / 3.0f);
        shift = sub(now, rotate(turn, bone.aim));
        return;
      }
      turn_bone(bone, joint, turn);
      shift = sub(joint, rotate(turn, bone.origin));
    }

    void turn_bone(const Bone &bone, Vec joint, Quat &turn) const noexcept {
      using namespace ragdoll3d_detail;
      if(bone.turn == Turn::Aim) {
        Vec to = sub(position_[bone.a], joint);
        if(unit(to)) turn = normalized(multiply(arc(rotate(turn, bone.aim), to), turn));
      } else if(bone.turn == Turn::Frame) {
        Quat now;
        if(frame(position_[bone.a], position_[bone.b], position_[bone.c], now))
          turn = normalized(multiply(now, conjugate(bone.start)));
      }
    }

    static void write(Quat q, Vec shift, Affine3D &out) noexcept {
      const float x2 = q.x * 2, y2 = q.y * 2, z2 = q.z * 2;
      const float xx = q.x * x2, yy = q.y * y2, zz = q.z * z2, xy = q.x * y2, xz = q.x * z2, yz = q.y * z2;
      const float wx = q.w * x2, wy = q.w * y2, wz = q.w * z2;
      out.m = {1 - (yy + zz), xy - wz, xz + wy, shift.x, xy + wz, 1 - (xx + zz), yz - wx, shift.y,
               xz - wy, yz + wx, 1 - (xx + yy), shift.z};
    }

    Ragdoll3DSettings settings_{};
    Vec position_[ragdoll3d_max_particles];
    Vec previous_[ragdoll3d_max_particles];
    float inverse_mass_[ragdoll3d_max_particles];
    float radius_[ragdoll3d_max_particles];
    float grip_[ragdoll3d_max_particles];
    Link links_[ragdoll3d_max_links];
    Hinge hinges_[4];
    Contact contacts_[ragdoll3d_max_particles][ragdoll3d_max_contacts];
    uint8_t contact_count_[ragdoll3d_max_particles];
    Bone bones_[skeleton3d_max_bones];
    float age_ = 0, still_ = 0;
    unsigned particle_count_ = 0, structure_count_ = 0, link_count_ = 0, hinge_count_ = 0;
    uint8_t bone_count_ = 0, hub_ = 0;
    // Hips, chest and both shoulders, or `none` for a body without a back to lie down on.
    uint8_t back_[4] = {none, none, none, none};
    bool resting_ = true, launching_ = false, grounded_ = false;
  };
}
