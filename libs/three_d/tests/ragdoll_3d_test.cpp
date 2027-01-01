#include "../../tests/support/allocation_guard.hpp"
#include "ragdoll_3d.hpp"
#include "../../tests/support/check.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

// The ragdoll maths on its own: a 22-bone body with the helper bones real rigs carry (a motion root
// on the floor, a twist bone of no length, a head almost on top of its neck), dropped on planes.
// Run with --bench to print the cost of a step instead.
namespace {
using sdk::Affine3D;
using sdk::RagdollBody3D;
using sdk::Ragdoll3DContact;
using sdk::Ragdoll3DPose;
using sdk::Ragdoll3DSettings;
using sdk::SkeletonBone3D;
using sdk::Vec3D;

constexpr float step_seconds = 0.01f;
constexpr size_t bone_count = 22;
constexpr int left_thigh = 16, left_calf = 17, left_foot = 18;
struct Joint { int parent; float x, y, z; };
constexpr Joint humanoid[bone_count] = {
    {-1, 0, 0, 0}, {0, 0, 1, 0}, {1, 0, .12f, 0}, {2, 0, .14f, 0}, {3, 0, .14f, 0}, {4, 0, .14f, 0}, {5, 0, .05f, 0},
    {4, .04f, .1f, 0}, {7, .14f, 0, 0}, {8, 0, 0, 0}, {8, .26f, 0, .02f}, {10, .24f, 0, .02f},
    {4, -.04f, .1f, 0}, {12, -.14f, 0, 0}, {13, -.26f, 0, .02f}, {14, -.24f, 0, .02f},
    {1, .1f, -.05f, 0}, {16, 0, -.42f, .04f}, {17, 0, -.42f, -.04f},
    {1, -.1f, -.05f, 0}, {19, 0, -.42f, .04f}, {20, 0, -.42f, -.04f}};

struct Body {
    SkeletonBone3D bones[bone_count];
    Affine3D world[bone_count], previous[bone_count];
    Body() {
        for(size_t index = 0; index < bone_count; ++index) {
            const auto &joint = humanoid[index];
            bones[index].parent = joint.parent;
            bones[index].rest.position = {joint.x, joint.y, joint.z};
            const auto local = sdk::affine3d(bones[index].rest);
            world[index] = joint.parent < 0 ? local : sdk::affine3d_multiply(world[joint.parent], local);
            previous[index] = world[index];
        }
    }
    Ragdoll3DPose pose() const {
        Ragdoll3DPose result;
        result.bones = bones;
        result.bone_count = bone_count;
        result.world = world;
        return result;
    }
};
Vec3D joint_of(const Affine3D &matrix) { return {matrix.m[3], matrix.m[7], matrix.m[11]}; }
float distance(Vec3D a, Vec3D b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

// A floor at y = 0 and, when asked for, a wall the body may not pass at x = `wall`.
struct Room {
    float wall = 1e6f;
    bool floor = true;
    unsigned questions = 0;
    void begin(Vec3D, Vec3D) { ++questions; }
    unsigned touching(Vec3D centre, float radius, Ragdoll3DContact *contacts, unsigned capacity) const {
        unsigned count = 0;
        if(floor && centre.y < radius && count < capacity) contacts[count++] = {{0, 1, 0}, radius};
        if(centre.x > wall - radius && count < capacity) contacts[count++] = {{-1, 0, 0}, radius - wall};
        return count;
    }
    bool sweep(Vec3D centre, Vec3D move, float radius, Ragdoll3DContact &contact) const {
        if(!floor || centre.y < radius || centre.y + move.y >= radius) return false;
        contact = {{0, 1, 0}, radius};
        return true;
    }
};
Ragdoll3DSettings hit(float x, float z) {
    Ragdoll3DSettings settings;
    settings.impulse = {x, 1, z};
    settings.impulse_point = {0, 1.4f, 0};
    settings.impulse_radius = 1.5f;
    return settings;
}

// Every joint of the posed skeleton stays where the simulation put it, so the limbs the player sees
// neither stretch nor lag, and nothing ends below the floor or beyond the wall.
void a_falling_body_keeps_its_shape_and_comes_to_rest_inside_the_room() {
    const Body body;
    const Vec3D pushes[] = {{0, 0, -3}, {0, 0, 3}, {3, 0, 0}, {5, 0, 1}, {0, 0, 0}};
    for(const auto &push : pushes) {
        static RagdollBody3D ragdoll;
        Room room;
        room.wall = .9f;
        CHECK(ragdoll.start(body.pose(), hit(push.x, push.z)));
        // Which simulated point each joint started on; helper bones share one and have none.
        int point[bone_count];
        for(size_t bone = 0; bone < bone_count; ++bone) {
            point[bone] = -1;
            for(unsigned index = 0; index < ragdoll.particle_count(); ++index)
                if(distance(ragdoll.particle(index), joint_of(body.world[bone])) < 1e-5f) point[bone] = int(index);
        }
        CHECK(point[left_thigh] >= 0 && point[left_calf] >= 0 && point[left_foot] >= 0);
        Affine3D motion[bone_count];
        int steps = 0;
        for(; !ragdoll.resting(); ++steps) {
            CHECK(steps < 800);
            ragdoll.step(step_seconds, room);
            CHECK(ragdoll.motion(motion));
            Vec3D at[bone_count];
            for(size_t bone = 0; bone < bone_count; ++bone) {
                CHECK(sdk::affine3d_finite(motion[bone]));
                at[bone] = sdk::affine3d_point(motion[bone], joint_of(body.world[bone]));
                const int parent = humanoid[bone].parent;
                if(parent > 0) {
                    const float length = distance(joint_of(body.world[bone]), joint_of(body.world[parent]));
                    CHECK(std::fabs(distance(at[bone], at[parent]) - length) < 2e-4f);
                }
                if(point[bone] >= 0) CHECK(distance(at[bone], ragdoll.particle(unsigned(point[bone]))) < .07f);
            }
            for(unsigned index = 0; index < ragdoll.particle_count(); ++index) {
                // Nobody told the body how long its feet are, and the guessed toes start below the
                // floor. They are lifted out gently instead of being shot out.
                if(steps > 30) CHECK(ragdoll.particle(index).y > ragdoll.particle_radius(index) - .002f);
                CHECK(ragdoll.particle(index).x < room.wall - ragdoll.particle_radius(index) + .002f);
            }
        }
        // It rested because it stopped, not because its time ran out, and it is lying down.
        CHECK(ragdoll.age() < 7);
        CHECK(sdk::affine3d_point(motion[6], joint_of(body.world[6])).y < .6f);
    }
}

void a_resting_body_asks_nothing_and_stays_where_it_is() {
    const Body body;
    static RagdollBody3D ragdoll;
    Room room;
    CHECK(ragdoll.start(body.pose(), hit(0, -3)));
    while(!ragdoll.resting()) ragdoll.step(step_seconds, room);
    const auto questions = room.questions;
    const auto hand = ragdoll.particle(3);
    for(int step = 0; step < 100; ++step) ragdoll.step(step_seconds, room);
    CHECK(room.questions == questions);
    CHECK(distance(hand, ragdoll.particle(3)) == 0);
}

// A knee folds one way. Falling backwards with the legs underneath is where a free joint shows.
void knees_do_not_fold_forwards() {
    const Body body;
    for(const float push : {-4.0f, -2.0f, 2.0f, 4.0f}) {
        static RagdollBody3D ragdoll;
        Room room;
        CHECK(ragdoll.start(body.pose(), hit(.5f, push)));
        while(!ragdoll.resting()) {
            ragdoll.step(step_seconds, room);
            Affine3D motion[bone_count], undo;
            CHECK(ragdoll.motion(motion) && sdk::affine3d_inverse(motion[left_thigh], undo));
            const auto foot = sdk::affine3d_point(motion[left_foot], joint_of(body.world[left_foot]));
            // Seen from the thigh, in the pose the body was modelled in, forwards is +z.
            const auto shin = sdk::affine3d_point(undo, foot);
            CHECK(shin.z - joint_of(body.world[left_calf]).z < .1f);
        }
    }
}

void letting_go_does_not_move_the_pose_and_carries_on_with_the_clip() {
    Body body;
    // The whole body moved 2 cm along z during the last step: 2 units per second.
    for(auto &matrix : body.previous) matrix.m[11] -= .02f;
    auto pose = body.pose();
    pose.previous = body.previous;
    pose.seconds = step_seconds;
    static RagdollBody3D ragdoll;
    Room air;
    air.floor = false;
    Ragdoll3DSettings settings;
    settings.damping = 0;
    settings.max_seconds = .5f;
    CHECK(ragdoll.start(pose, settings));
    Affine3D motion[bone_count];
    CHECK(ragdoll.motion(motion));
    for(const auto &matrix : motion)
        for(unsigned index = 0; index < 12; ++index) CHECK(std::fabs(matrix.m[index] - Affine3D{}.m[index]) < 1e-5f);
    for(int step = 0; step < 20; ++step) ragdoll.step(step_seconds, air);
    CHECK(ragdoll.motion(motion));
    CHECK(std::fabs(motion[1].m[11] - .4f) < .01f);
    CHECK(motion[1].m[7] < -.18f && motion[1].m[7] > -.23f);
    // A body with no ground below it stops costing time all the same.
    for(int step = 0; step < 40; ++step) ragdoll.step(step_seconds, air);
    CHECK(ragdoll.resting());
}

void unusable_input_is_refused() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Body body;
    static RagdollBody3D ragdoll;
    Affine3D motion[bone_count];
    auto settings = hit(0, 1);
    settings.impulse.x = nan;
    CHECK(!ragdoll.start(body.pose(), settings));
    CHECK(ragdoll.resting() && !ragdoll.motion(motion));
    settings = {};
    settings.max_seconds = 0;
    CHECK(!ragdoll.start(body.pose(), settings));
    auto pose = body.pose();
    pose.bone_count = sdk::skeleton3d_max_bones + 1;
    CHECK(!ragdoll.start(pose, {}));
    // Every bone on one spot: there is nothing to fall.
    Body flat;
    for(auto &matrix : flat.world) matrix = Affine3D{};
    CHECK(!ragdoll.start(flat.pose(), {}));
    body.world[5].m[3] = nan;
    CHECK(!ragdoll.start(body.pose(), {}));
}

// Rigs that are not people still fall: no legs to pair, no spine, one chain.
void a_chain_falls_without_hips_or_shoulders() {
    SkeletonBone3D bones[6];
    Affine3D world[6];
    for(int index = 0; index < 6; ++index) {
        bones[index].parent = index - 1;
        bones[index].rest.position = {0, index ? .2f : .1f, 0};
        const auto local = sdk::affine3d(bones[index].rest);
        world[index] = index ? sdk::affine3d_multiply(world[index - 1], local) : local;
    }
    Ragdoll3DPose pose;
    pose.bones = bones;
    pose.bone_count = 6;
    pose.world = world;
    static RagdollBody3D ragdoll;
    CHECK(ragdoll.start(pose, hit(2, 0)));
    Room room;
    Affine3D motion[6];
    while(!ragdoll.resting()) ragdoll.step(step_seconds, room);
    CHECK(ragdoll.motion(motion));
    for(int index = 0; index < 6; ++index) {
        CHECK(sdk::affine3d_finite(motion[index]));
        const auto at = sdk::affine3d_point(motion[index], joint_of(world[index]));
        CHECK(at.y > -.01f && at.y < .4f);
    }
}

void nothing_is_allocated() {
    const Body body;
    static RagdollBody3D ragdoll;
    Room room;
    Affine3D motion[bone_count];
    const auto before = test_support::allocations;
    CHECK(ragdoll.start(body.pose(), hit(1, 2)));
    for(int step = 0; step < 50; ++step) {
        ragdoll.step(step_seconds, room);
        CHECK(ragdoll.motion(motion));
    }
    CHECK(test_support::allocations == before);
}

void bench() {
    using Clock = std::chrono::steady_clock;
    const auto micros = [](Clock::time_point from, Clock::time_point to) {
        return std::chrono::duration<double, std::micro>(to - from).count();
    };
    const Body body;
    static RagdollBody3D ragdoll;
    Room room;
    Affine3D motion[bone_count];
    double best_start = 1e9, best_step = 1e9, best_motion = 1e9, sink = 0;
    for(int run = 0; run < 200; ++run) {
        auto from = Clock::now();
        CHECK(ragdoll.start(body.pose(), hit(0, -3)));
        best_start = std::min(best_start, micros(from, Clock::now()));
        from = Clock::now();
        // The first second: flying, landing and sliding, which is where contacts are busiest.
        for(int step = 0; step < 100; ++step) ragdoll.step(step_seconds, room);
        best_step = std::min(best_step, micros(from, Clock::now()) / 100);
        from = Clock::now();
        for(int step = 0; step < 100; ++step) { ragdoll.motion(motion); sink += double(motion[3].m[3]); }
        best_motion = std::min(best_motion, micros(from, Clock::now()) / 100);
    }
    std::printf("ragdoll bones=%zu particles=%u bytes=%zu start_us=%.2f step_us=%.3f motion_us=%.3f sink=%g\n",
                bone_count, ragdoll.particle_count(), sizeof(RagdollBody3D), best_start, best_step, best_motion, sink);
}
}

int main(int count, char **arguments) {
    if(count > 1 && !std::strcmp(arguments[1], "--bench")) { bench(); return EXIT_SUCCESS; }
    a_falling_body_keeps_its_shape_and_comes_to_rest_inside_the_room();
    a_resting_body_asks_nothing_and_stays_where_it_is();
    knees_do_not_fold_forwards();
    letting_go_does_not_move_the_pose_and_carries_on_with_the_clip();
    unusable_input_is_refused();
    a_chain_falls_without_hips_or_shoulders();
    nothing_is_allocated();
    std::puts("Blit3D ragdoll maths: shape, rest, knees, launch, refusals and allocation passed");
    return EXIT_SUCCESS;
}
