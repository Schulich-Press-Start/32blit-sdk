#include "three_d.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "billboard_math.hpp"
#include "environment_3d.hpp"
#include "particle_list_3d.hpp"
#include "detail/spot_light.hpp"
#include "vec3d_math.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <vector>

// A flat (orthographic) camera, mostly against a picture made by casting one ray per pixel through the
// public ray and triangle functions. That reference shares no projection, clipping or depth code with the
// renderer.
namespace {
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)
using sdk::Vec3D;
using Picture = std::vector<uint16_t>;
sdk::Error3D error;

constexpr uint16_t rgb565(unsigned r, unsigned g, unsigned b) { return uint16_t((r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11)); }
constexpr uint16_t background = 0;

struct Frame {
    int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    Picture pixels = Picture(size_t(width) * size_t(height));
    blit::Surface surface{reinterpret_cast<uint8_t*>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(width, height)};
    const Picture& draw(sdk::Renderer3D& renderer) {
        OK(renderer.render(surface, error));
        return pixels;
    }
};
Frame& frame() { static Frame value; return value; }

std::unique_ptr<sdk::Renderer3D> session() {
    sdk::Config3D config;
    config.max_meshes = 48; config.max_textures = 4; config.max_instances = 48; config.max_billboards = 4;
    config.max_round_shadows = 2;
    config.resource_budget_bytes = 16 * 1024 * 1024;
    config.clear_color = {0, 0, 0};
    auto renderer = sdk::Renderer3D::create(config, error);
    CHECK(renderer);
    OK(renderer->set_directional_light({.3f, -.8f, .5f}, {255, 255, 255}, .8f, error));
    return renderer;
}

sdk::Camera3DValue flat_camera(Vec3D position, Vec3D toward, float height, float near_plane, float far_plane) {
    sdk::Camera3DValue camera;
    camera.position = position;
    camera.target = {position.x + toward.x, position.y + toward.y, position.z + toward.z};
    if(std::fabs(toward.y) > .99f) camera.up = {0, 0, -1};
    camera.near_plane = near_plane; camera.far_plane = far_plane;
    camera.projection = sdk::Projection3D::Flat; camera.view_height = height;
    return camera;
}

struct Model {
    std::vector<sdk::Vertex3D> vertices;
    std::vector<uint32_t> indices;
    void quad(Vec3D a, Vec3D b, Vec3D c, Vec3D d) {
        const auto first = uint32_t(vertices.size());
        Vec3D normal = sdk::vec3d_cross(sdk::vec3d_subtract(b, a), sdk::vec3d_subtract(c, a));
        CHECK(sdk::vec3d_normalize(normal));
        vertices.insert(vertices.end(), {{a, normal, 0, 0}, {b, normal, 1, 0}, {c, normal, 1, 1}, {d, normal, 0, 1}});
        for(const uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) indices.push_back(first + i);
    }
    sdk::Mesh3DView view() const { return {vertices.data(), vertices.size(), indices.data(), indices.size()}; }
};
Model box(Vec3D h) {
    Model m;
    m.quad({-h.x, -h.y, h.z}, {h.x, -h.y, h.z}, {h.x, h.y, h.z}, {-h.x, h.y, h.z});
    m.quad({h.x, -h.y, -h.z}, {-h.x, -h.y, -h.z}, {-h.x, h.y, -h.z}, {h.x, h.y, -h.z});
    m.quad({h.x, -h.y, h.z}, {h.x, -h.y, -h.z}, {h.x, h.y, -h.z}, {h.x, h.y, h.z});
    m.quad({-h.x, -h.y, -h.z}, {-h.x, -h.y, h.z}, {-h.x, h.y, h.z}, {-h.x, h.y, -h.z});
    m.quad({-h.x, h.y, h.z}, {h.x, h.y, h.z}, {h.x, h.y, -h.z}, {-h.x, h.y, -h.z});
    m.quad({-h.x, -h.y, -h.z}, {h.x, -h.y, -h.z}, {h.x, -h.y, h.z}, {-h.x, -h.y, h.z});
    return m;
}

constexpr int texture_side = 8;
std::array<uint16_t, texture_side * texture_side> texels() {
    std::array<uint16_t, texture_side * texture_side> result{};
    for(unsigned i = 0; i < result.size(); ++i) result[i] = rgb565(64 + i % 8 * 24, 64 + i / 8 * 24, i & 1 ? 200 : 80);
    return result;
}

struct Object {
    Model model;
    sdk::Transform3DValue pose{};
    sdk::Color3D color{};
    bool textured = false, double_sided = false;
    std::vector<Vec3D> world;
    // Around the middle of the pose.
    float radius = 0;
};
struct World {
    std::unique_ptr<sdk::Renderer3D> renderer = session();
    std::vector<Object> objects;
    std::vector<sdk::Instance3D> instances;
    sdk::Texture3D texture;
    std::array<uint16_t, texture_side * texture_side> image = texels();

    World() { texture = renderer->create_texture({image.data(), texture_side, texture_side}, error); CHECK(texture); }
    void add(Object object, sdk::LightingMode3D lighting = sdk::LightingMode3D::Unlit) {
        sdk::Affine3D affine = sdk::affine3d(object.pose);
        for(const auto& v : object.model.vertices) {
            object.world.push_back(sdk::affine3d_point(affine, v.position));
            const Vec3D arm = sdk::vec3d_subtract(object.world.back(), object.pose.position);
            object.radius = std::max(object.radius, float(std::sqrt(sdk::vec3d_dot(arm, arm))) * 1.001f);
        }
        const auto mesh = renderer->create_mesh(object.model.view(), error);
        CHECK(mesh);
        const auto instance = renderer->create_instance(mesh, object.textured ? texture : sdk::Texture3D{}, error);
        CHECK(instance);
        OK(renderer->set_transform(instance, object.pose, error));
        OK(renderer->set_material(instance, object.textured ? texture : sdk::Texture3D{}, object.color, error));
        sdk::MeshRenderOptions3D options;
        options.lighting = lighting;
        options.double_sided = object.double_sided;
        OK(renderer->set_render_options(instance, options, error));
        instances.push_back(instance);
        objects.push_back(std::move(object));
    }

