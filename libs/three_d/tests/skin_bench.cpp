// Price the CPU work a skinned character costs per vertex, before it is ever wired into a
// scene component. Three arms isolate the two halves of the plan's cost question:
//   blend=0 update only   - the renderer side of moving a mesh: rewrite positions and
//                            normals into a dynamic mesh's own chunk storage.
//   blend=1 blend + update - what a 2-bone CPU skinning pass adds on top of that write.
//   blend=2 blend only    - the blend with no write, so the pair separates whose cost is whose.
// The blend is the arithmetic the pinned Pip3D overlay would hand a skinned mesh: for each
// vertex, two 3x4 matrix-vector multiplies plus a lerp, for position and for normal.
// It is scalar and NEON-free on purpose: an NEON version is a later lever, and pricing the
// boring version first is what keeps the later one honest.
//
// --player 1..64 times something else instead: SkeletonPlayer3D for that many characters, without any
// vertices. One frame is begin_update(), advance() and palette() for each. --player-mode plain is one
// clip, as before fades existed, fade is in the middle of a crossfade, upper adds an upper-body clip,
// and both does the two together with the upper body fading as well.
//
// Timings have no pass/fail budget, so this is EXCLUDE_FROM_ALL and outside CTest.
// It reports wall, process CPU and a frame checksum, the same three columns the renderer
// bench records, so a device record can quote it directly.
#include "three_d.hpp"
#include "skeleton_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace {
constexpr unsigned width = BLIT3D_BENCH_WIDTH, height = BLIT3D_BENCH_HEIGHT;
constexpr unsigned max_vertices = 3072, max_frames = 120, warmups = 4;
constexpr uint8_t max_bones = 8;

using WallClock = std::chrono::steady_clock;

[[noreturn]] void fail(const char* message) {
    std::fprintf(stderr, "skin_bench: %s\n", message);
    std::exit(1);
}
void require(bool ok, sdk::Error3D error) {
    if (!ok) std::fprintf(stderr, "skin_bench: renderer error %d\n", int(error));
    if (!ok) std::exit(1);
}

constexpr const char* process_cpu_clock =
#if defined(_WIN32)
    "GetProcessTimes";
#else
    "CLOCK_PROCESS_CPUTIME_ID";
#endif
uint64_t process_cpu_ns() {
#if defined(_WIN32)
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        fail("GetProcessTimes failed");
    const uint64_t hundred_ns = (uint64_t(kernel.dwHighDateTime) << 32 | kernel.dwLowDateTime)
                              + (uint64_t(user.dwHighDateTime) << 32 | user.dwLowDateTime);
    return hundred_ns * 100ull;
#else
    timespec value{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &value) != 0) fail("process CPU clock unavailable");
    return uint64_t(value.tv_sec) * 1000000000ull + uint64_t(value.tv_nsec);
#endif
}

struct Samples {
    std::array<double, max_frames> values{};
    void print(const char* prefix, unsigned count) {
        std::sort(values.begin(), values.begin() + count);
        const double median = (values[(count - 1) / 2] + values[count / 2]) * .5;
        const auto rank = [&](unsigned percentile) { return values[(count * percentile + 99) / 100 - 1]; };
        std::printf(" %s_min_us=%.3f %s_median_us=%.3f %s_p95_us=%.3f %s_p99_us=%.3f %s_max_us=%.3f",
                    prefix, values[0], prefix, median, prefix, rank(95), prefix, rank(99), prefix, values[count - 1]);
    }
};

struct Arguments {
    unsigned vertices = 512, frames = 32;
    // 0 = rewrite only, 1 = blend then rewrite, 2 = blend with no rewrite.
    unsigned blend = 1;
    // Bones the palette holds. The blend reads two of them per vertex regardless, so this
    // axis prices palette size (cache pressure) rather than blend arithmetic.
    unsigned bones = max_bones;
    // Draw the deformed mesh, which charges the rasteriser too; 0 times the CPU work alone.
    bool render = false;
    unsigned texture_size = 32;
    // Characters for the SkeletonPlayer3D arm, or 0 for the vertex arms; and whether they fade and aim.
    unsigned player = 0;
    bool player_fade = false, player_upper = false;
};

