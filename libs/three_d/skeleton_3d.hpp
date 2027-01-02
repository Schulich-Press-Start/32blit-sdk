#pragma once
#include "affine_3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The evaluation half of skeletal animation: a skeleton's bones plus one clip's keyframes in,
// a palette of bone matrices out. It knows nothing about files, scenes or the renderer, so the
// same maths serves a game that drives the palette itself and the scene runtime that feeds the
// result to Renderer3D::update_dynamic_mesh(). Nothing here allocates: a palette is `bone_count`
// row-major 3x4 matrices, so a game can own one on the stack, in a pool or inside its own
// entity storage.
//
// SkeletonPlayer3D sits on top: it keeps the clocks, fades from clip to clip and adds an upper-body
// layer. The Animator3D component of a scene runs on the same class.
//
// Poses are local, exactly like a glTF channel: a bone's `rest` and its key poses are relative
// to its parent (for a root, relative to the skeleton's own origin). That is what makes a hip
// animation carry the legs with it, and it means the per-frame cost is two matrix multiplies
// per bone with no inversion at all - provided `inverse_bind` was filled in once, which is what
// a scene runtime does when it prepares a character.

namespace sdk {
  /// @brief Most bones one skeleton, and therefore one palette, may hold.
  inline constexpr unsigned skeleton3d_max_bones = 32;
  /// @brief Sentinel for "no keyframe", used by BoneKeySample3D.
  inline constexpr int skeleton3d_no_key = -1;

  /// @brief One bone's rest pose and the pose a mesh was bound to it in.
  /// Mirrors a `.skel.json` entry; the asset layer decodes its own copy, and this is the
  /// file-independent shape the maths reads, so a game can also fill it by hand.
  struct SkeletonBone3D {
    /// @brief Index of the parent bone, or -1 for a root. Must be lower than this bone's own
    /// index, which is what makes a cycle impossible and lets a palette be built in one pass.
    int parent = -1;
    /// @brief Rest pose relative to the parent bone: translate, then rotate, then scale.
    Transform3DValue rest{};
    /// @brief true when `inverse_bind` is set. false makes the palette pass derive it from the
    /// composed rest pose, which costs one matrix inversion per bone per call: fill it once and
    /// set this flag on any skeleton that is animated every frame.
    bool has_inverse_bind = false;
    /// @brief Row-major 3x4 inverse of this bone's rest pose in skeleton space: skeleton space
    /// at bind time into this bone's own space.
    Affine3D inverse_bind{};
  };

  /// @brief Where a bone sits inside a clip: its two neighbouring keys and the blend between.
  struct BoneKeySample3D {
    /// @brief Index of the earlier key, or `skeleton3d_no_key` when there is nothing to sample.
    int key = skeleton3d_no_key;
    /// @brief Index of the later key; equals `key` at or past the last key of a track.
    int next_key = skeleton3d_no_key;
    /// @brief Weight toward `next_key`, already clamped to 0 to 1.
    float factor = 0;
  };

  /// @brief One keyframe of a clip: the full pose of one bone at one time.
  struct BoneKey3D {
    /// @brief Seconds from the start of the clip; strictly increasing within a track.
    float time = 0;
    /// @brief Pose to hold or blend toward.
    Transform3DValue pose{};
  };
  /// @brief One bone's animation within a clip.
  struct BoneTrack3D {
    /// @brief Skeleton slot animated, 0 to 31.
    uint8_t bone = 0;
    /// @brief 1 to 256 keys in increasing time order; position and scale interpolate linearly,
    /// rotation by shortest-arc spherical blend.
    std::vector<BoneKey3D> keys;
  };
  /// @brief A named animation sequence.
  struct AnimationClip3D {
    /// @brief Name an Animator3D names in its `clip` field.
    std::string name;
    /// @brief Length in seconds; at least the last key's time, and greater than zero.
    float duration = 0;
    /// @brief 1 to 32 tracks, one per animated bone; a bone with no track holds its rest pose.
    std::vector<BoneTrack3D> tracks;
  };

  /// @brief Scale a quaternion to unit length in place.
  /// @param x Quaternion x; updated.
  /// @param y Quaternion y; updated.
  /// @param z Quaternion z; updated.
  /// @param w Quaternion w; updated.
  /// @return false, leaving the values unchanged, for a zero or non-finite quaternion.
  inline bool normalize_bone_quaternion3d(float &x, float &y, float &z, float &w) noexcept {
    const double qx = x, qy = y, qz = z, qw = w;
    const double norm = qx * qx + qy * qy + qz * qz + qw * qw;
    if(!std::isfinite(norm) || norm <= double(1e-12)) return false;
    const double inverse = double(1) / std::sqrt(norm);
    x = float(qx * inverse);
    y = float(qy * inverse);
    z = float(qz * inverse);
    w = float(qw * inverse);
    return true;
  }