    // The colours a ray may see: that of the nearest surface, and of any within rounding of it.
    void look(const sdk::Camera3DValue& camera, float x, float y, std::vector<uint16_t>& seen) const {
        struct Hit { float distance; uint16_t color; };
        static std::vector<Hit> hits;
        hits.clear();
        Vec3D origin, direction;
        CHECK(sdk::camera_ray3d(camera, x, y, frame().width, frame().height, origin, direction));
        for(const auto& object : objects) {
            const Vec3D off = sdk::vec3d_cross(sdk::vec3d_subtract(object.pose.position, origin), direction);
            if(sdk::vec3d_dot(off, off) > double(object.radius) * double(object.radius)) continue;
            for(size_t i = 0; i < object.model.indices.size(); i += 3) {
                const uint32_t ia = object.model.indices[i], ib = object.model.indices[i + 1], ic = object.model.indices[i + 2];
                const Vec3D a = object.world[ia], b = object.world[ib], c = object.world[ic];
                const Vec3D normal = sdk::vec3d_cross(sdk::vec3d_subtract(b, a), sdk::vec3d_subtract(c, a));
                if(!object.double_sided && sdk::vec3d_dot(normal, direction) >= 0) continue;
                float distance, u, v;
                if(!sdk::ray_triangle3d(origin, direction, a, b, c, distance, u, v) || distance < camera.near_plane || distance > camera.far_plane) continue;
                uint16_t color = rgb565(object.color.r, object.color.g, object.color.b);
                if(object.textured) {
                    const auto& va = object.model.vertices[ia]; const auto& vb = object.model.vertices[ib]; const auto& vc = object.model.vertices[ic];
                    const float tu = va.u + (vb.u - va.u) * u + (vc.u - va.u) * v, tv = va.v + (vb.v - va.v) * u + (vc.v - va.v) * v;
                    const int column = std::clamp(int(tu * texture_side), 0, texture_side - 1), row = std::clamp(int(tv * texture_side), 0, texture_side - 1);
                    color = image[size_t(row * texture_side + column)];
                }
                hits.push_back({distance, color});
            }
        }
        float nearest = camera.far_plane;
        for(const auto& hit : hits) nearest = std::min(nearest, hit.distance);
        // Three depth steps.
        const float slack = (camera.far_plane - camera.near_plane) * (3.0f / 32763);
        bool any = false;
        for(const auto& hit : hits) if(hit.distance <= nearest + slack) { seen.push_back(hit.color); any = true; }
        if(!any || nearest > camera.far_plane - slack) seen.push_back(background);
    }

    // A pixel must show what a ray close to its middle sees. One in five is enough to hit every face, and they
    // shift from row to row. Returns how many pixels show something.
    size_t compare(const sdk::Camera3DValue& camera, const char* name) {
        OK(renderer->set_camera(camera, error));
        const Picture& picture = frame().draw(*renderer);
        size_t drawn = 0, wrong = 0;
        std::vector<uint16_t> seen;
        for(int y = 0; y < frame().height; ++y)
            for(int x = 0; x < frame().width; ++x) {
                const uint16_t pixel = picture[size_t(y) * size_t(frame().width) + size_t(x)];
                drawn += pixel != background;
                if((x + 2 * y) % 5) continue;
                constexpr float off = .08f;
                constexpr float places[9][2] = {{0, 0}, {off, off}, {-off, off}, {off, -off}, {-off, -off}, {off, 0}, {-off, 0}, {0, off}, {0, -off}};
                bool found = false;
                for(const auto& place : places) {
                    seen.clear();
                    look(camera, float(x) + .5f + place[0], float(y) + .5f + place[1], seen);
                    if((found = std::find(seen.begin(), seen.end(), pixel) != seen.end())) break;
                }
                if(!found && ++wrong <= 5) std::fprintf(stderr, "%s: pixel %d,%d is %04x, a ray sees %04x\n", name, x, y, pixel, seen.empty() ? 0 : seen[0]);
            }
        if(wrong) std::fprintf(stderr, "%s: %zu wrong pixels\n", name, wrong);
        CHECK(wrong == 0);
        return drawn;
    }
};

struct Look { const char* name; Vec3D toward; };
constexpr float root = .70710678f;
constexpr Look looks[] = {{"side", {0, 0, -1}}, {"top", {0, -1, 0}}, {"isometric", {-root * .8660254f, -.5f, -root * .8660254f}}, {"odd", {.35f, -.62f, .7f}}};
Vec3D back(Vec3D toward, float distance) {
    CHECK(sdk::vec3d_normalize(toward));
    return {-toward.x * distance, -toward.y * distance, -toward.z * distance};
}