Arguments arguments(int argc, char** argv) {
    Arguments result;
    const auto number = [](const char* text) {
        if (!text || !*text) { std::fprintf(stderr, "usage: skin_bench [--vertices 3..3072] [--frames 1..120] [--blend 0|1|2] [--bones 1..8] [--render] [--texture-size 8..256]\n       skin_bench --player 1..64 [--player-mode plain|fade|upper|both] [--frames 1..120]\n"); std::exit(2); }
        unsigned value = 0;
        for (; *text; ++text) { if (*text < '0' || *text > '9') std::exit(2); value = value * 10 + unsigned(*text - '0'); }
        return value;
    };
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--vertices")) result.vertices = number(argv[++i]);
        else if (!std::strcmp(argv[i], "--frames")) result.frames = number(argv[++i]);
        else if (!std::strcmp(argv[i], "--blend")) result.blend = number(argv[++i]);
        else if (!std::strcmp(argv[i], "--bones")) result.bones = number(argv[++i]);
        else if (!std::strcmp(argv[i], "--render")) result.render = true;
        else if (!std::strcmp(argv[i], "--texture-size")) result.texture_size = number(argv[++i]);
        else if (!std::strcmp(argv[i], "--player")) {
            result.player = number(argv[++i]);
            if (!result.player || result.player > 64) fail("--player must be 1..64");
        } else if (!std::strcmp(argv[i], "--player-mode")) {
            const char* mode = ++i < argc ? argv[i] : "";
            const bool both = !std::strcmp(mode, "both");
            result.player_fade = both || !std::strcmp(mode, "fade");
            result.player_upper = both || !std::strcmp(mode, "upper");
            if (!result.player_fade && !result.player_upper && std::strcmp(mode, "plain")) fail("--player-mode must be plain, fade, upper or both");
        }
        else { std::fprintf(stderr, "skin_bench: unknown option %s\n", argv[i]); std::exit(2); }
    }
    // Odd counts below six cannot make a closed quad strip; the fixture builds four
    // vertices and six faces at a time, so the vertex count must be a multiple of four.
    if (result.vertices < 4 || result.vertices > max_vertices || result.vertices % 4) fail("--vertices must be 4..3072 and a multiple of four");
    if (!result.frames || result.frames > max_frames) fail("--frames must be 1..120");
    if (result.blend > 2) fail("--blend must be 0, 1 or 2");
    if (!result.bones || result.bones > max_bones) fail("--bones must be 1..8");
    const unsigned size = result.texture_size;
    if (size < 8 || size > 256 || (size & (size - 1))) fail("--texture-size must be a power of two in 8..256");
    return result;
}

// Row-major 3x4, the same shape .skel.json's inverse_bind documents.
struct Bone {
    float m[12];
};
// The deforming pose the plan cares about: a limb swinging, so the pose rotates around a
// joint and translates it. Deterministic per bone, no time dependence beyond the frame.
Bone swing_bone(unsigned bone, float phase) {
    const float angle = 0.55f * phase + 0.8f * float(bone);
    const float c = std::cos(angle), s = std::sin(angle);
    Bone bone_out{};
    bone_out.m[0] = c;  bone_out.m[1] = 0.f; bone_out.m[2] = s;  bone_out.m[3] = 0.12f * float(bone + 1);
    bone_out.m[4] = 0.f; bone_out.m[5] = 1.f; bone_out.m[6] = 0.f; bone_out.m[7] = 0.05f * s;
    bone_out.m[8] = -s; bone_out.m[9] = 0.f; bone_out.m[10] = c; bone_out.m[11] = 0.f;
    return bone_out;
}

