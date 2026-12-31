#include "skeleton_3d.hpp"
#include "../../tests/support/check.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

// The maths behind a deforming mesh, checked without a renderer: a rig's rest chain, a clip's
// keyframe blend, and the two-bone vertex blend that hands the result to the renderer. Every one
// of these is a place a wrong sign would draw a character that runs and is still wrong.
namespace {
using sdk::Affine3D;
using sdk::BoneKeySample3D;
using sdk::SkeletonBone3D;
using sdk::Transform3DValue;
using sdk::Vec3D;

constexpr float pi = 3.14159265358979323846f;

bool near(float value, float expected, float tolerance = 1e-5f) {
    return std::fabs(value - expected) <= tolerance;
}
bool pose_close(const Transform3DValue &value, const Transform3DValue &expected) {
    const float dot = std::fabs(value.rotation_x * expected.rotation_x + value.rotation_y * expected.rotation_y
                              + value.rotation_z * expected.rotation_z + value.rotation_w * expected.rotation_w);
    return near(value.position.x, expected.position.x) && near(value.position.y, expected.position.y)
        && near(value.position.z, expected.position.z) && near(value.scale.x, expected.scale.x)
        && near(value.scale.y, expected.scale.y) && near(value.scale.z, expected.scale.z)
        && near(dot, 1.0f, 1e-5f);
}
Transform3DValue translation(float x, float y, float z) {
    Transform3DValue value;
    value.position = {x, y, z};
    return value;
}
}

// A rig at rest must be a no-op: every vertex lands exactly where the mesh asset put it, whether
// the bind matrix was authored or derived. This is the row a skinned mesh has to agree with,
// because it is the row its unskinned twin already draws.
void rest_pose_reproduces_the_mesh_exactly() {
    SkeletonBone3D bones[3];
    bones[0] = SkeletonBone3D{};
    bones[0].parent = -1;
    bones[0].rest = translation(0, 0, 0);
    bones[1].parent = 0;
    bones[1].rest = translation(0, 0.4f, 0);
    bones[2].parent = 1;
    bones[2].rest = translation(0.2f, 0.8f, 0);
    // A rotation in the chain, so an identity-only bug has nowhere to hide.
    bones[2].rest.rotation_y = bones[2].rest.rotation_w = 0.70710678f;

    Affine3D palette[sdk::skeleton3d_max_bones];
    CHECK(sdk::build_bone_palette3d(bones, 3, nullptr, Affine3D{}, palette));
    const Vec3D position{0.1f, 1.3f, -0.2f};
    const Vec3D normal{0, 1, 0};
    Vec3D out_normal, skinned;
    sdk::skin_vertex3d(&palette[2], 0, 0, 1.0f, position, normal, skinned, out_normal);
    // A bone posed at exactly its bind pose undoes itself, so the vertex is untouched.
    CHECK(near(skinned.x, position.x) && near(skinned.y, position.y) && near(skinned.z, position.z));

    // Authored bind matrices have to agree with derived ones to the last decimal, because the
    // authoring path is what a scene runtime does and the derived path is what a hand-written rig does.
    SkeletonBone3D authored[3];
    for(size_t index = 0; index < 3; ++index) {
        authored[index] = bones[index];
        authored[index].has_inverse_bind = true;
        Affine3D world = sdk::affine3d(bones[index].rest);
        for(int parent = bones[index].parent; parent >= 0; parent = bones[parent].parent)
            world = sdk::affine3d_multiply(sdk::affine3d(bones[parent].rest), world);
        CHECK(sdk::affine3d_inverse(world, authored[index].inverse_bind));
    }
    CHECK(sdk::build_bone_palette3d(authored, 3, nullptr, Affine3D{}, palette));
    sdk::skin_vertex3d(&palette[2], 0, 0, 1.0f, position, normal, skinned, out_normal);
    CHECK(near(skinned.x, position.x, 1e-4f) && near(skinned.y, position.y, 1e-4f)
          && near(skinned.z, position.z, 1e-4f));
}