World random_world(unsigned seed, bool floor) {
    World world;
    std::mt19937 random(seed);
    const auto value = [&](float low, float high) { return low + (high - low) * float(random() & 0xffff) / 65535.0f; };
    if(floor) {
        // Two triangles that reach through both planes of every camera below.
        Object ground;
        ground.model.quad({-300, 0, 300}, {300, 0, 300}, {300, 0, -300}, {-300, 0, -300});
        ground.pose.position.y = -2.03f;
        ground.color = {96, 64, 32};
        ground.double_sided = true;
        world.add(std::move(ground));
    }
    for(int i = 0; i < 26; ++i) {
        Object object;
        object.model = box({value(.2f, 1.6f), value(.2f, 1.6f), value(.2f, 1.6f)});
        object.pose.position = {value(-6, 6), value(-3, 3), value(-7, 7)};
        object.pose.rotation_x = value(-1, 1); object.pose.rotation_y = value(-1, 1);
        object.pose.rotation_z = value(-1, 1); object.pose.rotation_w = value(.2f, 1);
        object.color = {uint8_t(8 * (4 + i)), uint8_t(4 * (60 - 2 * i)), uint8_t(i % 3 * 80 + 64)};
        object.double_sided = i % 2;
        object.textured = i % 4 == 0;
        if(object.textured) object.color = {255, 255, 255};
        world.add(std::move(object));
    }
    return world;
}

void matches_rays() {
    for(const bool floor : {false, true}) {
        auto world = random_world(floor ? 7u : 3u, floor);
        for(const auto& look : looks) {
            const size_t drawn = world.compare(flat_camera(back(look.toward, 30), look.toward, 9, .1f, 60), look.name);
            CHECK(drawn > world.instances.size() * 50);
            // Both planes cut through the boxes; some lie nearer, some farther.
            world.compare(flat_camera(back(look.toward, 30), look.toward, 9, 28.7f, 31.3f), look.name);
            // Large on the screen, where single triangles are tested against the depth map.
            world.compare(flat_camera(back(look.toward, 12), look.toward, 2.5f, .1f, 24), look.name);
        }
    }
    std::puts("rays ok");
}

// Distance changes neither size nor position, and an early or late object never hides the wrong one.
void keeps_its_size() {
    World world;
    Object object;
    object.model = box({1, 1, 1});
    object.color = {255, 255, 255};
    world.add(object);
    Picture first;
    for(const float z : {0.0f, -11.5f, -70.0f}) {
        auto pose = object.pose;
        pose.position.z = z;
        OK(world.renderer->set_transform(world.instances[0], pose, error));
        OK(world.renderer->set_camera(flat_camera({.3f, .2f, 10}, {0, 0, -1}, 6, .1f, 100), error));
        const auto& picture = frame().draw(*world.renderer);
        if(first.empty()) first = picture;
        CHECK(picture == first);
    }
    const float scale = float(frame().height) / 6;
    const double expected = 4.0 * double(scale) * double(scale), covered = double(std::count(first.begin(), first.end(), 0xffff));
    CHECK(std::fabs(covered - expected) < 5 * double(scale));
    std::puts("size ok");
}

// Lit surfaces that are cut at both planes show the same light as whole ones.
void cuts_lit_surfaces() {
    for(const auto lighting : {sdk::LightingMode3D::Unlit, sdk::LightingMode3D::Flat, sdk::LightingMode3D::Gouraud})
        for(const bool textured : {false, true}) {
            World world;
            Object ground;
            ground.model.quad({-90, 0, 90}, {90, 0, 90}, {90, 0, -90}, {-90, 0, -90});
            ground.color = {200, 200, 200};
            ground.double_sided = true;
            ground.textured = textured;
            world.add(ground, lighting);
            const Vec3D toward = looks[2].toward;
            OK(world.renderer->set_camera(flat_camera(back(toward, 30), toward, 20, .1f, 400), error));
            const Picture whole = frame().draw(*world.renderer);
            CHECK(std::count(whole.begin(), whole.end(), background) == 0);
            OK(world.renderer->set_camera(flat_camera(back(toward, 30), toward, 20, 26, 34), error));
            const Picture& cut = frame().draw(*world.renderer);
            size_t kept = 0, different = 0;
            for(size_t i = 0; i < cut.size(); ++i) if(cut[i] != background) { ++kept; different += cut[i] != whole[i]; }
            // On a floor seen 30 degrees from level, a metre of depth is tan 30 metres of height in the picture.
            const double share = 8 * std::tan(3.14159265 / 6) / 20;
            CHECK(std::fabs(double(kept) / double(cut.size()) - share) < .02);
            CHECK(different <= kept / 100);
        }
    std::puts("cuts ok");
}

// A camera that moves by whole pixels moves the picture and changes nothing in it.
void scrolls_by_whole_pixels() {
    auto world = random_world(11, true);
    const float step = 7.5f / float(frame().height);
    for(const auto& look : looks) {
        auto camera = flat_camera(back(look.toward, 30), look.toward, 7.5f, .1f, 60);
        Vec3D forward, right, up;
        CHECK(sdk::camera_basis3d(camera, forward, right, up));
        OK(world.renderer->set_camera(camera, error));
        const Picture before = frame().draw(*world.renderer);
        constexpr int across = 5, down = 3;
        const float r = step * across, u = -step * down;
        const Vec3D move{right.x * r + up.x * u, right.y * r + up.y * u, right.z * r + up.z * u};
        camera.position = {camera.position.x + move.x, camera.position.y + move.y, camera.position.z + move.z};
        camera.target = {camera.target.x + move.x, camera.target.y + move.y, camera.target.z + move.z};
        OK(world.renderer->set_camera(camera, error));
        const Picture& after = frame().draw(*world.renderer);
        size_t different = 0;
        for(int y = 0; y + down < frame().height; ++y)
            for(int x = 0; x + across < frame().width; ++x)
                different += after[size_t(y * frame().width + x)] != before[size_t((y + down) * frame().width + x + across)];
        // Rounding may still decide a pixel whose middle lies on an edge, or where two surfaces cross.
        const size_t allowed = after.size() / 2000;
        if(different > allowed) std::fprintf(stderr, "scrolling %s: %zu pixels differ\n", look.name, different);
        CHECK(different <= allowed);
    }
    std::puts("scrolling ok");
}