  /// @brief Blend two rotations along the shortest arc.
  /// Both inputs are normalised first, so a quaternion an exporter left a hair off unit length
  /// cannot change the answer. A quaternion and its negation describe the same rotation, so one
  /// of them is flipped when needed to keep the arc short, which is also what makes a pair that
  /// is exactly opposite blend to a rotation instead of to nothing.
  /// @param from Rotation at weight 0, as x, y, z, w.
  /// @param to Rotation at weight 1, as x, y, z, w.
  /// @param factor Weight toward `to`; clamped to 0 to 1.
  /// @param out Receives the blended unit quaternion, as x, y, z, w.
  /// @return false, leaving `out` untouched, for a zero or non-finite input quaternion.
  inline bool slerp_bone_quaternion3d(const float *from, const float *to, float factor, float *out) noexcept {
    double a[4] = {from[0], from[1], from[2], from[3]};
    double b[4] = {to[0], to[1], to[2], to[3]};
    const double n0 = a[0] * a[0] + a[1] * a[1] + a[2] * a[2] + a[3] * a[3];
    const double n1 = b[0] * b[0] + b[1] * b[1] + b[2] * b[2] + b[3] * b[3];
    if(!(n0 > double(1e-12)) || !(n1 > double(1e-12))) return false;
    const double i0 = double(1) / std::sqrt(n0), i1 = double(1) / std::sqrt(n1);
    for(int component = 0; component < 4; ++component) {
      a[component] *= i0;
      b[component] *= i1;
    }
    if(factor < 0) factor = 0;
    if(factor > 1) factor = 1;
    double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if(dot < 0) {
      dot = -dot;
      for(int component = 0; component < 4; ++component) b[component] = -b[component];
    }
    double scale_to = double(factor), scale_from = double(1) - scale_to;
    if(dot < double(0.9999)) {
      // acos over a value pinned into range, because a dot product from float inputs can drift
      // a hair outside it. A near-zero sine means the arcs coincide, so linear weights suffice.
      const double theta = std::acos(std::clamp(dot, double(-1), double(1)));
      const double sine = std::sin(theta);
      if(sine > double(1e-9)) {
        scale_from = std::sin(scale_from * theta) / sine;
        scale_to = std::sin(scale_to * theta) / sine;
      }
    }
    for(int component = 0; component < 4; ++component)
      out[component] = float(scale_from * a[component] + scale_to * b[component]);
    return normalize_bone_quaternion3d(out[0], out[1], out[2], out[3]);
  }

  namespace skeleton_detail {
    // `time_of(i)` is the time of key i, so callers keep their keys however they like.
    template<class TimeOf>
    BoneKeySample3D bracket(const TimeOf &time_of, size_t key_count, double time, int hint) noexcept {
      BoneKeySample3D sample;
      size_t index = (hint >= 0 && size_t(hint) < key_count) ? size_t(hint) : 0;
      while(index + 1 < key_count && time >= time_of(index + 1)) ++index;
      while(index > 0 && time < time_of(index)) --index;
      sample.key = int(index);
      if(index + 1 >= key_count) {
        sample.next_key = int(index);
        return sample;
      }
      const double start = time_of(index), span = time_of(index + 1) - start;
      sample.next_key = int(index + 1);
      sample.factor = span > 0 ? float((time - start) / span) : 0;
      if(sample.factor < 0) sample.factor = 0;
      if(sample.factor > 1) sample.factor = 1;
      return sample;
    }
  }

  /// @brief Find the two keys of a track that bracket a time.
  /// The search starts from a hint, so advancing a clip one frame at a time costs one
  /// comparison per frame rather than a scan of the track.
  /// @param times Key times in seconds, increasing.
  /// @param key_count Entries in `times`.
  /// @param time Seconds into the clip; outside the track it clamps to the near end.
  /// @param hint A previously returned `key` to start from, or `skeleton3d_no_key`.
  /// @return The bracket. At or past the last key the sample holds that key at weight 0.
  inline BoneKeySample3D sample_bone_keys3d(const float *times, size_t key_count, double time, int hint) noexcept {
    if(!times || key_count == 0) return {};
    return skeleton_detail::bracket([times](size_t key) { return double(times[key]); }, key_count, time, hint);
  }