// An animated bone carries everything below it, and a bone with no pose of its own keeps its rest
// offset instead of collapsing to the origin: the difference between a walk cycle and a shrug.
void animated_parent_carries_untouched_children() {
    SkeletonBone3D bones[2];
    bones[0] = SkeletonBone3D{};
    bones[0].parent = -1;
    bones[1].parent = 0;
    bones[1].rest = translation(0, 1, 0);

    Affine3D palette[sdk::skeleton3d_max_bones];
    CHECK(sdk::build_bone_palette3d(bones, 2, nullptr, Affine3D{}, palette));
    const Vec3D position{0, 1, 0};
    const Vec3D normal{1, 0, 0};
    Vec3D out_normal, rest_skinned;
    sdk::skin_vertex3d(&palette[1], 0, 0, 1.0f, position, normal, rest_skinned, out_normal);
    CHECK(near(rest_skinned.y, 1.0f));

    // The root steps to (2,0,3) and turns 90 degrees about y; the child supplies nothing.
    Transform3DValue root_pose = translation(2, 0, 3);
    root_pose.rotation_y = root_pose.rotation_w = 0.70710678f;
    const Transform3DValue animated[1] = {root_pose};
    const Transform3DValue *const pointers[2] = {animated, nullptr};
    CHECK(sdk::build_bone_palette3d(bones, 2, pointers, Affine3D{}, palette));
    Vec3D moved;
    sdk::skin_vertex3d(&palette[1], 0, 0, 1.0f, position, normal, moved, out_normal);
    CHECK(near(moved.x, 2.0f) && near(moved.y, 1.0f) && near(moved.z, 3.0f));
    // The bone's own z axis followed the turn, so the hierarchy was rotated, not just translated.
    const Vec3D forward{0, 0, 1};
    Vec3D forward_skinned;
    sdk::skin_vertex3d(&palette[0], 0, 0, 1.0f, forward, normal, forward_skinned, out_normal);
    CHECK(near(forward_skinned.x, 3.0f, 1e-4f) && near(forward_skinned.y, 0.0f, 1e-4f)
          && near(forward_skinned.z, 3.0f, 1e-4f));
}

// Two bones pull one vertex. Their weights always sum to one, so the answer is a true midpoint and
// a full weight is exact rather than rounded.
void two_bone_blend_lands_between_the_bones() {
    SkeletonBone3D bones[2];
    bones[0] = SkeletonBone3D{};
    bones[0].parent = -1;
    bones[1].parent = -1;

    Affine3D palette[sdk::skeleton3d_max_bones];
    const Transform3DValue animated[2] = {translation(0, 0, 0), translation(2, 0, 0)};
    const Transform3DValue *const pointers[2] = {animated, animated + 1};
    CHECK(sdk::build_bone_palette3d(bones, 2, pointers, Affine3D{}, palette));

    const Vec3D position{1, 0, 0};
    const Vec3D normal{0, 1, 0};
    Vec3D out_position, out_normal;
    sdk::skin_vertex3d(palette, 0, 1, 0.5f, position, normal, out_position, out_normal);
    CHECK(near(out_position.x, 2.0f));
    sdk::skin_vertex3d(palette, 0, 1, 0.0f, position, normal, out_position, out_normal);
    CHECK(near(out_position.x, 3.0f));
    sdk::skin_vertex3d(palette, 0, 1, 1.0f, position, normal, out_position, out_normal);
    CHECK(near(out_position.x, 1.0f));
    // Naming one bone twice makes a vertex rigid without any weight rounding.
    sdk::skin_vertex3d(palette, 0, 0, 0.25f, position, normal, out_position, out_normal);
    CHECK(near(out_position.x, 1.0f));
    CHECK(near(out_normal.y, 1.0f));
}