// A mesh with more corners than one vertex window holds is drawn chunk by chunk.
void draws_huge_meshes() {
    World world;
    Object object;
    constexpr int side = 104;
    std::mt19937 random(5);
    for(int y = 0; y < side; ++y)
        for(int x = 0; x < side; ++x) {
            const float a = float(x) / side * 12 - 6, b = float(y) / side * 9 - 4.5f, s = .05f, z = float(random() % 64) * .05f;
            object.model.quad({a, b, z}, {a + s, b, z}, {a + s, b + s, z}, {a, b + s, z});
        }
    // Every vertex again in far apart triangles, so that chunks repeat them.
    const auto count = uint32_t(object.model.vertices.size());
    for(uint32_t i = 0; i + 4 <= count && object.model.indices.size() + 3 <= 196605; i += 4)
        for(const uint32_t shift : {0u, 1u}) {
            const uint32_t at = uint32_t((uint64_t(i) * 7919 + shift * 20011) % (count / 4)) * 4;
            object.model.indices.insert(object.model.indices.end(), {at, at + 1, at + 2});
        }
    object.color = {255, 128, 64};
    world.add(std::move(object));
    OK(world.renderer->set_camera(flat_camera({0, 0, 20}, {0, 0, -1}, 9, .1f, 40), error));
    const Picture& picture = frame().draw(*world.renderer);
    const auto covered = size_t(std::count_if(picture.begin(), picture.end(), [](uint16_t p) { return p != background; }));
    const double expected = double(side * side) * .0025 / 108 * double(picture.size());
    CHECK(std::fabs(double(covered) - expected) < expected * .35);
    std::puts("huge meshes ok");
}

// Metal goes through the same caches and the same cuts.
void draws_metal() {
    World world;
    const auto reflection = world.renderer->create_reflection(sdk::ReflectionLook3D::Chrome, error);
    CHECK(reflection);
    Object ground;
    ground.model.quad({-90, 0, 90}, {90, 0, 90}, {90, 0, -90}, {-90, 0, -90});
    ground.double_sided = true;
    world.add(ground);
    sdk::MeshRenderOptions3D options;
    options.reflection.picture = reflection;
    OK(world.renderer->set_render_options(world.instances[0], options, error));
    const Vec3D toward = looks[2].toward;
    OK(world.renderer->set_camera(flat_camera(back(toward, 30), toward, 20, .1f, 400), error));
    const Picture whole = frame().draw(*world.renderer);
    // All rays are parallel, so a flat mirror shows one direction.
    CHECK(std::count(whole.begin(), whole.end(), whole[0]) > std::ptrdiff_t(whole.size() * 9 / 10));
    OK(world.renderer->set_camera(flat_camera(back(toward, 30), toward, 20, 26, 34), error));
    const Picture& cut = frame().draw(*world.renderer);
    const size_t middle = size_t(frame().height / 2 * frame().width + frame().width / 2);
    CHECK(cut[middle] != background && cut[size_t(frame().width / 2)] == background && cut[cut.size() - size_t(frame().width / 2)] == background);
    std::puts("metal ok");
}

void draws_billboards() {
    World world;
    Object wall;
    wall.model = box({20, 20, .1f});
    wall.color = {32, 64, 32};
    world.add(wall);
    std::array<uint16_t, 4> white; white.fill(0xffff);
    const auto texture = world.renderer->create_texture({white.data(), 2, 2}, error);
    CHECK(texture);
    const auto billboard = world.renderer->create_billboard(texture, error);
    CHECK(billboard);
    sdk::Billboard3DValue value;
    value.mode = sdk::BillboardMode3D::Camera;
    value.width = value.height = 2;
    value.pivot_y = .5f;
    const auto count = [&](float z, const sdk::Camera3DValue& camera) {
        sdk::Transform3DValue pose;
        pose.position.z = z;
        OK(world.renderer->set_billboard(billboard, sdk::affine3d(pose), value, error));
        OK(world.renderer->set_camera(camera, error));
        const auto& picture = frame().draw(*world.renderer);
        return std::count(picture.begin(), picture.end(), uint16_t(0xffff));
    };
    const auto camera = flat_camera({.03f, .02f, 20}, {0, 0, -1}, 8, .1f, 40);
    for(const auto blend : {sdk::BillboardBlend3D::Cutout, sdk::BillboardBlend3D::Alpha}) {
        value.blend = blend;
        const auto near_count = count(15, camera);
        const float scale = float(frame().height) / 8;
        CHECK(std::fabs(double(near_count) - 4 * double(scale) * double(scale)) < 5 * double(scale));
        CHECK(count(.2f, camera) == near_count);
        // Behind the wall, before the near plane and beyond the far one.
        CHECK(count(-.2f, camera) == 0);
        CHECK(count(20.05f, camera) == 0);
        CHECK(count(-21, camera) == 0);
    }
    std::puts("billboards ok");
}

// The effects below need the same floor: unlit, so that its pixels are known, with the camera's range on both sides.
World floor_world(sdk::Color3D color) {
    World world;
    Object ground;
    ground.model.quad({-40, 0, 40}, {40, 0, 40}, {40, 0, -40}, {-40, 0, -40});
    ground.color = color;
    ground.double_sided = true;
    world.add(std::move(ground));
    return world;
}
// Where the middle of a pixel sees the floor at y = 0.
Vec3D floor_at(const sdk::Camera3DValue& camera, int x, int y, float& distance) {
    Vec3D origin, direction;
    CHECK(sdk::camera_ray3d(camera, float(x) + .5f, float(y) + .5f, frame().width, frame().height, origin, direction));
    distance = -origin.y / direction.y;
    return {origin.x + direction.x * distance, 0, origin.z + direction.z * distance};
}
// A count of pixels in a picture of 320x240, for the size this build draws.
size_t at_320(size_t count) { return count * size_t(frame().width) * size_t(frame().height) / (320 * 240); }
uint16_t pixel_at(const Picture& picture, int x, int y) { return picture[size_t(y) * size_t(frame().width) + size_t(x)]; }
int green(uint16_t pixel) { return pixel >> 5 & 63; }