  /// @brief Blend two poses into one.
  /// Position and scale are linear; rotation takes the shortest arc, so a bone halfway between
  /// two keys turns the short way round rather than the long one. The two poses are passed by
  /// reference rather than indexed, so whoever holds the keyframes chooses how to store them.
  /// @param first Pose at weight 0.
  /// @param second Pose at weight 1.
  /// @param factor Weight toward `second`; clamped to 0 to 1.
  /// @param out Receives the blended pose.
  /// @return false, leaving `out` alone, when a pose has no rotation in it at all.
  inline bool blend_bone_pose3d(const Transform3DValue &first, const Transform3DValue &second,
                                float factor, Transform3DValue &out) noexcept {
    if(factor < 0) factor = 0;
    if(factor > 1) factor = 1;
    const double weight = factor;
    out.position = {float(double(first.position.x) + weight * (double(second.position.x) - double(first.position.x))),
                    float(double(first.position.y) + weight * (double(second.position.y) - double(first.position.y))),
                    float(double(first.position.z) + weight * (double(second.position.z) - double(first.position.z)))};
    out.scale = {float(double(first.scale.x) + weight * (double(second.scale.x) - double(first.scale.x))),
                 float(double(first.scale.y) + weight * (double(second.scale.y) - double(first.scale.y))),
                 float(double(first.scale.z) + weight * (double(second.scale.z) - double(first.scale.z)))};
    const float from[4] = {first.rotation_x, first.rotation_y, first.rotation_z, first.rotation_w};
    const float to[4] = {second.rotation_x, second.rotation_y, second.rotation_z, second.rotation_w};
    float blended[4];
    if(!slerp_bone_quaternion3d(from, to, factor, blended)) return false;
    out.rotation_x = blended[0];
    out.rotation_y = blended[1];
    out.rotation_z = blended[2];
    out.rotation_w = blended[3];
    return true;
  }

  /// @brief Fill a bone palette from a skeleton, an animated pose per bone, and the skeleton's own pose.
  /// Each bone's pose this frame - its animated pose where one was supplied, otherwise its rest
  /// pose - is composed through its parents and the entity's pose, then multiplied by that bone's
  /// inverse bind matrix. That product is the point: a skinned vertex is `palette[bone] * vertex`,
  /// so the per-vertex pass needs no hierarchy, no parent walk and no branch. A bone with no pose
  /// supplied therefore contributes nothing, while everything below an animated bone still moves,
  /// because the hierarchy carries it.
  /// @param bones The skeleton, indexed by bone slot, each parent earlier than its child.
  /// @param bone_count Entries in `bones`, at most `skeleton3d_max_bones`.
  /// @param animated One pose per bone to use instead of its rest pose, relative to the parent;
  /// a null entry means "hold rest". Pass null for no animation at all.
  /// @param root_pose Where the skeleton stands: the parent of every root bone. Pass the identity
  /// when the mesh is drawn through a renderer instance, which is the usual case: the instance
  /// transform already places the character, and folding the entity's pose in here too would
  /// transform every vertex twice.
  /// @param palette Receives `bone_count` row-major 3x4 matrices, ready for skin_vertex3d().
  /// @param bone_world Optional: receives each bone's own pose, before its inverse bind is applied.
  /// The translation of one is where that joint is.
  /// @return false, leaving the palette untouched, for a bad bone count or parent chain, a pose
  /// the renderer would refuse, or a bind matrix with no inverse.
  inline bool build_bone_palette3d(const SkeletonBone3D *bones, size_t bone_count,
                                   const Transform3DValue *const *animated, const Affine3D &root_pose,
                                   Affine3D *palette, Affine3D *bone_world = nullptr) noexcept {
    if(bone_count == 0 || bone_count > skeleton3d_max_bones || !bones || !palette) return false;
    if(!affine3d_finite(root_pose)) return false;
    // A bone with no authored bind matrix is bound where its rest chain put it, and that chain
    // must be built from rest poses alone: deriving it from the animated chain would undo the
    // parent's animation instead of carrying it. Deriving costs one inversion per bone, so the
    // chain is only built when something actually needs it.
    bool derive_binds = false;
    for(size_t index = 0; index < bone_count; ++index) if(!bones[index].has_inverse_bind) { derive_binds = true; break; }
    Affine3D world[skeleton3d_max_bones];
    Affine3D rest_world[skeleton3d_max_bones];
    for(size_t index = 0; index < bone_count; ++index) {
      const SkeletonBone3D &bone = bones[index];
      if(bone.parent < -1 || (bone.parent >= 0 && size_t(bone.parent) >= index)) return false;
      Transform3DValue pose = bone.rest;
      if(animated && animated[index]) pose = *animated[index];
      if(!std::isfinite(pose.position.x) || !std::isfinite(pose.position.y) || !std::isfinite(pose.position.z)
         || pose.scale.x <= 0 || pose.scale.y <= 0 || pose.scale.z <= 0) return false;
      if(!normalize_bone_quaternion3d(pose.rotation_x, pose.rotation_y, pose.rotation_z, pose.rotation_w)) return false;
      const Affine3D local = affine3d(pose);
      if(!affine3d_finite(local)) return false;
      world[index] = affine3d_multiply(bone.parent < 0 ? root_pose : world[size_t(bone.parent)], local);
      if(!affine3d_finite(world[index])) return false;
      if(derive_binds) {
        const Affine3D rest_local = affine3d(bone.rest);
        if(!affine3d_finite(rest_local)) return false;
        rest_world[index] = affine3d_multiply(bone.parent < 0 ? Affine3D{} : rest_world[size_t(bone.parent)], rest_local);
        if(!affine3d_finite(rest_world[index])) return false;
      }
    }
    for(size_t index = 0; index < bone_count; ++index) {
      const SkeletonBone3D &bone = bones[index];
      Affine3D bind;
      if(bone.has_inverse_bind) {
        // A flat bind matrix multiplies to nothing, which would collapse part of the mesh into
        // a point. The asset layer rejects one at load; a hand-built rig is checked here.
        if(!affine3d_invertible(bone.inverse_bind)) return false;
        bind = bone.inverse_bind;
      } else if(!affine3d_inverse(rest_world[index], bind)) {
        return false;
      }
      palette[index] = affine3d_multiply(world[index], bind);
      if(!affine3d_finite(palette[index])) return false;
      if(bone_world) bone_world[index] = world[index];
    }
    return true;
  }