// A rotation blend takes the short way round, and a quaternion paired with its own negation is the
// same rotation rather than a half turn.
void rotation_blend_takes_the_short_arc() {
    const float none[4] = {0, 0, 0, 1};
    const float quarter[4] = {0, 0.70710678f, 0, 0.70710678f};
    float out[4];
    CHECK(sdk::slerp_bone_quaternion3d(none, quarter, 0.0f, out));
    CHECK(near(out[3], 1.0f) && near(out[1], 0.0f));
    CHECK(sdk::slerp_bone_quaternion3d(none, quarter, 1.0f, out));
    CHECK(near(out[1], 0.70710678f) && near(out[3], 0.70710678f));
    CHECK(sdk::slerp_bone_quaternion3d(none, quarter, 0.5f, out));
    // Half of a quarter turn is 45 degrees, so sin and cos of 22.5.
    CHECK(near(out[1], 0.38268343f) && near(out[3], 0.92387953f));
    // q and -q describe one rotation, so the blend must hold it, not swing away from it.
    const float negated[4] = {0, -0.70710678f, 0, -0.70710678f};
    CHECK(sdk::slerp_bone_quaternion3d(quarter, negated, 0.5f, out));
    CHECK(near(std::fabs(out[1]), 0.70710678f) && near(std::fabs(out[3]), 0.70710678f));
    // An unnormalised input must not shrink the result.
    const float long_quat[4] = {0, 1.41421356f, 0, 1.41421356f};
    CHECK(sdk::slerp_bone_quaternion3d(none, long_quat, 1.0f, out));
    CHECK(near(out[1], 0.70710678f) && near(out[3], 0.70710678f));
    // A zero quaternion is refused rather than turned into a spin.
    const float zero[4] = {0, 0, 0, 0};
    float guard[4] = {1, 2, 3, 4};
    CHECK(!sdk::slerp_bone_quaternion3d(none, zero, 0.5f, guard));
    CHECK(guard[0] == 1.0f && guard[3] == 4.0f);
}

// Key lookup clamps outside the track, and can resume from where the last frame left off.
void key_lookup_clamps_and_resumes_from_a_hint() {
    const float times[4] = {0.0f, 0.5f, 1.0f, 2.0f};
    BoneKeySample3D sample = sdk::sample_bone_keys3d(times, 4, -1.0, sdk::skeleton3d_no_key);
    CHECK(sample.key == 0 && sample.next_key == 1 && near(sample.factor, 0.0f));
    sample = sdk::sample_bone_keys3d(times, 4, 0.25, sdk::skeleton3d_no_key);
    CHECK(sample.key == 0 && sample.next_key == 1 && near(sample.factor, 0.5f));
    sample = sdk::sample_bone_keys3d(times, 4, 0.5, sdk::skeleton3d_no_key);
    CHECK(sample.key == 1 && sample.next_key == 2 && near(sample.factor, 0.0f));
    sample = sdk::sample_bone_keys3d(times, 4, 9.0, sdk::skeleton3d_no_key);
    CHECK(sample.key == 3 && sample.next_key == 3 && near(sample.factor, 0.0f));
    // A hint starts the scan inside the track, and works backwards when the clock is rewound.
    sample = sdk::sample_bone_keys3d(times, 4, 1.5, 2);
    CHECK(sample.key == 2 && sample.next_key == 3 && near(sample.factor, 0.5f));
    sample = sdk::sample_bone_keys3d(times, 4, 0.1, 3);
    CHECK(sample.key == 0 && sample.next_key == 1 && near(sample.factor, 0.2f));
    // A one-key track has no span to divide by, so its weight is not a division result.
    sample = sdk::sample_bone_keys3d(times, 1, 3.0, sdk::skeleton3d_no_key);
    CHECK(sample.key == 0 && sample.next_key == 0 && near(sample.factor, 0.0f));
    CHECK(sdk::sample_bone_keys3d(nullptr, 0, 1.0, sdk::skeleton3d_no_key).key == sdk::skeleton3d_no_key);
}

// A blended key pose keeps position and scale linear while rotation arcs, and refuses a pose it
// cannot rotate instead of blending through it.
void key_poses_blend_with_the_right_interpolation() {
    Transform3DValue first = translation(0, 0, 0);
    first.scale = {1, 2, 3};
    Transform3DValue second = translation(4, -2, 6);
    second.scale = {3, 4, 5};
    second.rotation_y = second.rotation_w = 0.70710678f;
    Transform3DValue out;
    CHECK(sdk::blend_bone_pose3d(first, second, 0.5f, out));
    CHECK(near(out.position.x, 2.0f) && near(out.position.y, -1.0f) && near(out.position.z, 3.0f));
    CHECK(near(out.scale.x, 2.0f) && near(out.scale.z, 4.0f));
    CHECK(near(out.rotation_y, 0.38268343f));
    CHECK(sdk::blend_bone_pose3d(first, second, 0.0f, out));
    CHECK(pose_close(out, first));
    CHECK(sdk::blend_bone_pose3d(first, second, 1.0f, out));
    CHECK(pose_close(out, second));
    // A caller that ran the clip clock past the last key gets the end pose rather than an
    // extrapolated one, so a clip that overshoots cannot throw a bone off the rig.
    CHECK(sdk::blend_bone_pose3d(first, second, 2.0f, out));
    CHECK(pose_close(out, second));
    CHECK(sdk::blend_bone_pose3d(first, second, -1.0f, out));
    CHECK(pose_close(out, first));
    Transform3DValue unrotated = first;
    unrotated.rotation_x = unrotated.rotation_y = unrotated.rotation_z = unrotated.rotation_w = 0;
    CHECK(!sdk::blend_bone_pose3d(unrotated, second, 0.5f, out));
}