void casts_ground_shadows() {
    auto world = floor_world({255, 255, 255});
    Object crate;
    crate.model = box({.7f, 1, .5f});
    crate.pose.position = {.4f, 1.3f, -.6f};
    crate.color = {248, 0, 0};
    world.add(std::move(crate));
    OK(world.renderer->set_cast_shadows(world.instances[1], true, error));
    const Vec3D light{.4f, -1, .3f};
    OK(world.renderer->set_directional_light(light, {255, 255, 255}, 1, error));
    sdk::DirectionalShadow3DValue shadows;
    shadows.enabled = true; shadows.opacity = .5f;
    OK(world.renderer->set_directional_shadows(shadows, error));
    for(const auto& look : looks) {
        if(look.toward.y == 0) continue;
        const auto camera = flat_camera(back(look.toward, 30), look.toward, 8, .1f, 60);
        OK(world.renderer->set_camera(camera, error));
        const Picture& picture = frame().draw(*world.renderer);
        size_t dark = 0, wrong = 0;
        for(int y = 0; y < frame().height; ++y)
            for(int x = 0; x < frame().width; ++x) {
                const uint16_t pixel = pixel_at(picture, x, y);
                // The crate itself never gets darker.
                if(!green(pixel)) { CHECK(pixel == rgb565(248, 0, 0)); continue; }
                const bool shaded = green(pixel) < 40;
                CHECK(shaded ? green(pixel) >= 30 && green(pixel) <= 32 : pixel == 0xffff);
                dark += shaded;
                bool found = false;
                for(const float off : {0.0f, .06f, -.06f})
                    for(const float down : {0.0f, .06f, -.06f}) {
                        Vec3D origin, direction;
                        CHECK(sdk::camera_ray3d(camera, float(x) + .5f + off, float(y) + .5f + down, frame().width, frame().height, origin, direction));
                        const float distance = -origin.y / direction.y;
                        const Vec3D place{origin.x + direction.x * distance, 0, origin.z + direction.z * distance};
                        bool covered = false;
                        const auto& crate_corners = world.objects[1].world;
                        const auto& indices = world.objects[1].model.indices;
                        for(size_t i = 0; i < indices.size() && !covered; i += 3) {
                            float t, u, v;
                            covered = sdk::ray_triangle3d(place, {-light.x, -light.y, -light.z}, crate_corners[indices[i]], crate_corners[indices[i + 1]], crate_corners[indices[i + 2]], t, u, v);
                        }
                        found |= covered == shaded;
                    }
                wrong += !found;
            }
        if(wrong) std::fprintf(stderr, "ground shadow %s: %zu wrong pixels\n", look.name, wrong);
        CHECK(dark > at_320(300) && wrong == 0);
    }
    std::puts("ground shadows ok");
}

void lays_round_shadows() {
    auto world = floor_world({255, 255, 255});
    Object post;
    post.model = box({.1f, .5f, .1f});
    post.pose.position = {0, .5f, 0};
    post.color = {248, 0, 0};
    world.add(std::move(post));
    sdk::RoundShadow3DValue shadow;
    shadow.radius = 1.2f; shadow.opacity = .8f;
    OK(world.renderer->set_round_shadows(&shadow, 1, error));
    for(const auto& look : looks) {
        if(look.toward.y == 0) continue;
        const auto camera = flat_camera(back(look.toward, 30), look.toward, 4, .1f, 60);
        OK(world.renderer->set_camera(camera, error));
        const Picture& picture = frame().draw(*world.renderer);
        size_t dark = 0;
        for(int y = 0; y < frame().height; ++y)
            for(int x = 0; x < frame().width; ++x) {
                const uint16_t pixel = pixel_at(picture, x, y);
                // What stands in the shadow keeps its colour. Only the pixel that touches the floor is as deep as it.
                if(!green(pixel)) {
                    CHECK(pixel == rgb565(248, 0, 0) || (y + 1 < frame().height && green(pixel_at(picture, x, y + 1))));
                    continue;
                }
                float distance;
                const Vec3D place = floor_at(camera, x, y, distance);
                const float inside = std::max(1 - (place.x * place.x + place.z * place.z) / (1.2f * 1.2f), 0.0f);
                const float expected = 63 * (1 - .8f * inside * inside * (3 - 2 * inside));
                CHECK(std::fabs(float(green(pixel)) - expected) < 2.5f);
                dark += expected < 50;
            }
        CHECK(dark > at_320(1000));
    }
    // From below the floor hides it.
    OK(world.renderer->set_camera(flat_camera({0, -30, 0}, {0, 1, 0}, 4, .1f, 60), error));
    const Picture& below = frame().draw(*world.renderer);
    // The foot of the post lies in the floor and may show through.
    for(const auto pixel : below) CHECK(pixel == 0xffff || pixel == rgb565(248, 0, 0));
    std::puts("round shadows ok");
}