// One 2-bone linear blend skinning step, position and normal. Kept as one function so the
// cost is "the blend", not an inlined accident of the caller.
void skin_vertex(const Bone& a, const Bone& b, float weight,
                 const float* rest_position, const float* rest_normal,
                 float* out_position, float* out_normal) {
    const float inv = 1.f - weight;
    for (int component = 0; component < 3; ++component) {
        const float pa = a.m[component * 4 + 0] * rest_position[0]
                       + a.m[component * 4 + 1] * rest_position[1]
                       + a.m[component * 4 + 2] * rest_position[2]
                       + a.m[component * 4 + 3];
        const float pb = b.m[component * 4 + 0] * rest_position[0]
                       + b.m[component * 4 + 1] * rest_position[1]
                       + b.m[component * 4 + 2] * rest_position[2]
                       + b.m[component * 4 + 3];
        out_position[component] = weight * pa + inv * pb;
    }
    // Normals drop the translation column, which is the only difference from the point blend.
    for (int component = 0; component < 3; ++component) {
        const float na = a.m[component * 4 + 0] * rest_normal[0]
                       + a.m[component * 4 + 1] * rest_normal[1]
                       + a.m[component * 4 + 2] * rest_normal[2];
        const float nb = b.m[component * 4 + 0] * rest_normal[0]
                       + b.m[component * 4 + 1] * rest_normal[1]
                       + b.m[component * 4 + 2] * rest_normal[2];
        out_normal[component] = weight * na + inv * nb;
    }
}

// A quad strip standing in the view: N/4 quads side by side, each 4 vertices and 6 faces,
// which makes the face count (and so the rasteriser charge) a fixed function of the vertex
// count being priced. Faces point at the camera, so a deformed mesh is lit and measurable.
struct Fixture {
    // Positions and normals are vertex_count * 3; the skin streams are vertex_count, and the
    // weight is in 256ths exactly like a .mesh.json skin row.
    std::vector<float> rest_position;
    std::vector<float> rest_normal;
    std::vector<float> pose_position;
    std::vector<float> pose_normal;
    std::vector<uint8_t> bone_a;
    std::vector<uint8_t> bone_b;
    std::vector<uint8_t> weight;
    std::vector<sdk::Vertex3D> vertices;
    std::vector<uint32_t> indices;
    unsigned quads = 0;

    void build(unsigned vertex_count) {
        quads = vertex_count / 4;
        rest_position.resize(size_t(vertex_count) * 3);
        rest_normal.resize(size_t(vertex_count) * 3);
        pose_position.resize(size_t(vertex_count) * 3);
        pose_normal.resize(size_t(vertex_count) * 3);
        bone_a.resize(vertex_count);
        bone_b.resize(vertex_count);
        weight.resize(vertex_count);
        vertices.reserve(vertex_count);
        for (unsigned quad = 0; quad < quads; ++quad) {
            const float x = (float(quad % 64) - 31.5f) * 0.045f;
            const float y = (float(quad / 64) - 2.f) * 0.45f;
            const unsigned base = quad * 4;
            const float corners[4][2]{{x, y}, {x + 0.045f, y}, {x + 0.045f, y + 0.45f}, {x, y + 0.45f}};
            for (unsigned corner = 0; corner < 4; ++corner) {
                const unsigned vertex = base + corner;
                rest_position[vertex * 3 + 0] = corners[corner][0];
                rest_position[vertex * 3 + 1] = corners[corner][1];
                rest_position[vertex * 3 + 2] = 0.f;
                rest_normal[vertex * 3 + 0] = 0.f;
                rest_normal[vertex * 3 + 1] = 0.f;
                rest_normal[vertex * 3 + 2] = -1.f;
                bone_a[vertex] = uint8_t(vertex % max_bones);
                bone_b[vertex] = uint8_t((vertex + 1) % max_bones);
                weight[vertex] = uint8_t(64 + (vertex % 128));
            }
        }
        // Rest pose starts as the pose, so blend=0 (rewrite without blending) writes a shape
        // rather than leaving the rest buffer aliased to itself.
        pose_position = rest_position;
        pose_normal = rest_normal;
    }
    // Rebuild the Mesh3DView's vertices from the current pose buffer. Only needed when the
    // mesh is (re)created; update_dynamic_mesh takes bare position/normal arrays.
    void fill_view() {
        const unsigned count = quads * 4;
        vertices.assign(count, sdk::Vertex3D{});
        indices.clear();
        for (unsigned quad = 0; quad < quads; ++quad) {
            const unsigned base = quad * 4;
            for (unsigned corner = 0; corner < 4; ++corner) {
                const unsigned vertex = base + corner;
                auto& target = vertices[vertex];
                target.position = {rest_position[vertex * 3 + 0], rest_position[vertex * 3 + 1], rest_position[vertex * 3 + 2]};
                target.normal = {rest_normal[vertex * 3 + 0], rest_normal[vertex * 3 + 1], rest_normal[vertex * 3 + 2]};
                target.u = float(corner & 1);
                target.v = float(corner >> 1);
            }
            indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
    }
    void blend(const std::vector<Bone>& palette, float phase) {
        for (unsigned quad = 0; quad < quads; ++quad) {
            const unsigned base = quad * 4;
            for (unsigned corner = 0; corner < 4; ++corner) {
                const unsigned vertex = base + corner;
                const Bone& a = palette[bone_a[vertex] % palette.size()];
                const Bone& b = palette[bone_b[vertex] % palette.size()];
                skin_vertex(a, b, float(weight[vertex]) * (1.f / 255.f),
                            rest_position.data() + vertex * 3, rest_normal.data() + vertex * 3,
                            pose_position.data() + vertex * 3, pose_normal.data() + vertex * 3);
            }
        }
    }
};

struct Surface {
    static constexpr size_t guard = 32, padding = 16, stride = width * 2 + padding;
    alignas(16) std::array<uint8_t, guard * 2 + stride * height> bytes{};
    blit::Surface target;
    Surface() : target(bytes.data() + guard, blit::PixelFormat::RGB565, blit::Size(width, height)) {
        bytes.fill(0xa5);
        target.row_stride = static_cast<uint16_t>(stride);
    }
    void check_guards() const {
        for (size_t i = 0; i < guard; ++i)
            if (bytes[i] != 0xa5 || bytes[bytes.size() - 1 - i] != 0xa5) fail("surface guard overwritten");
        for (unsigned y = 0; y < height; ++y)
            for (size_t i = width * 2; i < stride; ++i)
                if (bytes[guard + y * stride + i] != 0xa5) fail("surface row padding overwritten");
    }
    uint64_t checksum() const {
        uint64_t hash = 14695981039346656037ull;
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width * 2; ++x)
                hash = (hash ^ bytes[guard + y * stride + x]) * 1099511628211ull;
        return hash;
    }
};
}