  /// @brief Pose one vertex by blending the two bones that pull it.
  /// This is the entire per-vertex cost of a deforming mesh: two matrix-vector multiplies per
  /// quantity and one weighted sum. The two weights always sum to exactly one, which is what keeps
  /// a fully weighted vertex exact rather than rounded. The triples are `Vec3D` rather than loose
  /// float pointers because that is the layout Renderer3D::update_dynamic_mesh() takes, so a caller
  /// can blend straight into the arrays it is about to hand the renderer.
  /// @param palette The palette from build_bone_palette3d().
  /// @param bone_a Heaviest bone slot.
  /// @param bone_b Second bone slot; may equal `bone_a`, which makes the vertex rigid.
  /// @param weight_a Weight of `bone_a`, 0 to 1; the remainder goes to `bone_b`.
  /// @param position Vertex position in skeleton space.
  /// @param normal Vertex normal in skeleton space.
  /// @param out_position Receives the posed position.
  /// @param out_normal Receives the posed normal, deliberately not normalised: normalising costs
  /// a divide per vertex, and the renderer's lighting accepts a non-unit normal.
  inline void skin_vertex3d(const Affine3D *palette, unsigned bone_a, unsigned bone_b, float weight_a,
                            const Vec3D &position, const Vec3D &normal,
                            Vec3D &out_position, Vec3D &out_normal) noexcept {
    const Affine3D &ma = palette[bone_a];
    const Affine3D &mb = palette[bone_b];
    const double share_a = double(weight_a), share_b = double(1.0f - weight_a);
    const double px = position.x, py = position.y, pz = position.z;
    const double nx = normal.x, ny = normal.y, nz = normal.z;
    float *const out_p = &out_position.x;
    float *const out_n = &out_normal.x;
    for(int component = 0; component < 3; ++component) {
      const double pa = double(ma.m[component * 4]) * px + double(ma.m[component * 4 + 1]) * py
                      + double(ma.m[component * 4 + 2]) * pz + double(ma.m[component * 4 + 3]);
      const double pb = double(mb.m[component * 4]) * px + double(mb.m[component * 4 + 1]) * py
                      + double(mb.m[component * 4 + 2]) * pz + double(mb.m[component * 4 + 3]);
      out_p[component] = float(share_a * pa + share_b * pb);
      const double na = double(ma.m[component * 4]) * nx + double(ma.m[component * 4 + 1]) * ny
                      + double(ma.m[component * 4 + 2]) * nz;
      const double nb = double(mb.m[component * 4]) * nx + double(mb.m[component * 4 + 1]) * ny
                      + double(mb.m[component * 4 + 2]) * nz;
      out_n[component] = float(share_a * na + share_b * nb);
    }
  }

  /// @brief A bone and every bone below it, such as the upper body of a character.
  /// @param bones The skeleton, each parent earlier than its child.
  /// @param count Entries in `bones`, at most skeleton3d_max_bones.
  /// @param bone Bone slot; any other number selects nothing.
  /// @return One bit per bone slot.
  inline uint32_t bone_branch3d(const SkeletonBone3D *bones, size_t count, int bone) noexcept {
    if(bone < 0 || size_t(bone) >= count) return 0;
    uint32_t mask = uint32_t(1) << bone;
    for(size_t child = size_t(bone) + 1; child < count; ++child)
      if(bones[child].parent >= 0 && (mask >> bones[child].parent & 1u)) mask |= uint32_t(1) << child;
    return mask;
  }