void shines_spot_lights() {
    auto world = floor_world({96, 96, 96});
    OK(world.renderer->set_ambient(.65f, error));
    OK(world.renderer->set_directional_light({0, -1, 0}, {255, 255, 255}, .5f, error));
    sdk::SpotLight3DValue light;
    light.position = {-1, 3, .5f}; light.direction = {.3f, -1, -.2f};
    light.range = 7; light.angle = 50; light.intensity = 1;
    OK(world.renderer->set_spot_light(0, light, error));
    for(const auto& look : looks) {
        if(look.toward.y == 0) continue;
        for(const float far_plane : {60.0f, 400.0f}) {
            const auto camera = flat_camera(back(look.toward, 30), look.toward, 9, .1f, far_plane);
            OK(world.renderer->set_camera(camera, error));
            const Picture& picture = frame().draw(*world.renderer);
            size_t bright = 0;
            float worst = 0;
            for(int y = 0; y < frame().height; ++y)
                for(int x = 0; x < frame().width; ++x) {
                    float distance;
                    const Vec3D place = floor_at(camera, x, y, distance);
                    const float level = sdk::spot_detail::brightness_at(light, place);
                    const float expected = 24 * (1 + level * sdk::spot_detail::gain_for(.65f, .5f));
                    worst = std::max(worst, std::fabs(float(green(pixel_at(picture, x, y))) - expected));
                    bright += level > .2f;
                }
            if(worst > 2.5f) std::fprintf(stderr, "spot light %s, far %g: %g off\n", look.name, double(far_plane), double(worst));
            CHECK(bright > at_320(1000) && worst <= 2.5f);
        }
    }
    std::puts("spot lights ok");
}

void surrounds_with_sky_and_fog() {
    auto world = floor_world({0, 0, 0});
    OK(world.renderer->prepare_environment(error));
    sdk::Environment3DValue around;
    around.fog.enabled = true;
    around.fog.start = 25; around.fog.end = 35; around.fog.color = {255, 255, 255};
    OK(world.renderer->set_environment(around, error));
    const Vec3D toward = looks[2].toward;
    const auto camera = flat_camera(back(toward, 30), toward, 12, .1f, 60);
    const auto check_fog = [&](float start, float end) {
        OK(world.renderer->set_camera(camera, error));
        const Picture& picture = frame().draw(*world.renderer);
        for(int y = 0; y < frame().height; y += 3)
            for(int x = 0; x < frame().width; x += 3) {
                float distance;
                floor_at(camera, x, y, distance);
                const float t = std::clamp((distance - start) / (end - start), 0.0f, 1.0f);
                CHECK(std::fabs(float(green(pixel_at(picture, x, y))) - 63 * t * t) < 2);
            }
    };
    check_fog(25, 35);
    // Fog that would be complete far beyond the far plane.
    around.fog.start = 20; around.fog.end = 500;
    OK(world.renderer->set_environment(around, error));
    check_fog(20, 500);

    // Behind everything lies the sky that a lens in the same place would show.
    around = {};
    around.sky.enabled = true;
    around.sky.clouds = .6f;
    around.sky.stars = .5f;
    around.sky.sun = {.1f, .2f, -1};
    around.water_count = 1;
    around.water[0].size_x = around.water[0].size_z = 40;
    around.water[0].position = {0, -3, 0};
    OK(world.renderer->set_environment(around, error));
    OK(world.renderer->destroy(world.instances[0], error));
    auto level = flat_camera({0, 2, 10}, {0, .1f, -1}, 6, .1f, 60);
    OK(world.renderer->set_camera(level, error));
    const Picture flat_sky = frame().draw(*world.renderer);
    const float sun = world.renderer->sun_visibility();
    level.position = {50, 7, 3}; level.target = {50, 7.1f, 2};
    OK(world.renderer->set_camera(level, error));
    CHECK(frame().draw(*world.renderer) == flat_sky);
    around.water_count = 0;
    OK(world.renderer->set_environment(around, error));
    level.projection = sdk::Projection3D::Perspective;
    OK(world.renderer->set_camera(level, error));
    CHECK(frame().draw(*world.renderer) == flat_sky && sun == 1 && world.renderer->sun_visibility() == 1);

    // Rain falls in front of what is nearest.
    around = {};
    around.weather.enabled = true;
    around.weather.amount = 1;
    Object wall;
    wall.model = box({20, 20, .1f});
    wall.pose.position = {0, 0, 9};
    wall.color = {40, 40, 40};
    world.add(std::move(wall));
    OK(world.renderer->set_camera(flat_camera({0, 2, 10}, {0, 0, -1}, 6, .1f, 60), error));
    const Picture dry = frame().draw(*world.renderer);
    OK(world.renderer->set_environment(around, error));
    const Picture& wet = frame().draw(*world.renderer);
    size_t drops = 0;
    for(size_t i = 0; i < wet.size(); ++i) drops += wet[i] != dry[i];
    CHECK(drops > at_320(200));
    std::puts("sky and fog ok");
}

