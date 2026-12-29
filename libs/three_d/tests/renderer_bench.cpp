#include "three_d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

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
using WallClock = std::chrono::steady_clock;
constexpr unsigned max_cubes = 512, max_frames = 120, warmups = 4;
constexpr unsigned width = BLIT3D_BENCH_WIDTH, height = BLIT3D_BENCH_HEIGHT;
constexpr unsigned texture_size = 32;

[[noreturn]] void fail(const char* message) {
    std::fprintf(stderr, "renderer_bench: %s\n", message);
    std::exit(1);
}
void require(bool result, sdk::Error3D error) {
    if (!result || error != sdk::Error3D::None)
        fail(sdk::error_text(error));
}

struct Arguments {
    unsigned cubes = 64, frames = 16, lights = 0;
    bool moving_camera = false, textured = true, flat = false, vertex_colors = false;
    const char* capture_prefix = nullptr;
};
[[noreturn]] void usage() {
    std::fprintf(stderr, "usage: blit_renderer_bench [--cubes 1|64|512] [--frames 1..120] [--lights 0..4] "
                         "[--moving-camera] [--untextured] [--flat] [--vertex-colors] [--capture-prefix PATH]\n");
    std::exit(2);
}
unsigned number(const char* text) {
    if (!*text) usage();
    unsigned result = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9') usage();
        result = result * 10 + unsigned(*text - '0');
        if (result > max_cubes) usage();
    }
    return result;
}
Arguments arguments(int argc, char** argv) {
    Arguments result;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--moving-camera")) {
            result.moving_camera = true;
        } else if (!std::strcmp(argv[i], "--untextured")) {
            // Untextured Gouraud takes the Smooth (per-vertex RGB) raster path.
            result.textured = false;
        } else if (!std::strcmp(argv[i], "--flat")) {
            result.flat = true;
        } else if (!std::strcmp(argv[i], "--vertex-colors")) {
            result.vertex_colors = true;
        } else if (!std::strcmp(argv[i], "--cubes")) {
            if (++i == argc) usage();
            result.cubes = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--frames")) {
            if (++i == argc) usage();
            result.frames = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--lights")) {
            // Forward point-light slots, all lit through the whole run. Answers whether
            // per-pixel lighting ever dominates; 4 is the renderer's fixed slot count.
            if (++i == argc) usage();
            result.lights = number(argv[i]);
        } else if (!std::strcmp(argv[i], "--capture-prefix")) {
            if (++i == argc || !*argv[i] || argv[i][0] == '-') usage();
            result.capture_prefix = argv[i];
        } else {
            usage();
        }
    }
    if ((result.cubes != 1 && result.cubes != 64 && result.cubes != 512) ||
        result.lights > 4 || !result.frames || result.frames > max_frames) usage();
    return result;
}

// Fixed-size fixture storage is reused, never grown during a measurement.
struct Geometry {
    std::array<sdk::Vertex3D, max_cubes * 24> vertices{};
    std::array<uint32_t, max_cubes * 36> indices{};
    // A different colour on each corner of every cube face, so each face is a gradient.
    std::array<sdk::Color3D, max_cubes * 24> colors{};
    void generate(unsigned cubes) {
        constexpr float q = .55f;
        constexpr sdk::Vertex3D faces[6][4] = {
            {{{-q,-q,-q},{0,0,-1},0,1},{{-q,q,-q},{0,0,-1},0,0},{{q,q,-q},{0,0,-1},1,0},{{q,-q,-q},{0,0,-1},1,1}},
            {{{-q,-q,q},{-1,0,0},0,1},{{-q,q,q},{-1,0,0},0,0},{{-q,q,-q},{-1,0,0},1,0},{{-q,-q,-q},{-1,0,0},1,1}},
            {{{q,-q,-q},{1,0,0},0,1},{{q,q,-q},{1,0,0},0,0},{{q,q,q},{1,0,0},1,0},{{q,-q,q},{1,0,0},1,1}},
            {{{q,-q,q},{0,0,1},0,1},{{q,q,q},{0,0,1},0,0},{{-q,q,q},{0,0,1},1,0},{{-q,-q,q},{0,0,1},1,1}},
            {{{-q,q,-q},{0,1,0},0,1},{{-q,q,q},{0,1,0},0,0},{{q,q,q},{0,1,0},1,0},{{q,q,-q},{0,1,0},1,1}},
            {{{-q,-q,q},{0,-1,0},0,1},{{-q,-q,-q},{0,-1,0},0,0},{{q,-q,-q},{0,-1,0},1,0},{{q,-q,q},{0,-1,0},1,1}}
        };
        constexpr unsigned triangle_indices[]{0,1,2,0,2,3};
        const int side = cubes == 1 ? 1 : cubes == 64 ? 4 : 8;
        for (unsigned cube = 0; cube < cubes; ++cube) {
            const float x = (int(cube % side) - (side - 1) * .5f) * 1.6f;
            const float y = (int(cube / side % side) - (side - 1) * .5f) * 1.6f;
            const float z = 9 + int(cube / (side * side)) * 2.0f;
            for (unsigned face = 0; face < 6; ++face) {
                const unsigned base = cube * 24 + face * 4;
                for (unsigned vertex = 0; vertex < 4; ++vertex) {
                    auto value = faces[face][vertex];
                    value.position.x += x;
                    value.position.y += y;
                    value.position.z += z;
                    vertices[base + vertex] = value;
                    constexpr sdk::Color3D corner_colors[4]{{255,64,32},{32,255,64},{64,32,255},{255,255,255}};
                    colors[base + vertex] = corner_colors[vertex];
                }
                for (unsigned index = 0; index < 6; ++index)
                    indices[cube * 36 + face * 6 + index] = base + triangle_indices[index];
            }
        }
    }
};

