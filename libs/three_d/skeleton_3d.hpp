#pragma once
#include "affine_3d.hpp"

#include <cmath>
#include <cstddef>

// The evaluation half of skeletal animation: a skeleton's bones plus one clip's keyframes in,
// a palette of bone matrices out. It knows nothing about files, scenes or the renderer, so the
// same maths serves a game that drives the palette itself and the scene runtime that feeds the
// result to Renderer3D::update_dynamic_mesh(). Nothing here allocates: a palette is `bone_count`
// row-major 3x4 matrices, so a game can own one on the stack, in a pool or inside its own
// entity storage.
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

  /// @brief Scale a quaternion to unit length in place.
  /// @param x Quaternion x; updated.
  /// @param y Quaternion y; updated.
  /// @param z Quaternion z; updated.
  /// @param w Quaternion w; updated.
  /// @return false, leaving the values unchanged, for a zero or non-finite quaternion.
  inline bool normalize_bone_quaternion3d(float &x, float &y, float &z, float &w) noexcept {
    const double qx = x, qy = y, qz = z, qw = w;
    const double norm = qx * qx + qy * qy + qz * qz + qw * qw;
    if(!std::isfinite(norm) || norm <= 1e-12) return false;
    const double inverse = 1.0 / std::sqrt(norm);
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
    if(!(n0 > 1e-12) || !(n1 > 1e-12)) return false;
    const double i0 = 1.0 / std::sqrt(n0), i1 = 1.0 / std::sqrt(n1);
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
    double scale_from = 1.0 - factor, scale_to = factor;
    if(dot < 0.9999) {
      // acos over a value pinned into range, because a dot product from float inputs can drift
      // a hair outside it. A near-zero sine means the arcs coincide, so linear weights suffice.
      const double theta = std::acos(dot < -1.0 ? -1.0 : (dot > 1.0 ? 1.0 : dot));
      const double sine = std::sin(theta);
      if(sine > 1e-9) {
        scale_from = std::sin((1.0 - factor) * theta) / sine;
        scale_to = std::sin(factor * theta) / sine;
      }
    }
    for(int component = 0; component < 4; ++component)
      out[component] = float(scale_from * a[component] + scale_to * b[component]);
    return normalize_bone_quaternion3d(out[0], out[1], out[2], out[3]);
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
    BoneKeySample3D sample;
    if(!times || key_count == 0) return sample;
    size_t index = (hint >= 0 && size_t(hint) < key_count) ? size_t(hint) : 0;
    while(index + 1 < key_count && time >= times[index + 1]) ++index;
    while(index > 0 && time < times[index]) --index;
    sample.key = int(index);
    if(index + 1 >= key_count) {
      sample.next_key = int(index);
      return sample;
    }
    const double span = double(times[index + 1]) - double(times[index]);
    sample.next_key = int(index + 1);
    sample.factor = span > 0 ? float((time - double(times[index])) / span) : 0;
    if(sample.factor < 0) sample.factor = 0;
    if(sample.factor > 1) sample.factor = 1;
    return sample;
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
    const float weight_b = 1.0f - weight_a;
    const double px = position.x, py = position.y, pz = position.z;
    const double nx = normal.x, ny = normal.y, nz = normal.z;
    float *const out_p = &out_position.x;
    float *const out_n = &out_normal.x;
    for(int component = 0; component < 3; ++component) {
      const double pa = double(ma.m[component * 4]) * px + double(ma.m[component * 4 + 1]) * py
                      + double(ma.m[component * 4 + 2]) * pz + ma.m[component * 4 + 3];
      const double pb = double(mb.m[component * 4]) * px + double(mb.m[component * 4 + 1]) * py
                      + double(mb.m[component * 4 + 2]) * pz + mb.m[component * 4 + 3];
      out_p[component] = float(weight_a * pa + weight_b * pb);
      const double na = double(ma.m[component * 4]) * nx + double(ma.m[component * 4 + 1]) * ny
                      + double(ma.m[component * 4 + 2]) * nz;
      const double nb = double(mb.m[component * 4]) * nx + double(mb.m[component * 4 + 1]) * ny
                      + double(mb.m[component * 4 + 2]) * nz;
      out_n[component] = float(weight_a * na + weight_b * nb);
    }
  }
}