// Pictures, meshes and dots of an effect in front of, inside and behind a solid box.
void draws_effects() {
    sdk::ParticleLimits3D limits;
    limits.particles = 8; limits.images = 4; limits.meshes = 2; limits.mesh_triangles = 8;
    // Four quarters of full colour: red, green / blue, white.
    std::vector<uint16_t> texels(16 * 16);
    for(int y = 0; y < 16; ++y)
        for(int x = 0; x < 16; ++x) texels[size_t(y * 16 + x)] = y < 8 ? (x < 8 ? 0x001f : 0x07e0) : (x < 8 ? 0xf800 : 0xffff);
    const sdk::Texture3DView picture{texels.data(), 16, 16, nullptr};
    for(const auto& look : looks) {
        auto world = World();
        Object crate;
        crate.model = box({.5f, .5f, .5f});
        crate.color = {80, 80, 80};
        crate.double_sided = true;
        world.add(std::move(crate));
        OK(world.renderer->prepare_particles(limits, error));
        const auto camera = flat_camera(back(look.toward, 30), look.toward, 6, .1f, 60);
        OK(world.renderer->set_camera(camera, error));
        const Picture bare = frame().draw(*world.renderer);

        // A picture two metres wide through the middle of the box, once as a picture and once as a mesh.
        const Vec3D right{.8f, 0, .6f}, up{-.36f, .8f, .48f}, axis = sdk::vec3d_cross(right, up);
        sdk::ParticleImage3DValue image;
        image.picture = picture; image.half_width = image.half_height = 1;
        image.facing = sdk::ParticleFacing3D::Flat; image.axis = axis; image.right = right;
        sdk::Vertex3D corners[4];
        for(int i = 0; i < 4; ++i) {
            const float s = i == 1 || i == 2 ? 1.f : -1.f, t = i > 1 ? 1.f : -1.f;
            corners[i].position = {right.x * s + up.x * t, right.y * s + up.y * t, right.z * s + up.z * t};
            corners[i].u = s > 0 ? 1.f : 0.f; corners[i].v = t > 0 ? 0.f : 1.f;
        }
        const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
        sdk::ParticleMesh3DValue mesh;
        mesh.vertices = corners; mesh.vertex_count = 4; mesh.indices = indices; mesh.index_count = 6; mesh.picture = picture;
        for(const bool as_mesh : {false, true}) {
            sdk::ParticleList3D list;
            if(as_mesh) { list.meshes = &mesh; list.mesh_count = 1; }
            else { list.images = &image; list.image_count = 1; }
            OK(world.renderer->set_particles(list, error));
            const Picture& seen = frame().draw(*world.renderer);
            size_t shown = 0, hidden = 0;
            for(int y = 0; y < frame().height; ++y)
                for(int x = 0; x < frame().width; ++x) {
                    Vec3D origin, direction;
                    CHECK(sdk::camera_ray3d(camera, float(x) + .5f, float(y) + .5f, frame().width, frame().height, origin, direction));
                    const float facing = float(sdk::vec3d_dot(direction, axis));
                    if(std::fabs(facing) < .05f) continue;
                    const float distance = -float(sdk::vec3d_dot(origin, axis)) / facing;
                    const Vec3D at{origin.x + direction.x * distance, origin.y + direction.y * distance, origin.z + direction.z * distance};
                    const float s = float(sdk::vec3d_dot(at, right)), t = float(sdk::vec3d_dot(at, up));
                    // What is within two pixels of an edge may fall on either side.
                    const float edge = 2.4f * camera.view_height / float(frame().height);
                    const float inside = std::max({std::fabs(at.x), std::fabs(at.y), std::fabs(at.z)}) - .5f;
                    if(std::fabs(std::fabs(s) - 1) < edge || std::fabs(std::fabs(t) - 1) < edge || std::fabs(s) < edge || std::fabs(t) < edge ||
                       std::fabs(inside) < edge) continue;
                    const uint16_t pixel = pixel_at(seen, x, y), behind = pixel_at(bare, x, y);
                    bool covered = false;
                    const auto& solid = world.objects[0];
                    for(size_t i = 0; i < solid.model.indices.size() && !covered; i += 3) {
                        float near_hit, u, v;
                        covered = sdk::ray_triangle3d(origin, direction, solid.world[solid.model.indices[i]], solid.world[solid.model.indices[i + 1]],
                                                      solid.world[solid.model.indices[i + 2]], near_hit, u, v) && near_hit < distance - edge * .5f;
                    }
                    if(std::fabs(s) > 1 || std::fabs(t) > 1 || covered) {
                        CHECK(pixel == behind);
                        hidden += covered && std::fabs(s) < 1 && std::fabs(t) < 1;
                    } else {
                        CHECK(pixel == texels[size_t((t > 0 ? 0 : 8) * 16 + (s < 0 ? 0 : 8))]);
                        ++shown;
                    }
                }
            CHECK(shown > at_320(200) && hidden > at_320(50));
        }

        // Clouds have one size at any depth, and the box hides what is behind it.
        const Vec3D aside = sdk::vec3d_cross(look.toward, look.toward.y < -.9f ? Vec3D{0, 0, -1} : Vec3D{0, 1, 0});
        Vec3D forward, screen_right, screen_up;
        CHECK(sdk::camera_basis3d(camera, forward, screen_right, screen_up));
        const float metre = float(frame().height) / camera.view_height, away = 2.f / std::sqrt(float(sdk::vec3d_dot(aside, aside)));
        // Draws it at a depth, moved by parts of a pixel.
        const auto cloud_at = [&](float depth, float side, float x, float y) -> const Picture& {
            sdk::Particle3DValue cloud;
            const auto place = [&](float toward, float a, float r, float u) { return toward * depth + a * side + (r * x + u * y) / metre; };
            cloud.position = {place(look.toward.x, aside.x, screen_right.x, screen_up.x), place(look.toward.y, aside.y, screen_right.y, screen_up.y),
                              place(look.toward.z, aside.z, screen_right.z, screen_up.z)};
            cloud.radius = .4f; cloud.opacity = 255; cloud.color = {255, 255, 255};
            OK(world.renderer->set_particles(&cloud, 1, error));
            return frame().draw(*world.renderer);
        };
        CHECK(cloud_at(12, 0, 0, 0) == bare);
        // World positions are rounded, so the cloud may lie a hair beside its place. Where the middle of a pixel meets
        // the edge of a texel exactly, either texel is right; nothing else may differ.
        constexpr float hair = .002f;
        const Picture close[] = {cloud_at(-12, away, 0, 0), cloud_at(-12, away, hair, 0), cloud_at(-12, away, -hair, 0),
                                 cloud_at(-12, away, 0, hair), cloud_at(-12, away, 0, -hair)};
        const Picture& distant = cloud_at(12, away, 0, 0);
        size_t covered = 0;
        for(size_t i = 0; i < distant.size(); ++i) {
            CHECK(std::any_of(std::begin(close), std::end(close), [&](const Picture& picture) { return picture[i] == distant[i]; }));
            covered += distant[i] != bare[i];
        }
        // Only the faint rim of the disc is lost to rounding.
        const float radius = std::sqrt(float(covered) / 3.14159265f) / (.4f * metre);
        CHECK(radius > .92f && radius < 1.01f);

        // An effect that counts as twice as near comes forward by half the distance of a lens that sees as much as
        // the screen shows, which a guard band does not change. The front of the box is half a metre before its middle.
        if(look.toward.z == -1) {
            const float shown = float(sdk::Renderer3D::screen_height()) / float(sdk::Renderer3D::output_scale() * frame().height);
            const float forward_by = camera.view_height * shown * .8660254f * .5f;
            for(const bool hidden : {false, true}) {
                sdk::Particle3DValue cloud;
                cloud.position = {0, 0, .5f - forward_by + (hidden ? -.1f : .1f)};
                cloud.radius = .2f; cloud.closer = 2;
                OK(world.renderer->set_particles(&cloud, 1, error));
                CHECK((frame().draw(*world.renderer) == bare) == hidden);
            }
        }
    }
    std::puts("effects ok");
}