struct Frame {
    static constexpr size_t guard = 32, padding = 16, stride = width * 2 + padding;
    alignas(16) std::array<uint8_t, guard * 2 + stride * height> bytes{};
    blit::Surface surface;
    Frame() : surface(bytes.data() + guard, blit::PixelFormat::RGB565, blit::Size(width, height)) {
        bytes.fill(0xa5);
        surface.row_stride = static_cast<uint16_t>(stride);
    }
    void check_guards() const {
        for (size_t i = 0; i < guard; ++i)
            if (bytes[i] != 0xa5 || bytes[bytes.size() - 1 - i] != 0xa5)
                fail("surface guard overwritten");
        for (unsigned y = 0; y < height; ++y)
            for (size_t i = width * 2; i < stride; ++i)
                if (bytes[guard + y * stride + i] != 0xa5)
                    fail("surface row padding overwritten");
    }
    uint64_t checksum() const {
        uint64_t hash = 14695981039346656037ull;
        for (unsigned y = 0; y < height; ++y)
            for (unsigned x = 0; x < width * 2; ++x)
                hash = (hash ^ bytes[guard + y * stride + x]) * 1099511628211ull;
        return hash;
    }
    void capture(const char* prefix) const {
        const std::string path = std::string(prefix) + ".ppm";
        FILE* file = std::fopen(path.c_str(), "wb");
        if (!file) fail("cannot open capture");
        if (std::fprintf(file, "P6\n%u %u\n255\n", width, height) < 0)
            fail("cannot write capture header");
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                uint16_t pixel;
                std::memcpy(&pixel, bytes.data() + guard + y * stride + x * 2, sizeof(pixel));
                // SDK RGB565 stores red low and blue high, not canonical RGB565.
                const uint8_t rgb[]{uint8_t((pixel & 31) * 255 / 31),
                                    uint8_t(((pixel >> 5) & 63) * 255 / 63),
                                    uint8_t((pixel >> 11) * 255 / 31)};
                if (std::fwrite(rgb, 1, sizeof(rgb), file) != sizeof(rgb))
                    fail("cannot write capture pixels");
            }
        }
        if (std::fclose(file)) fail("cannot close capture");
    }
};

#if defined(_WIN32)
constexpr const char* process_cpu_clock = "GetProcessTimes";
uint64_t process_cpu_ns() {
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        fail("process CPU clock unavailable");
    const uint64_t kernel_ticks = (uint64_t(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
    const uint64_t user_ticks = (uint64_t(user.dwHighDateTime) << 32) | user.dwLowDateTime;
    return (kernel_ticks + user_ticks) * 100;
}
#else
constexpr const char* process_cpu_clock = "CLOCK_PROCESS_CPUTIME_ID";
uint64_t process_cpu_ns() {
    timespec value{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &value)) fail("process CPU clock unavailable");
    return uint64_t(value.tv_sec) * 1000000000ull + uint64_t(value.tv_nsec);
}
#endif

struct Samples {
    std::array<double, max_frames> values{};
    void print(const char* prefix, unsigned count) {
        std::sort(values.begin(), values.begin() + count);
        const double median = (values[(count - 1) / 2] + values[count / 2]) * .5;
        // Nearest rank, including for very short runs; no interpolated tail claims.
        const auto rank = [&](unsigned percentile) { return values[(count * percentile + 99) / 100 - 1]; };
        std::printf(" %s_min_us=%.3f %s_median_us=%.3f %s_p95_us=%.3f %s_p99_us=%.3f %s_max_us=%.3f",
                    prefix, values[0], prefix, median, prefix, rank(95), prefix, rank(99), prefix, values[count - 1]);
    }
};
}