// A person of 24 bones: hips, then a spine chain whose bones carry the arms and head, then the legs.
// Every bone has a track with 16 keys, which is what a converted motion capture clip looks like.
int bench_player(const Arguments& args) {
    constexpr unsigned bone_count = 24, legs = 16, keys = 16;
    sdk::SkeletonBone3D bones[bone_count];
    for (unsigned bone = 1; bone < bone_count; ++bone) {
        bones[bone].parent = bone == legs ? 0 : int(bone) - 1;
        bones[bone].rest.position = {.02f, .1f, 0};
    }
    for (auto& bone : bones) bone.has_inverse_bind = true;
    const auto clip = [&](float duration, float swing) {
        sdk::AnimationClip3D result;
        result.duration = duration;
        for (unsigned bone = 0; bone < bone_count; ++bone) {
            sdk::BoneTrack3D track;
            track.bone = uint8_t(bone);
            for (unsigned key = 0; key < keys; ++key) {
                sdk::BoneKey3D entry;
                entry.time = duration * float(key) / float(keys - 1);
                const float angle = swing * std::sin(float(key) * .42f + float(bone));
                entry.pose.position = bones[bone].rest.position;
                entry.pose.rotation_x = std::sin(angle);
                entry.pose.rotation_w = std::cos(angle);
                track.keys.push_back(entry);
            }
            result.tracks.push_back(track);
        }
        return result;
    };
    const auto walk = clip(1.1f, .3f), run = clip(.7f, .6f), aim = clip(2, .05f);
    using Part = sdk::AnimationPart3D;
    std::vector<sdk::SkeletonPlayer3D> players(args.player);
    for (auto& player : players) {
        if (!player.set_skeleton(bones, bone_count)) fail("the bench skeleton was refused");
        player.set_upper_body(1);
        player.play(Part::Body, &walk);
        // A fade that outlasts the run, so that every frame pays for it.
        constexpr float endless = 1000;
        if (args.player_fade) player.play(Part::Body, &run, {1, true, endless});
        if (args.player_upper) player.play(Part::UpperBody, &aim, {1, true, args.player_fade ? endless : 0});
    }
    Samples wall, cpu;
    sdk::Affine3D palette[bone_count];
    double sum = 0;
    for (unsigned i = 0; i < warmups + args.frames; ++i) {
        const auto cpu_start = process_cpu_ns();
        const auto wall_start = WallClock::now();
        for (auto& player : players) {
            player.begin_update();
            player.advance(.01f);
            if (!player.palette(sdk::Affine3D{}, palette)) fail("the bench pose was refused");
            sum += double(palette[bone_count - 1].m[3]);
        }
        const auto wall_end = WallClock::now();
        if (i < warmups) continue;
        wall.values[i - warmups] = std::chrono::duration<double, std::micro>(wall_end - wall_start).count();
        cpu.values[i - warmups] = double(process_cpu_ns() - cpu_start) / 1000.0;
    }
    std::printf("skin_bench_version=1 player=%u player_fade=%u player_upper=%u player_bones=%u player_bytes=%zu frames=%u warmups=%u"
                " compiler_id=%s compiler_version=%s build_config=%s process_cpu_clock=%s", args.player, unsigned(args.player_fade),
                unsigned(args.player_upper), bone_count, sizeof(sdk::SkeletonPlayer3D), args.frames, warmups,
                BLIT3D_BENCH_COMPILER_ID, BLIT3D_BENCH_COMPILER_VERSION, BLIT3D_BENCH_BUILD_CONFIG, process_cpu_clock);
    wall.print("player_wall", args.frames);
    cpu.print("player_process_cpu", args.frames);
    std::printf(" pose_sum=%.6f\n", sum);
    return EXIT_SUCCESS;
}