  /// @brief The two parts of a character that can play their own clip.
  enum class AnimationPart3D : uint8_t {
    /// @brief The whole skeleton.
    Body,
    /// @brief One bone and everything below it in the hierarchy, drawn over the body's clip.
    UpperBody
  };

  /// @brief How SkeletonPlayer3D::play() runs a clip.
  struct ClipPlayback3D {
    /// @brief Playback speed: 1 is authored speed, 0 freezes, negative plays backwards.
    float speed = 1;
    /// @brief Start again at the end; false plays once and holds the last pose.
    bool loop = true;
    /// @brief Seconds over which the pose changes from the one on show to the new clip's. 0 cuts.
    float fade_seconds = 0;
  };

  /// @brief Where a part of a character is in its clip.
  struct ClipState3D {
    /// @brief A clip is chosen. Everything below is 0 or false without one.
    bool playing = false;
    /// @brief The clip starts again at its end.
    bool looping = false;
    /// @brief A clip that does not loop has reached its last pose.
    bool finished = false;
    /// @brief The change from the clip before is still going on. Also true while fading to no clip.
    bool fading = false;
    /// @brief Seconds into the clip, and the clip's length.
    float time = 0, duration = 0;
    /// @brief Where the clip stood at the start of this update, and the seconds it has moved since.
    float start_time = 0, moved = 0;

    /// @brief Whether the clip passed a moment during this update, for a footstep or the frame a
    /// sword hits. Every passage is reported in one update only. A clip that is being faded out no
    /// longer reports, so an old clip cannot set something off after the new one has started.
    /// @param seconds The moment, from 0 to duration. 0 is reported as the clip starts; in a looping
    /// clip 0 and duration are the same moment.
    /// @return true in the update the clip moves past it.
    bool passed(float seconds) const noexcept {
      if(!playing || moved == 0 || !(seconds >= 0 && seconds <= duration)) return false;
      const bool forward = moved > 0;
      if(!looping) {
        // The end belongs to the update that reaches it, because the clip never leaves it.
        if(forward) return seconds >= start_time && (seconds < time || (seconds == duration && time == duration && start_time < duration));
        return seconds <= start_time && (seconds > time || (seconds == 0 && time == 0 && start_time > 0));
      }
      // Half a turn separates a whole turn from a move too small for the clock.
      const float turn = std::fabs(moved);
      if(turn >= duration || (start_time == time && turn > duration * 0.5f)) return true;
      if(seconds == duration) seconds = 0;
      if(forward) return start_time <= time ? seconds >= start_time && seconds < time : seconds >= start_time || seconds < time;
      return time <= start_time ? seconds <= start_time && seconds > time : seconds <= start_time || seconds > time;
    }
  };
  /** @var ClipState3D::duration
      @brief The clip's length in seconds. */
  /** @var ClipState3D::moved
      @brief Seconds the clip has moved since start_time; negative when it plays backwards. */