int main(int argc, char** argv) {
    const auto args = arguments(argc, argv);
    if (sdk::Renderer3D::render_width() != width || sdk::Renderer3D::render_height() != height)
        fail("benchmark configuration differs from renderer");
    static Geometry geometry;
    static Frame frame;
    geometry.generate(args.cubes);
    std::array<uint16_t, texture_size * texture_size> checker{};
    for (unsigned y = 0; y < texture_size; ++y) {
        for (unsigned x = 0; x < texture_size; ++x) {
            const uint16_t rgb565 = ((x / 4 + y / 4) & 1) ? 0x04dd : 0xfca4;
            checker[y * texture_size + x] = uint16_t(((rgb565 & 31) << 11) | (rgb565 & 0x7e0) | (rgb565 >> 11));
        }
    }
    sdk::Config3D config;
    config.max_meshes = config.max_textures = config.max_instances = 1;
    config.max_billboards = 1;
    config.resource_budget_bytes = 4 * 1024 * 1024;
    config.clear_color = {16,25,45};
    sdk::Error3D error = sdk::Error3D::None;
    auto renderer = sdk::Renderer3D::create(config, error);
    require(bool(renderer), error);
    const auto mesh = renderer->create_mesh({geometry.vertices.data(), args.cubes * 24u,
                                            geometry.indices.data(), args.cubes * 36u,
                                            args.vertex_colors ? geometry.colors.data() : nullptr}, error);
    require(bool(mesh), error);
    const auto texture = renderer->create_texture({checker.data(), texture_size, texture_size}, error);
    require(bool(texture), error);
    const auto instance = renderer->create_instance(mesh, args.textured ? texture : sdk::Texture3D{}, error);
    require(bool(instance), error);
    sdk::MeshRenderOptions3D options;
    options.lighting = args.flat ? sdk::LightingMode3D::Flat : sdk::LightingMode3D::Gouraud;
    options.texture_mapping = sdk::TextureMapping3D::Perspective;
    options.double_sided = true;
    options.filter = sdk::TextureFilter3D::Nearest;
    const bool options_set = renderer->set_render_options(instance, options, error);
    require(options_set, error);
    const bool light_set = renderer->set_directional_light({0,0,1}, {255,255,255}, .8f, error);
    require(light_set, error);
    // Lights sit around the cube grid so their falloff covers real span area. Positions
    // are static, keeping the measured delta attributable to per-pixel lighting alone.
    for (unsigned slot = 0; slot < args.lights; ++slot) {
        const float angle = float(slot) * 1.5707963f;
        const bool point_set = renderer->set_point_light(uint8_t(slot),
            {std::sin(angle) * 4.0f, std::cos(angle) * 4.0f, 10.0f}, {255,255,255}, 8.0f, .9f, error);
        require(point_set, error);
    }

    std::array<sdk::Camera3DValue, max_frames> cameras{};
    for (unsigned i = 0; i < args.frames; ++i) {
        auto& camera = cameras[i];
        camera.position = {0,0,0};
        camera.target = {0,0,1};
        camera.far_plane = 40;
        if (args.moving_camera) {
            // Fixed frame-index path, independent of measured speed or frame count.
            const float phase = float(i) * .075f;
            camera.position = {std::sin(phase) * .75f, std::cos(phase) * .25f, 0};
            camera.target = {0,0,9};
        }
    }
    const bool camera_set = renderer->set_camera(cameras[0], error);
    require(camera_set, error);
    for (unsigned i = 0; i < warmups; ++i) {
        const bool rendered = renderer->render(frame.surface, error);
        require(rendered, error);
    }
    Samples wall, cpu;
    for (unsigned i = 0; i < args.frames; ++i) {
        const bool positioned = renderer->set_camera(cameras[i], error);
        require(positioned, error);
        // CPU surrounds the wall interval and includes every process thread.
        // Its clock-call overhead is not subtracted. These are not additive times.
        const auto cpu_start = process_cpu_ns();
        const auto wall_start = WallClock::now();
        const bool rendered = renderer->render(frame.surface, error);
        const auto wall_end = WallClock::now();
        const auto cpu_end = process_cpu_ns();
        require(rendered, error);
        wall.values[i] = std::chrono::duration<double, std::micro>(wall_end - wall_start).count();
        cpu.values[i] = double(cpu_end - cpu_start) / 1000.0;
    }
    frame.check_guards();
    const uint64_t checksum = frame.checksum();
    if (args.capture_prefix) frame.capture(args.capture_prefix);
    std::printf("renderer_bench_version=1 cubes=%u submitted_triangles=%u meshes=1 instances=1"
                " frames=%u warmups=%u moving_camera=%u width=%u height=%u bands=%d lanes=%d worker_cpu=%d"
                " lighting=%s mapping=Perspective double_sided=1 filter=Nearest textured=%u vertex_colors=%u"
                " lights=%u compiler_id=%s compiler_version=%s consumer_cxx=17 build_config=%s fp_contract=%s process_cpu_clock=%s",
                args.cubes, args.cubes * 12, args.frames, warmups, unsigned(args.moving_camera), width, height,
                BLIT3D_BENCH_BANDS, BLIT3D_BENCH_LANES, BLIT3D_BENCH_WORKER_CPU, args.flat ? "Flat" : "Gouraud",
                unsigned(args.textured), unsigned(args.vertex_colors), args.lights,
                BLIT3D_BENCH_COMPILER_ID, BLIT3D_BENCH_COMPILER_VERSION, BLIT3D_BENCH_BUILD_CONFIG,
                BLIT3D_BENCH_FP_CONTRACT, process_cpu_clock);
    wall.print("render_wall", args.frames);
    cpu.print("render_process_cpu", args.frames);
    std::printf(" checksum=%016llx\n", static_cast<unsigned long long>(checksum));
    return 0;
}