// Nothing of a flat camera stays behind in a perspective one, and drawing allocates nothing.
void switches_back() {
    auto world = random_world(19, true);
    sdk::Camera3DValue lens;
    lens.position = {3, 4, 14}; lens.target = {0, 0, 0};
    OK(world.renderer->set_camera(lens, error));
    const Picture before = frame().draw(*world.renderer);
    const auto flat = flat_camera(back(looks[3].toward, 30), looks[3].toward, 9, .1f, 60);
    OK(world.renderer->set_camera(flat, error));
    const Picture first = frame().draw(*world.renderer);
    const size_t allocations = test_support::allocations;
    OK(world.renderer->set_camera(lens, error));
    OK(world.renderer->render(frame().surface, error));
    const bool same = frame().pixels == before;
    OK(world.renderer->set_camera(flat, error));
    OK(world.renderer->render(frame().surface, error));
    CHECK(test_support::allocations == allocations);
    CHECK(same && frame().pixels == first && first != before);
    std::puts("switching ok");
}

void maps_points() {
    for(const auto& look : looks) {
        auto camera = flat_camera({3, 9, -4}, look.toward, 7.5f, .5f, 50);
        for(const float aspect : {0.0f, 2.0f}) {
            camera.aspect_ratio = aspect;
            for(const auto [x, y, distance] : {std::array<float, 3>{0, 0, 1}, {320, 0, 9}, {100.25f, 77.5f, 49}}) {
                Vec3D origin, direction;
                CHECK(sdk::camera_ray3d(camera, x, y, 320, 240, origin, direction));
                sdk::ProjectPoint3D point;
                CHECK(sdk::project_point3d({origin.x + direction.x * distance, origin.y + direction.y * distance, origin.z + direction.z * distance}, camera, 320, 240, point));
                CHECK(std::fabs(point.x - x) < .01f && std::fabs(point.y - y) < .01f && std::fabs(point.depth - distance) < .001f);
            }
        }
    }
    // A guard band shows more at the same scale.
    const auto camera = flat_camera({0, 0, 10}, {0, 0, -1}, 10, .1f, 50);
    const auto wide = sdk::guard_band_camera3d(camera, 320, 240, 384, 288);
    sdk::ProjectPoint3D a, b;
    CHECK(sdk::project_point3d({1.5f, -2, 3}, camera, 320, 240, a) && sdk::project_point3d({1.5f, -2, 3}, wide, 384, 288, b));
    CHECK(std::fabs(a.x + 32 - b.x) < .01f && std::fabs(a.y + 24 - b.y) < .01f);
    // The view volume is a box.
    sdk::Camera3DValue square = camera;
    square.aspect_ratio = 1;
    const sdk::Frustum3D volume(square);
    CHECK(volume.valid());
    CHECK(volume.intersects_box({4.9f, 4.9f, 9}, {6, 6, 9.5f}) && volume.intersects_box({4.9f, 4.9f, -39.5f}, {6, 6, -39}));
    CHECK(!volume.intersects_box({5.1f, 0, -30}, {6, 1, -29}) && !volume.intersects_box({0, -7, 9}, {1, -5.1f, 9.5f}));
    CHECK(!volume.intersects_box({0, 0, 9.95f}, {1, 1, 12}) && !volume.intersects_box({0, 0, -42}, {1, 1, -40.1f}));
    std::puts("points ok");
}

void refuses_bad_values() {
    auto renderer = session();
    for(const float height : {0.0f, -1.0f, 2000000.0f, std::nanf("")}) {
        auto camera = flat_camera({0, 0, 5}, {0, 0, -1}, 10, .1f, 50);
        camera.view_height = height;
        CHECK(!renderer->set_camera(camera, error) && error == sdk::Error3D::InvalidCamera);
        Vec3D f, r, u;
        CHECK(!sdk::camera_basis3d(camera, f, r, u));
        // It means nothing to a perspective camera.
        camera.projection = sdk::Projection3D::Perspective;
        OK(renderer->set_camera(camera, error));
    }
    sdk::Camera3DValue unknown;
    unknown.projection = static_cast<sdk::Projection3D>(2);
    CHECK(!renderer->set_camera(unknown, error) && error == sdk::Error3D::InvalidCamera);
    std::puts("values ok");
}
}

int main() {
    maps_points();
    refuses_bad_values();
    keeps_its_size();
    cuts_lit_surfaces();
    draws_metal();
    draws_billboards();
    draws_huge_meshes();
    casts_ground_shadows();
    lays_round_shadows();
    shines_spot_lights();
    surrounds_with_sky_and_fog();
    draws_effects();
    scrolls_by_whole_pixels();
    switches_back();
    matches_rays();
}
