// What the player holds in front of the camera (held_in_front): the world never covers it, and nothing else
// about it changes. Most checks compare two pictures of the renderer itself: the same held things without the
// world that is in the way, or without the setting where no world is in the way.
#include "three_d.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "environment_3d.hpp"
#include "particle_list_3d.hpp"
#include "vec3d_math.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

namespace {
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)
using sdk::Vec3D;
using Pixels = std::vector<uint16_t>;
sdk::Error3D error;

struct Model {
    std::vector<sdk::Vertex3D> vertices;
    std::vector<uint32_t> indices;
    void quad(Vec3D a, Vec3D b, Vec3D c, Vec3D d) {
        const auto first = uint32_t(vertices.size());
        Vec3D normal = sdk::vec3d_cross(sdk::vec3d_subtract(b, a), sdk::vec3d_subtract(c, a));
        CHECK(sdk::vec3d_normalize(normal));
        vertices.insert(vertices.end(), {{a, normal, 0, 1}, {b, normal, 1, 1}, {c, normal, 1, 0}, {d, normal, 0, 0}});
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

// A gun of two parts at the lower right, seen from the origin along -z. Its barrel reaches to z = -1.15.
// The world is a wall that moves, a floor, a checkered far wall and a crate.
struct Stage {
    std::unique_ptr<sdk::Renderer3D> renderer;
    int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    Pixels pixels = Pixels(size_t(width) * size_t(height));
    blit::Surface surface{reinterpret_cast<uint8_t*>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(width, height)};
    sdk::Camera3DValue camera{};
    sdk::Texture3D checker, soft, chrome;
    sdk::Instance3D barrel, grip, wall, floor, far_wall, crate;
    sdk::Billboard3D flash, tag, poster;
    std::array<uint16_t, 64> texels{};
    std::array<uint8_t, 64> coverage{};
    std::vector<sdk::Instance3D> gun, world;
    sdk::MeshRenderOptions3D options{};

    Stage() {
        sdk::Config3D config;
        config.clear_color = {10, 20, 30};
        config.resource_budget_bytes = 1024 * 1024;
        renderer = sdk::Renderer3D::create(config, error);
        CHECK(renderer);
        OK(renderer->set_depth_capture(true, error));
        OK(renderer->prepare_environment(error));
        sdk::ParticleLimits3D room;
        room.particles = 8;
        OK(renderer->prepare_particles(room, error));
        camera.position = {};
        camera.target = {0, 0, -1};
        camera.far_plane = 40;
        OK(renderer->set_camera(camera, error));
        OK(renderer->set_directional_light({.4f, -1, -.5f}, {255, 255, 255}, .7f, error));
        for(unsigned i = 0; i < 64; ++i) {
            texels[i] = ((i % 8 / 2 + i / 16) & 1u) ? 0xffff : 0x3186;
            const float x = float(i % 8) - 3.5f, y = float(i / 8) - 3.5f;
            coverage[i] = uint8_t(std::max(255 - (x * x + y * y) * 16, 0.f));
        }
        checker = renderer->create_texture({texels.data(), 8, 8, nullptr}, error); CHECK(checker);
        soft = renderer->create_texture({texels.data(), 8, 8, coverage.data()}, error); CHECK(soft);
        chrome = renderer->create_reflection(sdk::ReflectionLook3D::Chrome, error); CHECK(chrome);
        barrel = add(box({.05f, .05f, .4f}), {}, {255, 0, 0}, {.25f, -.2f, -.75f});
        grip = add(box({.06f, .14f, .08f}), checker, {255, 200, 0}, {.25f, -.27f, -.55f});
        gun = {barrel, grip};
        Model upright;
        upright.quad({-6, -3, 0}, {6, -3, 0}, {6, 3, 0}, {-6, 3, 0});
        Model lying;
        lying.quad({-12, 0, 12}, {12, 0, 12}, {12, 0, -12}, {-12, 0, -12});
        wall = add(upright, {}, {0, 120, 255}, {0, 0, -30});
        far_wall = add(upright, checker, {0, 255, 90}, {0, 1, -9});
        floor = add(lying, {}, {90, 90, 90}, {0, -1.5f, 0});
        crate = add(box({.5f, .5f, .5f}), checker, {0, 90, 255}, {1.2f, -.6f, -4});
        world = {wall, far_wall, floor, crate};
        hide_sprites();
    }
    sdk::Instance3D add(const Model& model, sdk::Texture3D texture, sdk::Color3D color, Vec3D at) {
        const auto mesh = renderer->create_mesh(model.view(), error); CHECK(mesh);
        const auto instance = renderer->create_instance(mesh, texture, error); CHECK(instance);
        OK(renderer->set_material(instance, texture, color, error));
        move(instance, at);
        return instance;
    }
    void move(sdk::Instance3D instance, Vec3D at) {
        sdk::Transform3DValue pose;
        pose.position = at;
        OK(renderer->set_transform(instance, pose, error));
    }
    void wall_at(float distance) { move(wall, {0, 0, -distance}); }
    void hold(bool held) {
        options.held_in_front = held;
        for(const auto instance : gun) OK(renderer->set_render_options(instance, options, error));
    }
    sdk::Billboard3D sprite(sdk::Texture3D texture, Vec3D at, const sdk::Billboard3DValue& value, sdk::Billboard3D into = {}) {
        if(!into) into = renderer->create_billboard(texture, error);
        CHECK(into);
        sdk::Affine3D pose;
        pose.m = {1, 0, 0, at.x, 0, 1, 0, at.y, 0, 0, 1, at.z};
        OK(renderer->set_billboard(into, pose, value, error));
        return into;
    }
    void hide_sprites() {
        sdk::Billboard3DValue none;
        none.visible = false;
        flash = sprite(soft, {}, none, flash);
        tag = sprite(checker, {}, none, tag);
        poster = sprite(checker, {}, none, poster);
    }
    const Pixels& draw() {
        OK(renderer->render(surface, error));
        return pixels;
    }
    const Pixels& draw(const std::vector<sdk::Instance3D>& chosen) {
        OK(renderer->render_scene(surface, chosen.data(), chosen.size(), nullptr, 0, error));
        return pixels;
    }
    // Where the gun is when no other mesh exists. It is not held afterwards.
    std::vector<bool> gun_mask() {
        hold(true);
        draw(gun);
        const auto* depth = renderer->depth_capture();
        std::vector<bool> mask(pixels.size());
        for(size_t i = 0; i < mask.size(); ++i) mask[i] = depth[i] & 0x8000;
        hold(false);
        return mask;
    }
};
size_t count(const std::vector<bool>& mask) { return size_t(std::count(mask.begin(), mask.end(), true)); }
size_t differing(const Pixels& a, const Pixels& b, const std::vector<bool>* only = nullptr) {
    size_t result = 0;
    for(size_t i = 0; i < a.size(); ++i) result += a[i] != b[i] && (!only || (*only)[i]);
    return result;
}

void a_near_wall_does_not_cut_it() {
    Stage stage;
    const auto mask = stage.gun_mask();
    CHECK(count(mask) > 300);
    // In front of the whole gun, and through its middle.
    for(const float distance : {.3f, .7f, 1.f}) {
        stage.wall_at(30);
        stage.hold(false);
        const Pixels open = stage.draw();
        stage.wall_at(distance);
        const Pixels cut = stage.draw();
        stage.hold(true);
        const Pixels held = stage.draw();
        CHECK(differing(cut, open, &mask) > 20);
        CHECK(differing(held, open, &mask) == 0);
        // Beside the gun the wall is as before.
        for(size_t i = 0; i < mask.size(); ++i) if(!mask[i]) CHECK(held[i] == cut[i]);
        int first, end;
        stage.renderer->held_rows(first, end);
        const auto* depth = stage.renderer->depth_capture();
        for(size_t i = 0; i < mask.size(); ++i) {
            CHECK(bool(depth[i] & 0x8000) == mask[i]);
            if(mask[i]) CHECK(int(i) / stage.width >= first && int(i) / stage.width < end);
        }
    }
    std::puts("a near wall ok");
}

// Everything that reads the depth of a finished picture still works with the gun's own place.
void nothing_else_changes() {
    Stage stage;
    sdk::Environment3DValue around;
    sdk::SpotLight3DValue lamp;
    lamp.position = {.6f, .8f, -.2f};
    lamp.direction = {-.35f, -1, -.6f};
    lamp.angle = 70;
    lamp.range = 12;
    lamp.intensity = 2;
    sdk::DirectionalShadow3DValue shadows;
    shadows.enabled = true;
    shadows.plane_y = -1.5f;
    sdk::RoundShadow3DValue round;
    round.position = {0, -1.5f, -3};
    round.radius = 1;
    const auto compare = [&](const char* name) {
        const auto mask = stage.gun_mask();
        stage.wall_at(30);
        stage.hold(false);
        const Pixels plain = stage.draw();
        stage.hold(true);
        const Pixels held = stage.draw();
        stage.wall_at(.5f);
        const size_t changed = differing(plain, held), covered = differing(stage.draw(), plain, &mask);
        if(changed || covered) std::fprintf(stderr, "%s: %zu pixels, %zu with a wall\n", name, changed, covered);
        CHECK(changed == 0 && covered == 0);
        stage.wall_at(30);
        return plain;
    };
    const Pixels plain = compare("plain");
    OK(stage.renderer->set_point_light(0, {.5f, .3f, -.6f}, {255, 120, 0}, 3, 1, error));
    compare("point light");
    OK(stage.renderer->set_cast_shadows(stage.barrel, true, error));
    OK(stage.renderer->set_cast_shadows(stage.crate, true, error));
    OK(stage.renderer->set_directional_shadows(shadows, error));
    OK(stage.renderer->set_round_shadows(&round, 1, error));
    CHECK(compare("shadows") != plain);
    OK(stage.renderer->set_spot_light(0, lamp, error));
    const Pixels dry = compare("spot light");
    around.fog.enabled = true;
    around.fog.start = .3f;
    around.fog.end = 6;
    around.fog.color = {200, 210, 220};
    OK(stage.renderer->set_environment(around, error));
    CHECK(compare("fog") != dry);
    around.sky.enabled = true;
    around.sky.clouds = .5f;
    around.water_count = 1;
    around.water[0].position = {0, -1.2f, -4};
    around.water[0].size_x = around.water[0].size_z = 6;
    OK(stage.renderer->set_environment(around, error));
    compare("sky and water");
    OK(stage.renderer->set_environment({}, error));
    stage.options.reflection.picture = stage.chrome;
    stage.options.reflection.strength = .6f;
    compare("metal");
    stage.options.lighting = sdk::LightingMode3D::Flat;
    stage.options.texture_mapping = sdk::TextureMapping3D::Affine;
    compare("flat metal");
    std::puts("everything else ok");
}

// The gun stands in water and in a cloud of smoke, and a poster hangs between it and the eye.
void the_world_never_shows_over_it() {
    Stage stage;
    const auto mask = stage.gun_mask();
    stage.hold(true);
    const Pixels open = stage.draw();
    sdk::Environment3DValue around;
    around.water_count = 1;
    around.water[0].position = {0, -.1f, -3};
    around.water[0].size_x = around.water[0].size_z = 12;
    OK(stage.renderer->set_environment(around, error));
    sdk::Billboard3DValue near_poster;
    near_poster.width = near_poster.height = .4f;
    near_poster.pivot_y = .5f;
    stage.sprite(stage.checker, {.15f, -.15f, -.3f}, near_poster, stage.poster);
    near_poster.blend = sdk::BillboardBlend3D::Alpha;
    stage.sprite(stage.soft, {.1f, -.1f, -.28f}, near_poster, stage.flash);
    sdk::Particle3DValue smoke;
    smoke.position = {.1f, -.1f, -.4f};
    smoke.radius = .2f;
    OK(stage.renderer->set_particles(&smoke, 1, error));
    CHECK(differing(stage.draw(), open, &mask) == 0);
    CHECK(differing(stage.pixels, open) > 400);
    stage.hold(false);
    CHECK(differing(stage.draw(), open, &mask) > 100);
    std::puts("nothing over it ok");
}

void held_things_hide_each_other() {
    Stage stage;
    const Pixels alone = [&] { stage.hold(false); return stage.draw(stage.gun); }();
    stage.wall_at(.3f);
    const auto mask = stage.gun_mask();
    stage.hold(true);
    CHECK(differing(stage.draw(), alone, &mask) == 0);
    // The other way round: the grip becomes the far one.
    stage.move(stage.grip, {.25f, -.22f, -1.3f});
    stage.hold(false);
    const Pixels swapped = stage.draw(stage.gun);
    const auto both = stage.gun_mask();
    stage.hold(true);
    CHECK(differing(stage.draw(), swapped, &both) == 0 && swapped != alone);
    std::puts("two held things ok");
}

// Skinned characters are dynamic meshes.
void a_changing_mesh_is_held_too() {
    Stage stage;
    const Model shape = box({.05f, .05f, .4f});
    const auto mesh = stage.renderer->create_dynamic_mesh(shape.view(), error); CHECK(mesh);
    const auto arm = stage.renderer->create_instance(mesh, {}, error); CHECK(arm);
    OK(stage.renderer->set_material(arm, {}, {255, 180, 140}, error));
    stage.move(arm, {-.25f, -.2f, -.75f});
    stage.gun.push_back(arm);
    std::vector<Vec3D> positions, normals;
    for(const auto& vertex : shape.vertices) {
        positions.push_back(vertex.position);
        positions.back().x += vertex.position.z * .3f;
        normals.push_back(vertex.normal);
    }
    for(int step = 0; step < 2; ++step) {
        const auto mask = stage.gun_mask();
        stage.wall_at(30);
        const Pixels open = stage.draw();
        stage.wall_at(.35f);
        stage.hold(true);
        CHECK(differing(stage.draw(), open, &mask) == 0);
        OK(stage.renderer->update_dynamic_mesh(mesh, positions.data(), normals.data(), positions.size(), error));
    }
    std::puts("a changing mesh ok");
}

// It may come as near as anything else, and is cut at the same place.
void the_near_plane_stays_where_it_was() {
    Stage stage;
    for(const float z : {-.55f, -.51f, -.45f, -.3f}) {
        stage.move(stage.barrel, {.02f, -.03f, z});
        stage.hold(false);
        const Pixels plain = stage.draw();
        stage.hold(true);
        stage.draw();
        // Along an edge that the plane cuts, the last pixel has an uncertain depth, and the world behind could win it.
        const auto* depth = stage.renderer->depth_capture();
        for(size_t i = 0; i < plain.size(); ++i) CHECK(stage.pixels[i] == plain[i] || depth[i] & 0x8000);
        CHECK(differing(stage.pixels, plain) <= size_t(stage.height) / 2);
    }
    std::puts("near plane ok");
}

void effects_on_it_are_seen() {
    Stage stage;
    sdk::Billboard3DValue glow;
    glow.width = glow.height = .5f;
    glow.pivot_y = .5f;
    glow.blend = sdk::BillboardBlend3D::Alpha;
    glow.held_in_front = true;
    sdk::Particle3DValue smoke;
    smoke.position = {.25f, -.1f, -1.2f};
    smoke.radius = .15f;
    smoke.color = {255, 255, 255};
    smoke.held_in_front = true;
    const auto mask = stage.gun_mask();
    stage.hold(true);
    stage.wall_at(.5f);
    const Pixels bare = stage.draw();
    // Behind the muzzle: the barrel hides its middle, and the wall, which is nearer, hides nothing.
    stage.sprite(stage.soft, {.25f, -.2f, -1.2f}, glow, stage.flash);
    const Pixels lit = stage.draw();
    const auto* depth = stage.renderer->depth_capture();
    size_t seen = 0;
    for(size_t i = 0; i < mask.size(); ++i) {
        const bool changed = lit[i] != bare[i];
        CHECK(!changed || !mask[i]);
        seen += changed;
        CHECK(bool(depth[i] & 0x8000) == (mask[i] || changed));
    }
    CHECK(seen > 100);
    // In front of the muzzle it covers the gun as well.
    stage.sprite(stage.soft, {.2f, -.16f, -.4f}, glow, stage.flash);
    CHECK(differing(stage.draw(), bare, &mask) > 50);
    stage.hide_sprites();
    OK(stage.renderer->set_particles(&smoke, 1, error));
    const Pixels smoking = stage.draw();
    CHECK(differing(smoking, bare) > 50 && differing(smoking, bare, &mask) == 0);
    // Without a model in the picture it is seen just the same.
    for(const auto part : stage.gun) stage.move(part, {0, 0, 30});
    const Pixels wall = [&] { OK(stage.renderer->set_particles(nullptr, 0, error)); return stage.draw(); }();
    OK(stage.renderer->set_particles(&smoke, 1, error));
    CHECK(differing(stage.draw(), wall) > 50);
    OK(stage.renderer->set_particles(nullptr, 0, error));
    // A cutout sprite is solid: it hides what is behind it and a wall does not hide it.
    glow.blend = sdk::BillboardBlend3D::Cutout;
    stage.sprite(stage.checker, {.1f, 0, -1}, glow, stage.tag);
    CHECK(differing(stage.draw(), wall) > 300);
    glow.held_in_front = false;
    stage.sprite(stage.checker, {.1f, 0, -1}, glow, stage.tag);
    CHECK(stage.draw() == wall);
    std::puts("effects ok");
}

// set_band_reuse() must notice every change, and turning the setting on and off allocates nothing.
void reused_bands_and_memory() {
    std::vector<Pixels> shown[2];
    std::vector<Pixels> depths[2];
    for(const bool reuse : {false, true}) {
        Stage stage;
        OK(stage.renderer->set_band_reuse(reuse, error));
        stage.wall_at(.6f);
        sdk::Billboard3DValue glow;
        glow.width = glow.height = .5f;
        glow.blend = sdk::BillboardBlend3D::Alpha;
        for(int step = 0; step < 6; ++step) {
            const size_t before = test_support::allocations;
            stage.hold(step & 1);
            glow.held_in_front = step & 2;
            stage.sprite(stage.soft, {.25f, -.3f, -1.1f}, glow, stage.flash);
            stage.draw();
            CHECK(test_support::allocations == before);
            for(int again = 0; again < 4; ++again) {
                stage.draw();
                shown[reuse].push_back(stage.pixels);
                const auto* depth = stage.renderer->depth_capture();
                depths[reuse].emplace_back(depth, depth + stage.pixels.size());
            }
        }
        if(reuse) CHECK(stage.renderer->stats().reused_bands > 0);
    }
    CHECK(shown[0] == shown[1] && depths[0] == depths[1]);
    CHECK(shown[0][0] != shown[0][4]);
    std::puts("reused bands ok");
}

void a_flat_camera_ignores_it() {
    Stage stage;
    stage.camera.projection = sdk::Projection3D::Flat;
    stage.camera.view_height = 1.5f;
    OK(stage.renderer->set_camera(stage.camera, error));
    sdk::Billboard3DValue glow;
    glow.width = glow.height = .5f;
    glow.blend = sdk::BillboardBlend3D::Alpha;
    sdk::Particle3DValue smoke;
    smoke.position = {.25f, -.1f, -1.2f};
    Pixels pictures[2];
    stage.wall_at(.7f);
    for(const bool held : {false, true}) {
        glow.held_in_front = smoke.held_in_front = held;
        stage.hold(held);
        stage.sprite(stage.soft, {.25f, -.3f, -1.1f}, glow, stage.flash);
        OK(stage.renderer->set_particles(&smoke, 1, error));
        pictures[held] = stage.draw();
        int first, end;
        stage.renderer->held_rows(first, end);
        CHECK(first == end);
    }
    CHECK(pictures[0] == pictures[1]);
    std::puts("flat camera ok");
}
}

int main() {
    a_near_wall_does_not_cut_it();
    nothing_else_changes();
    the_world_never_shows_over_it();
    held_things_hide_each_other();
    a_changing_mesh_is_held_too();
    the_near_plane_stays_where_it_was();
    effects_on_it_are_seen();
    reused_bands_and_memory();
    a_flat_camera_ignores_it();
}