// Everything a rig file could get wrong is refused at the palette rather than drawn wrong.
void a_broken_rig_is_refused_not_drawn_wrong() {
    Affine3D palette[sdk::skeleton3d_max_bones];
    SkeletonBone3D bone;
    bone.parent = -1;
    const Transform3DValue move = translation(1, 0, 0);
    const Transform3DValue *const one[1] = {&move};
    CHECK(!sdk::build_bone_palette3d(nullptr, 1, nullptr, Affine3D{}, palette));
    CHECK(!sdk::build_bone_palette3d(&bone, 0, nullptr, Affine3D{}, palette));
    CHECK(!sdk::build_bone_palette3d(&bone, sdk::skeleton3d_max_bones + 1, nullptr, Affine3D{}, palette));
    CHECK(!sdk::build_bone_palette3d(&bone, 1, nullptr, Affine3D{}, nullptr));
    // A bone that points at itself or a later bone would read a parent slot not built yet.
    bone.parent = 0;
    CHECK(!sdk::build_bone_palette3d(&bone, 1, nullptr, Affine3D{}, palette));
    bone.parent = -1;
    // A flat bone would collapse the mesh, authored or derived.
    bone.has_inverse_bind = true;
    bone.inverse_bind = Affine3D{{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
    CHECK(!sdk::build_bone_palette3d(&bone, 1, one, Affine3D{}, palette));
    bone.has_inverse_bind = false;
    bone.rest.scale = {1, 0, 1};
    CHECK(!sdk::build_bone_palette3d(&bone, 1, one, Affine3D{}, palette));
    bone.rest.scale = {1, 1, 1};
    bone.rest = Transform3DValue{};
    // A keyframe an editor dragged off the numbers is caught at the palette, not in the pixels.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Transform3DValue drifted = translation(0, nan, 0);
    const Transform3DValue *const drifted_row[1] = {&drifted};
    CHECK(!sdk::build_bone_palette3d(&bone, 1, drifted_row, Affine3D{}, palette));
    // A key pose with no rotation in it at all is not a rotation, and guessing one would spin
    // the mesh by an angle nobody authored.
    Transform3DValue spin = translation(0, 0, 0);
    spin.rotation_x = spin.rotation_y = spin.rotation_z = spin.rotation_w = 0;
    const Transform3DValue *const spin_row[1] = {&spin};
    CHECK(!sdk::build_bone_palette3d(&bone, 1, spin_row, Affine3D{}, palette));
    // A non-finite root pose cannot be rescued by a good skeleton.
    Affine3D broken_root;
    broken_root.m[3] = nan;
    CHECK(!sdk::build_bone_palette3d(&bone, 1, one, broken_root, palette));
    // A valid 32-bone chain, the widest rig the format allows, is accepted.
    SkeletonBone3D chain[sdk::skeleton3d_max_bones];
    chain[0] = SkeletonBone3D{};
    chain[0].parent = -1;
    for(size_t index = 1; index < sdk::skeleton3d_max_bones; ++index) {
        chain[index].parent = int(index - 1);
        chain[index].rest = translation(0, 0.01f, 0);
    }
    CHECK(sdk::build_bone_palette3d(chain, sdk::skeleton3d_max_bones, nullptr, Affine3D{}, palette));
}

int main() {
    rest_pose_reproduces_the_mesh_exactly();
    animated_parent_carries_untouched_children();
    two_bone_blend_lands_between_the_bones();
    rotation_blend_takes_the_short_arc();
    key_lookup_clamps_and_resumes_from_a_hint();
    key_poses_blend_with_the_right_interpolation();
    a_broken_rig_is_refused_not_drawn_wrong();
    std::puts("Blit3D skeleton maths: rest chain, hierarchy carry, key blend and two-bone skinning passed");
    return EXIT_SUCCESS;
}