  /// @brief Plays clips on a skeleton: clocks, fades between clips and an upper-body layer.
  /// A fade takes the pose that is on show to the new clip's pose over a set time. The old clip keeps
  /// running while it fades, so feet do not freeze. A fade that starts during another one takes over
  /// from the pose on show at that moment, so the character never jumps.
  ///
  /// It allocates nothing and is about 4 KB, so a game can keep one in each character. The bones and
  /// clips are borrowed: keep them alive and in place while they play. A frame is begin_update(),
  /// advance(), then palette() and skin_vertex3d() when the character is drawn.
  class SkeletonPlayer3D {
  public:
    /// @brief Choose the skeleton and forget every clip.
    /// @param bones Each parent earlier than its child. Fill in `inverse_bind` once, see SkeletonBone3D.
    /// @param count Entries in `bones`, 1 to skeleton3d_max_bones.
    /// @return false, leaving the player without a skeleton, for a bad count or parent.
    bool set_skeleton(const SkeletonBone3D *bones, size_t count) noexcept {
      *this = SkeletonPlayer3D{};
      if(!bones || count == 0 || count > skeleton3d_max_bones) return false;
      for(size_t bone = 0; bone < count; ++bone)
        if(bones[bone].parent < -1 || bones[bone].parent >= int(bone)) return false;
      bones_ = bones;
      bone_count_ = count;
      return true;
    }
    /// @brief Choose where the upper body starts: that bone and all bones below it. A fade in the
    /// upper body ends at once.
    /// @param bone Bone slot, usually the first spine bone above the hips, or -1 for no upper body.
    /// @return false for a bone the skeleton does not have, leaving the choice unchanged.
    bool set_upper_body(int bone) noexcept {
      if(bone < -1 || bone >= int(bone_count_)) return false;
      if(bone == upper_bone_) return true;
      upper_bone_ = bone;
      upper_mask_ = bone_branch3d(bones_, bone_count_, bone);
      end_fade(channel(AnimationPart3D::UpperBody));
      ++version_;
      return true;
    }
    /// @brief Start a clip from its beginning, also when it is playing already.
    /// @param part Who plays it. The upper body needs set_upper_body() first to be seen. A bone its
    /// clip has no track for keeps following the body.
    /// @param clip The clip, or nullptr to stop: the body then holds its rest pose and the upper body
    /// follows the body again.
    /// @param playback Speed, looping and fade.
    /// @return false, changing nothing, when the clip does not fit the skeleton or a value is not finite.
    bool play(AnimationPart3D part, const AnimationClip3D *clip, const ClipPlayback3D &playback = {}) noexcept {
      if(!bone_count_ || (clip && !fits(*clip)) || !std::isfinite(playback.speed) || !std::isfinite(playback.fade_seconds)) return false;
      auto &target = channel(part);
      const bool blend = playback.fade_seconds > 0 && (clip || target.now.clip || target.fade > 0);
      if(!blend) end_fade(target);
      else if(target.fade > 0 && hold_pose(part)) {
        target.held = true;
        target.old.clip = nullptr;
      } else {
        target.held = false;
        target.old = target.now;
      }
      target.fade = blend ? playback.fade_seconds : 0;
      target.faded = 0;
      target.now = Clock{};
      target.now.clip = clip;
      target.now.speed = playback.speed;
      target.now.loop = playback.loop;
      target.start_time = target.moved = 0;
      ++version_;
      return true;
    }
    /// @brief Change the speed and looping of the clip that is playing. A clip that is being faded out
    /// keeps its own.
    /// @param part The part.
    /// @param speed Playback speed; a value that is not finite is ignored.
    /// @param loop Start again at the end.
    void set_playback(AnimationPart3D part, float speed, bool loop) noexcept {
      if(!std::isfinite(speed)) return;
      channel(part).now.speed = speed;
      channel(part).now.loop = loop;
    }
    /// @brief Start a new span of time for ClipState3D::passed(). Call it once per game update, before
    /// the first advance(). Games that do not ask for passed moments can leave it out.
    void begin_update() noexcept {
      for(auto &part : channels_) {
        part.start_time = part.now.time;
        part.moved = 0;
      }
    }
    /// @brief Move every clip and fade on.
    /// @param seconds Elapsed time, normally the fixed step of 0.01.
    void advance(float seconds) noexcept {
      for(auto &part : channels_) {
        bool changed = step(part.now, seconds, &part.moved);
        if(part.fade > 0) {
          step(part.old, seconds, nullptr);
          part.faded += seconds;
          changed = true;
          if(part.faded >= part.fade) end_fade(part);
        }
        if(changed) ++version_;
      }
    }
    /// @brief A number that changes whenever the pose may have: while it stays the same, the vertices
    /// written last are still right.
    /// @return The number.
    uint32_t version() const noexcept { return version_; }
    /// @brief Where a part is in its clip.
    /// @param part The part.
    /// @return A copy of its state.
    ClipState3D state(AnimationPart3D part) const noexcept {
      const auto &source = channels_[size_t(part)];
      const auto &clock = source.now;
      ClipState3D result;
      result.fading = source.fade > 0;
      if(!clock.clip) return result;
      result.playing = true;
      result.looping = clock.loop;
      result.time = clock.time;
      result.duration = clock.clip->duration;
      result.finished = !clock.loop && (clock.speed < 0 ? clock.time <= 0 : clock.time >= result.duration);
      result.start_time = source.start_time;
      result.moved = source.moved;
      return result;
    }
    /// @brief The pose on show as one pose per bone, relative to the parent, for build_bone_palette3d()
    /// or for a game that wants to turn a bone itself before building the palette.
    /// @return One entry per bone, null where the bone holds its rest pose; valid until the next call.
    /// nullptr without a skeleton or when a key has no rotation in it.
    const Transform3DValue *const *pose() noexcept { return resolve(0, AnimationPart3D::UpperBody) ? animated_ : nullptr; }
    /// @brief The pose on show as the matrices skin_vertex3d() takes.
    /// @param root_pose Parent of every root bone; see build_bone_palette3d().
    /// @param palette Receives one matrix per bone.
    /// @param bone_world Optional: receives where each bone is.
    /// @param seconds_ago 0 for now, or the length of the last advance() for the pose before it, for
    /// example to find out how fast a hand moves.
    /// @return false, leaving the palette untouched, without a skeleton or for a pose that cannot be drawn.
    bool palette(const Affine3D &root_pose, Affine3D *palette, Affine3D *bone_world = nullptr, float seconds_ago = 0) noexcept {
      return resolve(seconds_ago, AnimationPart3D::UpperBody) &&
             build_bone_palette3d(bones_, bone_count_, animated_, root_pose, palette, bone_world);
    }
    /// @brief Whether palette() can tell how the character moved during the last step. It cannot for one
    /// plain clip that stands still, has just started or has just begun again.
    /// @param seconds Length of the step.
    /// @return true when looking back that far gives the earlier pose.
    bool moved_in(float seconds) const noexcept {
      const auto &body = channels_[0], &upper = channels_[1];
      if(body.fade > 0 || (upper_mask_ && (upper.now.clip || upper.fade > 0))) return true;
      const auto &clock = body.now;
      if(!clock.clip || clock.speed == 0) return false;
      const float duration = clock.clip->duration, before = clock.time - clock.speed * seconds;
      if(!clock.loop && (clock.time <= 0 || clock.time >= duration)) return false;
      return before >= 0 && before <= duration;
    }

