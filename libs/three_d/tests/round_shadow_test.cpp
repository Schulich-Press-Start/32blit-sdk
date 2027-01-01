// Round shadows: the kernel against a double-precision reference, and Renderer3D and the ground search
// on a floor, a step, a slope and a ledge.
#include "detail/round_shadow.hpp"
#include "round_shadow_3d.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <vector>

namespace {
using Pixels = std::vector<uint16_t>;
using sdk::RoundShadow3DValue;
using sdk::Vec3D;

struct Vec { double x, y, z; };
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(Vec a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec unit(Vec a) { return a * (1 / std::sqrt(dot(a, a))); }
Vec3D narrow(Vec a) { return {float(a.x), float(a.y), float(a.z)}; }

constexpr int width = 160, height = 120;
constexpr float near_plane = 0.1f, depth_scale = 32766 * near_plane;
constexpr double focal = 1.5;

struct Eye {
    Vec from, forward, right, up;
    float matrix[16];
    Eye(Vec position, Vec target) : from(position), forward(unit(target - position)) {
        right = unit(cross(forward, {0.01, 1, 0.02}));
        up = cross(right, forward);
        row(0, right, focal * height / width);
        row(1, up, focal);
        row(2, forward, 1);
        row(3, forward, 1);
    }
    void row(int r, Vec axis, double scale) {
        const double parts[3] = {axis.x, axis.y, axis.z};
        for(int i = 0; i < 3; ++i) matrix[i * 4 + r] = float(parts[i] * scale);
        matrix[12 + r] = float(-dot(axis, from) * scale);
    }
    // Direction through a pixel centre, one unit deep.
    Vec ray(int x, int y) const {
        const double sx = ((x + 0.5) * 2 / width - 1) * width / (focal * height), sy = (1 - (y + 0.5) * 2 / height) / focal;
        return forward + right * sx + up * sy;
    }
};

// Depth of the shadow's whole plane, and how dark each of its pixels should be in 64ths.
struct Reference {
    Pixels depth = Pixels(width * height);
    std::vector<double> weight = std::vector<double>(width * height);
    unsigned covered = 0;
    Reference(const Eye &eye, const RoundShadow3DValue &value) {
        const Vec center{value.position.x, value.position.y, value.position.z}, normal = unit({value.normal.x, value.normal.y, value.normal.z});
        for(int y = 0; y < height; ++y)
            for(int x = 0; x < width; ++x) {
                const Vec ray = eye.ray(x, y);
                const double distance = dot(center - eye.from, normal) / dot(ray, normal);
                if(!(distance >= near_plane)) continue;
                const double stored = depth_scale / distance;
                if(stored < 1) continue;
                const Vec away = eye.from + ray * distance - center;
                const double inside = std::max(0.0, 1 - dot(away, away) / (double(value.radius) * value.radius));
                const size_t at = size_t(y) * width + x;
                depth[at] = uint16_t(stored);
                weight[at] = 64 * double(value.opacity) * inside * inside * (3 - 2 * inside);
                covered += weight[at] > 1;
            }
    }
};

Pixels draw(const Eye &eye, const RoundShadow3DValue &value, const Pixels &depth, int rows, uint16_t ground) {
    Pixels pixels(width * height, ground);
    sdk::shadow_detail::RoundShadow shadow;
    if(!shadow.set(eye.matrix, narrow(eye.from), value, width, height, near_plane, depth_scale)) return pixels;
    for(int top = 0; top < height; top += rows)
        shadow.draw<width>(depth.data() + size_t(top) * width, pixels.data() + size_t(top) * width, top, rows, 0, value.opacity);
    return pixels;
}

void kernel_matches_the_reference_from_every_side() {
    std::mt19937 random(7);
    const auto in = [&](double low, double high) { return std::uniform_real_distribution<double>(low, high)(random); };
    unsigned drawn = 0, clipped = 0;
    for(int round = 0; round < 400; ++round) {
        RoundShadow3DValue value;
        value.position = narrow({in(-2, 2), in(-1, 1), in(-2, 2)});
        value.normal = narrow(Vec{in(-0.8, 0.8), 1, in(-0.8, 0.8)} * in(0.1, 3));
        value.radius = float(in(0.1, 2));
        value.opacity = float(in(0.1, 1));
        // Every fourth camera stands within reach of the shadow, where part of it is behind the lens.
        const double distance = round % 4 ? in(3, 9) : in(0.3, 1.5);
        const Vec center{value.position.x, value.position.y, value.position.z};
        const Eye eye(center + Vec{in(-1, 1), in(0.5, 1.5), in(-1, 1)} * distance, center + Vec{in(-1, 1), in(-0.5, 0.5), in(-1, 1)});
        const Vec normal{value.normal.x, value.normal.y, value.normal.z};
        const bool above = dot(eye.from - center, normal) > 0;
        const Reference expected(eye, value);
        const auto pixels = draw(eye, value, expected.depth, height, 0xffff);
        for(size_t at = 0; at < pixels.size(); ++at) {
            const double weight = above ? expected.weight[at] : 0;
            // Green holds 63 steps and blue 31, rounded down from 64ths.
            CHECK(std::fabs((pixels[at] >> 5 & 63) - 63 * (1 - weight / 64)) <= 1.6);
            CHECK(std::fabs((pixels[at] & 31) - 31 * (1 - weight / 64)) <= 1.3);
        }
        drawn += above && expected.covered > 20;
        clipped += above && round % 4 == 0 && expected.covered > 20;
        // Where bands are cut never shows.
        for(const int rows : {8, 15, 40}) CHECK(draw(eye, value, expected.depth, rows, 0xffff) == pixels);
    }
    CHECK(drawn > 250 && clipped > 40);
}

void only_the_surface_it_lies_on_is_darkened() {
    RoundShadow3DValue value;
    value.opacity = 1;
    const Eye eye({0, 3, -4}, {0, 0, 0});
    const Reference floor(eye, value);
    const auto dark = draw(eye, value, floor.depth, height, 0xffff);
    CHECK(dark[size_t(height / 2) * width + width / 2] < 0x1000);
    Pixels nearer = floor.depth, further = floor.depth;
    for(size_t at = 0; at < nearer.size(); ++at) {
        const int tolerance = (floor.depth[at] >> 8) + 6;
        nearer[at] = uint16_t(nearer[at] + tolerance);
        further[at] = uint16_t(std::max(int(further[at]) - tolerance, 0));
    }
    const Pixels untouched(width * height, 0xffff), sky(width * height, 0);
    CHECK(draw(eye, value, nearer, height, 0xffff) == untouched);
    CHECK(draw(eye, value, further, height, 0xffff) == untouched);
    CHECK(draw(eye, value, sky, height, 0xffff) == untouched);
}

// Flat ground of two heights with a slope between them, as a scene's colliders would answer.
struct Level {
    mutable unsigned asked = 0;
    // x below -1: a platform 1 high. From 1 to 3: a slope up to 1. Beyond 4: nothing at all.
    bool operator()(Vec3D origin, float distance, sdk::RoundShadowGround3D &ground) const {
        ++asked;
        float top = 0;
        ground.normal = {0, 1, 0};
        if(origin.x > 4) return false;
        if(origin.x < -1) top = 1;
        if(origin.x > 1 && origin.x < 3) { top = (origin.x - 1) / 2; ground.normal = {-0.5f, 1, 0}; }
        ground.point = {origin.x, top, origin.z};
        return origin.y >= top && origin.y - top <= distance;
    }
};

void the_ground_below_decides_place_tilt_and_darkness() {
    const Level level;
    sdk::RoundShadowStyle3D style;
    style.max_height = 2;
    RoundShadow3DValue shadow;
    CHECK(sdk::find_round_shadow3d({0, 0, 5}, style, level, shadow));
    CHECK(shadow.position.y == 0 && shadow.position.z == 5 && shadow.opacity == 0.5f && shadow.normal.x == 0);
    CHECK(level.asked == 1);
    // Halfway up, half as dark. Feet that sink in are as dark as feet on the ground.
    CHECK(sdk::find_round_shadow3d({0, 1, 0}, style, level, shadow) && shadow.opacity == 0.25f);
    CHECK(sdk::find_round_shadow3d({0, -0.2f, 0}, style, level, shadow) && shadow.opacity == 0.5f && shadow.position.y == 0);
    // On the platform, then past its edge: the shadow drops to the floor and is paler there.
    CHECK(sdk::find_round_shadow3d({-1.01f, 1, 0}, style, level, shadow) && shadow.position.y == 1 && shadow.opacity == 0.5f);
    CHECK(sdk::find_round_shadow3d({-0.99f, 1, 0}, style, level, shadow) && shadow.position.y == 0 && shadow.opacity == 0.25f);
    CHECK(sdk::find_round_shadow3d({2, 0.5f, 0}, style, level, shadow) && shadow.position.y == 0.5f && shadow.normal.x == -0.5f);
    // Over a hole without a bottom, and too high up: nothing, and the last value is left alone.
    shadow.radius = 77;
    CHECK(!sdk::find_round_shadow3d({5, 0, 0}, style, level, shadow));
    CHECK(!sdk::find_round_shadow3d({0, 2, 0}, style, level, shadow));
    CHECK(shadow.radius == 77);
    style.opacity = 0;
    const unsigned asked = level.asked;
    CHECK(!sdk::find_round_shadow3d({0, 0, 0}, style, level, shadow) && level.asked == asked);
}

struct Stage {
    sdk::Error3D error{};
    std::unique_ptr<sdk::Renderer3D> renderer;
    int columns = sdk::Renderer3D::render_width(), lines = sdk::Renderer3D::render_height();
    Pixels storage = Pixels(size_t(columns) * lines);
    blit::Surface surface{reinterpret_cast<uint8_t *>(storage.data()), blit::PixelFormat::RGB565, blit::Size(columns, lines)};

    Stage() {
        sdk::Config3D config;
        config.max_round_shadows = 4;
        renderer = sdk::Renderer3D::create(config, error);
        CHECK(renderer && renderer->set_depth_capture(true, error));
        sdk::Camera3DValue camera;
        camera.position = {0, 5, -7};
        camera.target = {0, 0, 0};
        CHECK(renderer->set_camera(camera, error));
        CHECK(renderer->set_directional_light({0.2f, -1, 0.3f}, {}, 1, error));
        // The same level as above: platform, floor, slope.
        quad({-4, 1, -3}, {-1, 1, -3}, {-1, 1, 3}, {-4, 1, 3});
        quad({-1, 0, -3}, {-1, 1, -3}, {-1, 1, 3}, {-1, 0, 3});
        quad({-1, 0, -3}, {1, 0, -3}, {1, 0, 3}, {-1, 0, 3});
        quad({1, 0, -3}, {3, 1, -3}, {3, 1, 3}, {1, 0, 3});
    }
    void quad(Vec3D a, Vec3D b, Vec3D c, Vec3D d) {
        sdk::Vertex3D corners[4];
        const Vec3D positions[4] = {a, b, c, d};
        for(int i = 0; i < 4; ++i) corners[i].position = positions[i];
        const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
        const auto mesh = renderer->create_mesh({corners, 4, indices, 6}, error);
        CHECK(mesh && renderer->create_instance(mesh, {}, error));
    }
    Pixels render() {
        CHECK(renderer->render(surface, error));
        return storage;
    }
    void shade(std::vector<RoundShadow3DValue> shadows) { CHECK(renderer->set_round_shadows(shadows.data(), shadows.size(), error)); }
};
RoundShadow3DValue shadow_at(Vec3D feet) {
    sdk::RoundShadowStyle3D style;
    style.radius = 0.9f;
    style.opacity = 0.8f;
    RoundShadow3DValue shadow;
    CHECK(sdk::find_round_shadow3d(feet, style, Level{}, shadow));
    return shadow;
}
unsigned different(const Pixels &a, const Pixels &b) {
    unsigned count = 0;
    for(size_t i = 0; i < a.size(); ++i) count += a[i] != b[i];
    return count;
}

// Printed, so that builds with one and two lanes can be compared.
uint64_t checksum = 14695981039346656037ull;
void remember(const Pixels &pixels) {
    for(const auto pixel : pixels) checksum = (checksum ^ pixel) * 1099511628211ull;
}

void renderer_shades_floor_step_slope_and_ledge() {
    Stage stage;
    const auto bare = stage.render();
    const Pixels depth(stage.renderer->depth_capture(), stage.renderer->depth_capture() + bare.size());
    stage.shade({shadow_at({0, 0, 0})});
    const auto floor = stage.render();
    stage.shade({shadow_at({-2.5f, 1, 0})});
    const auto platform = stage.render();
    stage.shade({shadow_at({2, 0.5f, 0})});
    const auto slope = stage.render();
    stage.shade({shadow_at({-1.1f, 1, 0})});
    const auto ledge = stage.render();
    for(const auto *image : {&floor, &platform, &slope, &ledge}) remember(*image);
    const unsigned whole = different(platform, bare), cut = different(ledge, bare);
    CHECK(different(floor, bare) > 50 && different(slope, bare) > 50 && whole > 50);
    // At the edge more than half the disc is on the platform. The rest would hang in the air.
    CHECK(cut > whole / 3 && cut < whole * 3 / 4);
    // Shadows only ever darken, and never touch the depth a warp reads.
    for(size_t i = 0; i < bare.size(); ++i) CHECK((ledge[i] & 31) <= (bare[i] & 31) && (ledge[i] >> 11) <= (bare[i] >> 11));
    CHECK(std::equal(depth.begin(), depth.end(), stage.renderer->depth_capture()));
    // Shadows apart from each other do not meet, and none is the picture without the feature.
    stage.shade({shadow_at({-2.5f, 1, 0}), shadow_at({2, 0.5f, 0})});
    CHECK(different(stage.render(), bare) == whole + different(slope, bare));
    stage.shade({});
    CHECK(stage.render() == bare);
}

void bad_shadows_change_nothing_and_drawing_never_allocates() {
    Stage stage;
    stage.shade({shadow_at({0, 0, 0})});
    const auto before = stage.render();
    const float nan = std::nanf("");
    RoundShadow3DValue bad[6];
    bad[0].radius = 0;
    bad[1].opacity = 1.5f;
    bad[2].normal = {0, 0, 0};
    bad[3].position.x = nan;
    bad[4].radius = nan;
    bad[5].opacity = -1;
    for(const auto &value : bad) CHECK(!stage.renderer->set_round_shadows(&value, 1, stage.error) && stage.error == sdk::Error3D::InvalidLight);
    const RoundShadow3DValue many[5] = {};
    CHECK(!stage.renderer->set_round_shadows(many, 5, stage.error) && stage.error == sdk::Error3D::CapacityExceeded);
    CHECK(!stage.renderer->set_round_shadows(nullptr, 1, stage.error));
    CHECK(stage.render() == before);
    const auto allocations = test_support::allocations;
    for(int i = 0; i < 20; ++i) {
        const RoundShadow3DValue moving[2] = {shadow_at({i * 0.05f, 0, 0}), shadow_at({-2, 1 + i * 0.1f, 0})};
        CHECK(stage.renderer->set_round_shadows(moving, 2, stage.error) && stage.renderer->render(stage.surface, stage.error));
    }
    CHECK(test_support::allocations == allocations);
}

void reused_bands_follow_a_moving_shadow() {
    std::vector<Pixels> expected;
    const auto play = [](Stage &stage, std::vector<Pixels> &images) {
        for(const float x : {0.0f, 0.0f, 0.0f, 0.3f, 0.3f, 0.3f, -2.5f, -2.5f, -2.5f}) {
            stage.shade({shadow_at({x, 1, 0})});
            images.push_back(stage.render());
        }
        stage.shade({});
        for(int i = 0; i < 3; ++i) images.push_back(stage.render());
    };
    { Stage plain; play(plain, expected); }
    Stage reusing;
    CHECK(reusing.renderer->set_band_reuse(true, reusing.error));
    std::vector<Pixels> images;
    play(reusing, images);
    CHECK(images == expected && reusing.renderer->stats().reused_bands > 0);
}
}

int main() {
    kernel_matches_the_reference_from_every_side();
    only_the_surface_it_lies_on_is_darkened();
    the_ground_below_decides_place_tilt_and_darkness();
    renderer_shades_floor_step_slope_and_ledge();
    bad_shadows_change_nothing_and_drawing_never_allocates();
    reused_bands_follow_a_moving_shadow();
    std::printf("Blit3D round shadows: kernel, ground search, surfaces and band reuse passed; %dx%d checksum %016llx\n",
                int(sdk::Renderer3D::render_width()), int(sdk::Renderer3D::render_height()), static_cast<unsigned long long>(checksum));
    return EXIT_SUCCESS;
}