int main(int argc, char** argv) {
    const auto args = arguments(argc, argv);
    if (args.player) return bench_player(args);
    if (sdk::Renderer3D::render_width() != width || sdk::Renderer3D::render_height() != height)
        fail("benchmark configuration differs from renderer");

    Fixture fixture;
    fixture.build(args.vertices);
    fixture.fill_view();
    const unsigned vertex_count = fixture.quads * 4;
    const unsigned face_count = fixture.quads * 6;

    std::vector<uint16_t> checker(size_t(args.texture_size) * args.texture_size);
    for (unsigned y = 0; y < args.texture_size; ++y)
        for (unsigned x = 0; x < args.texture_size; ++x) {
            const uint16_t rgb565 = ((x / 4 + y / 4) & 1) ? 0x04dd : 0xfca4;
            checker[size_t(y) * args.texture_size + x] = uint16_t(((rgb565 & 31) << 11) | (rgb565 & 0x7e0) | (rgb565 >> 11));
        }

    sdk::Error3D error = sdk::Error3D::None;
    sdk::Config3D config;
    config.max_meshes = 2;
    config.max_textures = 1;
    config.max_instances = 1;
    // A dynamic mesh holds positions, normals and UVs per slot plus the chunk table; size the
    // budget from the fixture so the run measures the write, not a rejection.
    config.resource_budget_bytes = size_t(vertex_count) * 12u + size_t(face_count) * 6u + 32u * 1024u;
    auto renderer = sdk::Renderer3D::create(config, error);
    if (!renderer) fail("renderer create failed");

    const uint16_t texture_side = uint16_t(args.texture_size);
    sdk::Texture3D texture = renderer->create_texture({checker.data(), texture_side, texture_side, nullptr}, error);
    require(bool(texture), error);
    const sdk::Mesh3DView view{fixture.vertices.data(), vertex_count, fixture.indices.data(), face_count, nullptr};
    const sdk::Mesh3D mesh = renderer->create_dynamic_mesh(view, error);
    require(bool(mesh), error);
    const sdk::Instance3D instance = renderer->create_instance(mesh, texture, error);
    require(bool(instance), error);

    const sdk::Transform3DValue identity{};
    require(renderer->set_transform(instance, identity, error), error);
    sdk::Color3D tint{};
    require(renderer->set_material(instance, texture, tint, error), error);
    sdk::Camera3DValue camera;
    camera.position = {0, 0, -3};
    camera.target = {0, 0, 0};
    camera.fov_degrees = 60;
    camera.near_plane = 0.1f;
    camera.far_plane = 20;
    require(renderer->set_camera(camera, error), error);
    require(renderer->set_directional_light({0, 0, -1}, {255, 255, 255}, 1.f, error), error);
    require(renderer->set_ambient(0.2f, error), error);

    std::vector<Bone> palette(args.bones);
    Surface surface;

    for (unsigned i = 0; i < warmups; ++i) {
        for (unsigned bone = 0; bone < palette.size(); ++bone) palette[bone] = swing_bone(bone, float(i) * 0.3f);
        if (args.blend != 0) fixture.blend(palette, float(i) * 0.3f);
        require(renderer->update_dynamic_mesh(mesh,
            reinterpret_cast<const sdk::Vec3D*>(fixture.pose_position.data()),
            reinterpret_cast<const sdk::Vec3D*>(fixture.pose_normal.data()),
            vertex_count, error), error);
        if (args.render) require(renderer->render(surface.target, error), error);
    }
    surface.check_guards();
    const uint64_t checksum_after_warmup = surface.checksum();

    Samples wall, cpu, blend_only;
    for (unsigned i = 0; i < args.frames; ++i) {
        const float phase = float(warmups + i) * 0.3f;
        for (unsigned bone = 0; bone < palette.size(); ++bone) palette[bone] = swing_bone(bone, phase);
        const auto cpu_start = process_cpu_ns();
        const auto wall_start = WallClock::now();
        // The blend sits inside the frame's interval because a skinned frame pays for it.
        const auto blend_start = WallClock::now();
        if (args.blend != 0) fixture.blend(palette, phase);
        const auto blend_end = WallClock::now();
        const auto update_start = WallClock::now();
        if (args.blend != 2) {
            require(renderer->update_dynamic_mesh(mesh,
                reinterpret_cast<const sdk::Vec3D*>(fixture.pose_position.data()),
                reinterpret_cast<const sdk::Vec3D*>(fixture.pose_normal.data()),
                vertex_count, error), error);
        }
        if (args.render) require(renderer->render(surface.target, error), error);
        const auto wall_end = WallClock::now();
        const auto cpu_end = process_cpu_ns();
        wall.values[i] = std::chrono::duration<double, std::micro>(wall_end - wall_start).count();
        cpu.values[i] = double(cpu_end - cpu_start) / 1000.0;
        blend_only.values[i] = std::chrono::duration<double, std::micro>(blend_end - blend_start).count();
    }
    // A --render run hashes the drawn frames. With --render off nothing was ever drawn, so
    // the only hash on offer is the cleared surface; reporting it as `checksum` would be a
    // lie, so the report states which kind of hash it is.
    const bool drew = args.render;
    const uint64_t reported = drew ? surface.checksum() : checksum_after_warmup;
    const sdk::Stats3D stats = renderer->stats();
    std::printf("skin_bench_version=1 vertices=%u faces=%u bones=%u blend=%u render=%u"
                " frames=%u warmups=%u width=%u height=%u bands=%d"
                " texture=%u mesh_bytes=%zu resource_bytes=%zu"
                " mesh=%s compiler_id=%s compiler_version=%s consumer_cxx=17 build_config=%s process_cpu_clock=%s",
                vertex_count, face_count, unsigned(palette.size()), args.blend, args.render ? 1u : 0u,
                args.frames, warmups, width, height, BLIT3D_BENCH_BANDS,
                args.texture_size, size_t(vertex_count) * 12u, stats.resource_bytes,
                "procedural-quad-strip",
                BLIT3D_BENCH_COMPILER_ID, BLIT3D_BENCH_COMPILER_VERSION, BLIT3D_BENCH_BUILD_CONFIG,
                process_cpu_clock);
    wall.print("frame_wall", args.frames);
    cpu.print("frame_process_cpu", args.frames);
    blend_only.print("blend_wall", args.frames);
    std::printf(" checksum_kind=%s checksum=%016llx\n",
                drew ? "drawn-frames" : "undrawn-surface",
                static_cast<unsigned long long>(reported));
    return EXIT_SUCCESS;
}