  private:
    struct Clock {
      const AnimationClip3D *clip = nullptr;
      float time = 0;
      float speed = 1;
      bool loop = true;
      // The last step moved the clock by speed alone. Otherwise it wrapped, reached an end or never
      // came, and `before` is where the clock stood.
      bool plain = false;
      float before = 0;
      // Key each track was in last time, where the next search starts.
      int16_t hints[skeleton3d_max_bones];
      Clock() noexcept { forget_hints(); }
      void forget_hints() noexcept { for(auto &hint : hints) hint = int16_t(skeleton3d_no_key); }
    };
    struct Channel {
      // The chosen clip, and the one it replaces while a fade runs.
      Clock now, old;
      // Length of the running fade, or 0, and how much of it has gone by.
      float fade = 0, faded = 0;
      float start_time = 0, moved = 0;
      // The fade starts from `pose` instead of from `old`.
      bool held = false;
      Transform3DValue pose[skeleton3d_max_bones];
    };

    Channel &channel(AnimationPart3D part) noexcept { return channels_[size_t(part)]; }
    bool fits(const AnimationClip3D &clip) const noexcept {
      if(clip.tracks.size() > skeleton3d_max_bones) return false;
      for(const auto &track : clip.tracks) if(track.bone >= bone_count_ || track.keys.empty()) return false;
      return true;
    }
    static void end_fade(Channel &part) noexcept {
      part.fade = part.faded = 0;
      part.held = false;
      part.old.clip = nullptr;
    }
    static bool step(Clock &clock, float seconds, float *moved) noexcept {
      clock.before = clock.time;
      clock.plain = false;
      if(!clock.clip || clock.speed == 0) return false;
      const float duration = clock.clip->duration, change = clock.speed * seconds;
      if(!(duration > 0)) return false;
      float next = clock.time + change;
      clock.plain = next >= 0 && next <= duration;
      if(clock.loop) {
        next = std::fmod(next, duration);
        if(next < 0) next += duration;
      }
      else if(next > duration) next = duration;
      else if(next < 0) next = 0;
      if(moved) *moved += clock.loop ? change : next - clock.time;
      // After a wrap or a step backwards the hints are ahead of the clock.
      if(next <= clock.time) clock.forget_hints();
      const bool changed = next != clock.time;
      clock.time = next;
      return changed;
    }
    // Keep what a part shows now as the start of its next fade.
    bool hold_pose(AnimationPart3D part) noexcept {
      if(!resolve(0, part)) return false;
      auto &target = channel(part);
      for(size_t bone = 0; bone < bone_count_; ++bone)
        target.pose[bone] = animated_[bone] ? *animated_[bone] : bones_[bone].rest;
      return true;
    }
    // Fills `animated_` with the body's pose and, when asked for, the upper body over it.
    bool resolve(float seconds_ago, AnimationPart3D last) noexcept {
      if(!bone_count_) return false;
      for(auto &entry : animated_) entry = nullptr;
      return apply(channels_[0], UINT32_MAX, seconds_ago) &&
             (last == AnimationPart3D::Body || apply(channels_[1], upper_mask_, seconds_ago));
    }
    static float time_of(const Clock &clock, float seconds_ago) noexcept {
      if(seconds_ago == 0) return clock.time;
      return clock.plain ? clock.time - clock.speed * seconds_ago : clock.before;
    }
    static bool sample(Clock &clock, size_t index, float time, Transform3DValue &out) noexcept {
      const auto &keys = clock.clip->tracks[index].keys;
      // fits() refused tracks without keys.
      const auto found = skeleton_detail::bracket([&keys](size_t key) { return double(keys[key].time); }, keys.size(), double(time), clock.hints[index]);
      if(!blend_bone_pose3d(keys[size_t(found.key)].pose, keys[size_t(found.next_key)].pose, found.factor, out)) return false;
      clock.hints[index] = int16_t(found.key);
      return true;
    }
    // Between two poses of a fade. A straight line between the rotations instead of an arc turns at a
    // slightly uneven speed, which a fade that eases in and out hides, and costs a fraction of the sines.
    // With the nearer of the two signs the line never comes close to zero, so it can always be normalised.
    static void mix(const Transform3DValue &from, const Transform3DValue &to, float weight, Transform3DValue &out) noexcept {
      const auto between = [weight](float a, float b) { return a + weight * (b - a); };
      const float dot = from.rotation_x * to.rotation_x + from.rotation_y * to.rotation_y + from.rotation_z * to.rotation_z + from.rotation_w * to.rotation_w;
      const float side = dot < 0 ? -1.0f : 1.0f;
      const float x = between(from.rotation_x, side * to.rotation_x), y = between(from.rotation_y, side * to.rotation_y);
      const float z = between(from.rotation_z, side * to.rotation_z), w = between(from.rotation_w, side * to.rotation_w);
      const float inverse = 1 / std::sqrt(x * x + y * y + z * z + w * w);
      const Vec3D position{between(from.position.x, to.position.x), between(from.position.y, to.position.y), between(from.position.z, to.position.z)};
      const Vec3D scale{between(from.scale.x, to.scale.x), between(from.scale.y, to.scale.y), between(from.scale.z, to.scale.z)};
      out = from;
      out.position = position;
      out.scale = scale;
      out.rotation_x = x * inverse;
      out.rotation_y = y * inverse;
      out.rotation_z = z * inverse;
      out.rotation_w = w * inverse;
    }
    bool apply(Channel &part, uint32_t mask, float seconds_ago) noexcept {
      if(!mask) return true;
      if(!(part.fade > 0)) {
        if(!part.now.clip) return true;
        const float time = time_of(part.now, seconds_ago);
        const auto &tracks = part.now.clip->tracks;
        for(size_t index = 0; index < tracks.size(); ++index) {
          const auto bone = tracks[index].bone;
          if(!(mask >> bone & 1u)) continue;
          if(!sample(part.now, index, time, poses_[bone])) return false;
          animated_[bone] = &poses_[bone];
        }
        return true;
      }
      // Tracks are in any order, so find each bone's own first.
      static constexpr uint8_t none = UINT8_MAX;
      uint8_t now_track[skeleton3d_max_bones], old_track[skeleton3d_max_bones];
      const auto index_tracks = [](const Clock &clock, uint8_t *tracks) {
        for(size_t bone = 0; bone < skeleton3d_max_bones; ++bone) tracks[bone] = none;
        if(clock.clip) for(size_t index = 0; index < clock.clip->tracks.size(); ++index) tracks[clock.clip->tracks[index].bone] = uint8_t(index);
      };
      index_tracks(part.now, now_track);
      index_tracks(part.old, old_track);
      const float now_time = part.now.clip ? time_of(part.now, seconds_ago) : 0;
      const float old_time = part.old.clip ? time_of(part.old, seconds_ago) : 0;
      float weight = (part.faded - seconds_ago) / part.fade;
      weight = weight < 0 ? 0 : weight > 1 ? 1 : weight;
      // Starts and ends gently, so limbs do not jerk at either end of the fade.
      weight = weight * weight * (3 - 2 * weight);
      for(size_t bone = 0; bone < bone_count_; ++bone) {
        if(!(mask >> bone & 1u)) continue;
        const bool from_track = old_track[bone] != none, to_track = now_track[bone] != none;
        if(!part.held && !from_track && !to_track) continue;
        // What a clip without a track for this bone shows: the body under the upper body, or rest.
        const Transform3DValue under = animated_[bone] ? *animated_[bone] : bones_[bone].rest;
        Transform3DValue from = part.held ? part.pose[bone] : under, to = under;
        if(from_track && !sample(part.old, old_track[bone], old_time, from)) return false;
        if(to_track && !sample(part.now, now_track[bone], now_time, to)) return false;
        mix(from, to, weight, poses_[bone]);
        animated_[bone] = &poses_[bone];
      }
      return true;
    }

    const SkeletonBone3D *bones_ = nullptr;
    size_t bone_count_ = 0;
    int upper_bone_ = -1;
    uint32_t upper_mask_ = 0, version_ = 0;
    Channel channels_[2];
    Transform3DValue poses_[skeleton3d_max_bones];
    const Transform3DValue *animated_[skeleton3d_max_bones] = {};
  };
}
