// Renderer3D::set_band_reuse() must never change a pixel. Every test compares a renderer that reuses
// bands with one that draws everything, because a missed input shows up only as a stale band.
#include "three_d.hpp"
#include "environment_3d.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "affine_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace {
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)

constexpr unsigned bands = BLIT3D_TEST_BANDS;
// One changed frame, one that keeps the pixels and two that can copy them; a view change uses one more.
constexpr unsigned renders_per_step = 4;

using Pixels = std::vector<uint16_t>;
struct Image {
    Pixels color, depth;
    bool operator==(const Image& other) const { return color == other.color && depth == other.depth; }
};

Pixels checker(uint16_t a, uint16_t b) {
    Pixels result(64);
    for(unsigned i = 0; i < 64; ++i) result[i] = ((i % 8 / 2 + i / 16) & 1u) ? a : b;
    return result;
}
constexpr uint16_t red = 31, green = 63u << 5, blue = 31u << 11, white = 0xffff;

constexpr std::array<sdk::Vec3D, 4> upright{{{-1,-1,0}, {-1,1,0}, {1,1,0}, {1,-1,0}}};
constexpr std::array<sdk::Vec3D, 4> toward_camera{{{0,0,-1}, {0,0,-1}, {0,0,-1}, {0,0,-1}}};
constexpr std::array<uint32_t, 6> indices{{0,1,2, 0,2,3}};
std::array<sdk::Vertex3D, 4> quad(bool flat_on_ground) {
    std::array<sdk::Vertex3D, 4> result{};
    for(unsigned i = 0; i < 4; ++i) {
        const auto p = upright[i];
        result[i].position = flat_on_ground ? sdk::Vec3D{p.x, 0, p.y} : p;
        result[i].normal = flat_on_ground ? sdk::Vec3D{0,1,0} : sdk::Vec3D{0,0,-1};
        result[i].u = (p.x + 1) / 2;
        result[i].v = (1 - p.y) / 2;
    }
    return result;
}

// Every kind of thing the renderer draws, placed so that each one covers only a few bands.
struct World {
    sdk::Error3D error{};
    std::unique_ptr<sdk::Renderer3D> renderer;
    int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    Pixels storage = Pixels(size_t(width) * size_t(height));
    blit::Surface surface{reinterpret_cast<uint8_t*>(storage.data()), blit::PixelFormat::RGB565,
                          blit::Size(width, height)};

    sdk::Camera3DValue camera{};
    sdk::DirectionalShadow3DValue shadows{};
    sdk::MeshRenderOptions3D options{};
    sdk::Environment3DValue around{};
    sdk::Billboard3DValue cutout{}, glass{};
    sdk::Transform3DValue cutout_pose{}, glass_pose{};
    sdk::Mesh3D ground, wall, painted_mesh, soft, scrolling;
    sdk::Texture3D opaque, holes, other, temporary, mirrored;
    sdk::Instance3D floor, mover, painted, dynamic, scroll, caster, twin_a, twin_b;
    sdk::Billboard3D cutout_sprite, glass_sprite;
    std::vector<sdk::Instance3D> instances;
    std::vector<sdk::Billboard3D> billboards;

    explicit World(bool reuse, bool depth = true) {
        sdk::Config3D config;
        config.max_instances = 16;
        config.clear_color = {10,20,30};
        renderer = sdk::Renderer3D::create(config, error);
        CHECK(renderer);
        if(depth) OK(renderer->set_depth_capture(true, error));
        if(reuse) OK(renderer->set_band_reuse(true, error));
        camera.position = {0,1.5f,-6};
        camera.far_plane = 40;
        OK(renderer->set_camera(camera, error));
        OK(renderer->set_directional_light({.4f,-1,.5f}, {255,255,255}, .6f, error));

        const auto lying = quad(true), standing = quad(false);
        const std::array<sdk::Color3D, 4> colors{{{255,0,0}, {0,255,0}, {0,0,255}, {255,255,0}}};
        sdk::Mesh3DView view{lying.data(), 4, indices.data(), 6};
        ground = renderer->create_mesh(view, error); CHECK(ground);
        view.vertices = standing.data();
        wall = renderer->create_mesh(view, error); CHECK(wall);
        soft = renderer->create_dynamic_mesh(view, error); CHECK(soft);
        view.scrollable_uv = true;
        scrolling = renderer->create_mesh(view, error); CHECK(scrolling);
        view.scrollable_uv = false;
        view.colors = colors.data();
        painted_mesh = renderer->create_mesh(view, error); CHECK(painted_mesh);

        opaque = texture(red, white, nullptr);
        other = texture(blue, green, nullptr);
        std::array<uint8_t, 64> alpha{};
        for(unsigned i = 0; i < 64; ++i) alpha[i] = i % 8 < 4 ? 255 : 90;
        holes = texture(green, white, alpha.data());

        floor = place(ground, {}, {0,-1.6f,2}, 5);
        mover = place(wall, opaque, {-3,2.2f,0}, .3f);
        painted = place(painted_mesh, opaque, {-1.5f,1,0}, .5f);
        dynamic = place(soft, {}, {0,1,0}, .5f);
        scroll = place(scrolling, opaque, {1.5f,1,0}, .5f);
        caster = place(ground, {}, {-1,-.8f,1}, .5f);
        twin_a = place(wall, {}, {3,1,0}, .4f);
        twin_b = place(wall, {}, {3,1,0}, .4f);
        OK(renderer->set_material(twin_a, {}, {255,0,0}, error));
        OK(renderer->set_material(twin_b, {}, {0,0,255}, error));

        cutout_sprite = renderer->create_billboard(holes, error); CHECK(cutout_sprite);
        glass_sprite = renderer->create_billboard(holes, error); CHECK(glass_sprite);
        cutout_pose.position = {1,-1.5f,0};
        glass_pose.position = {2,-1.5f,0};
        glass.blend = sdk::BillboardBlend3D::Alpha;
        glass.opacity = 200;
        set_sprites();
        billboards = {cutout_sprite, glass_sprite};
    }
    sdk::Texture3D texture(uint16_t a, uint16_t b, const uint8_t* alpha) {
        const auto pixels = checker(a, b);
        const auto result = renderer->create_texture({pixels.data(), 8, 8, alpha}, error);
        CHECK(result);
        return result;
    }
    sdk::Instance3D place(sdk::Mesh3D mesh, sdk::Texture3D image, sdk::Vec3D position, float scale) {
        const auto result = renderer->create_instance(mesh, image, error);
        CHECK(result);
        move(result, position, scale);
        instances.push_back(result);
        return result;
    }
    void move(sdk::Instance3D instance, sdk::Vec3D position, float scale) {
        sdk::Transform3DValue pose;
        pose.position = position;
        pose.scale = {scale, scale, scale};
        OK(renderer->set_transform(instance, pose, error));
    }
    void repaint(sdk::Texture3D image, uint16_t a, uint16_t b, const uint8_t* alpha = nullptr) {
        const auto pixels = checker(a, b);
        OK(renderer->update_texture(image, {pixels.data(), 8, 8, alpha}, error));
    }
    void set_sprites() {
        OK(renderer->set_billboard(cutout_sprite, sdk::affine3d(cutout_pose), cutout, error));
        OK(renderer->set_billboard(glass_sprite, sdk::affine3d(glass_pose), glass, error));
    }
    void set_options() { OK(renderer->set_render_options(painted, options, error)); }
    void set_camera() { OK(renderer->set_camera(camera, error)); }
    // A striped sky in two colours; the lower half is there or not.
    void paint_sky(uint16_t a, uint16_t b, bool whole) {
        Pixels pixels(64 * (whole ? 32 : 16));
        for(size_t i = 0; i < pixels.size(); ++i) pixels[i] = (i / 4 + i / 256) % 2 ? a : b;
        CHECK(renderer->create_sky_picture({pixels.data(), 64, uint16_t(whole ? 32 : 16)}, around.sky, error));
        set_around();
    }
    void set_around() { OK(renderer->prepare_environment(error)); OK(renderer->set_environment(around, error)); }
    void set_spot(sdk::Vec3D direction, float intensity) {
        sdk::SpotLight3DValue light;
        light.position = {0,1.5f,-6};
        light.direction = direction;
        light.intensity = intensity;
        light.angle = 20;
        light.range = 15;
        OK(renderer->set_spot_light(2, light, error));
    }
    void set_shadows() { OK(renderer->set_directional_shadows(shadows, error)); }
    void remove(sdk::Instance3D instance) {
        OK(renderer->destroy(instance, error));
        instances.erase(std::remove_if(instances.begin(), instances.end(), [&](sdk::Instance3D item) {
            return item.value.slot == instance.value.slot && item.value.generation == instance.value.generation;
        }), instances.end());
    }
    Image render() {
        // What a HUD leaves behind: reading last frame back from the surface would show this.
        std::fill(storage.begin(), storage.end(), uint16_t(0xa55a));
        const auto before = test_support::allocations;
        OK(renderer->render_scene(surface, instances.data(), instances.size(), billboards.data(), billboards.size(), error));
        CHECK(test_support::allocations == before);
        Image result{storage, {}};
        if(const auto* depth = renderer->depth_capture()) result.depth.assign(depth, depth + storage.size());
        return result;
    }
    unsigned reused() const { return renderer->stats().reused_bands; }
    void settle() { for(unsigned i = 0; i < renders_per_step; ++i) render(); CHECK(reused() == bands); }
};

struct Step { const char* name; void (*apply)(World&); };
// Each entry changes one input and must change the image or its depth; the fresh renders check that.
const Step steps[] = {
    {"start", [](World&) {}},
    {"move inside its bands", [](World& w) { w.move(w.mover, {-2.7f,2.2f,0}, .3f); }},
    {"move to other bands", [](World& w) { w.move(w.mover, {-2.7f,-.5f,0}, .3f); }},
    {"move out of view", [](World& w) { w.move(w.mover, {-2.7f,50,0}, .3f); }},
    {"move back into view", [](World& w) { w.move(w.mover, {-2.7f,2.2f,0}, .3f); }},
    {"move nearer, same centre", [](World& w) { w.move(w.mover, {-2.7f,2.2f,-.5f}, .3f); }},
    {"affine pose", [](World& w) {
        sdk::Affine3D pose;
        pose.m = {.5f,.2f,0,-2.7f, 0,.3f,0,2, 0,0,.5f,0};
        auto& error = w.error;
        OK(w.renderer->set_affine_transform(w.mover, pose, error));
    }},
    {"tint", [](World& w) { auto& error = w.error; OK(w.renderer->set_material(w.mover, w.opaque, {90,255,255}, error)); }},
    {"texture swap", [](World& w) { auto& error = w.error; OK(w.renderer->set_material(w.mover, w.other, {90,255,255}, error)); }},
    {"mesh texture pixels", [](World& w) { w.repaint(w.other, white, red); }},
    {"flat lighting", [](World& w) { w.options.lighting = sdk::LightingMode3D::Flat; w.set_options(); }},
    {"unlit", [](World& w) { w.options.lighting = sdk::LightingMode3D::Unlit; w.set_options(); }},
    {"no vertex colours", [](World& w) { w.options.vertex_colors = false; w.set_options(); }},
    {"pixel art filter", [](World& w) { w.options.filter = sdk::TextureFilter3D::PixelArt; w.set_options(); }},
    {"turned quad", [](World& w) {
        sdk::Transform3DValue pose;
        pose.position = {-1.5f,1,0};
        pose.rotation_y = std::sin(2.2f / 2);
        pose.rotation_w = std::cos(2.2f / 2);
        auto& error = w.error;
        OK(w.renderer->set_transform(w.painted, pose, error));
    }},
    {"affine mapping", [](World& w) { w.options.texture_mapping = sdk::TextureMapping3D::Affine; w.set_options(); }},
    {"single sided", [](World& w) { w.options.double_sided = false; w.set_options(); }},
    {"dynamic positions", [](World& w) {
        auto positions = upright;
        positions[1].y = 1.5f;
        auto& error = w.error;
        OK(w.renderer->update_dynamic_mesh(w.soft, positions.data(), toward_camera.data(), 4, error));
    }},
    {"dynamic normals", [](World& w) {
        auto positions = upright;
        positions[1].y = 1.5f;
        const std::array<sdk::Vec3D, 4> normals{{{0,1,0}, {0,1,0}, {0,1,0}, {0,1,0}}};
        auto& error = w.error;
        OK(w.renderer->update_dynamic_mesh(w.soft, positions.data(), normals.data(), 4, error));
    }},
    {"scrolled texture", [](World& w) { auto& error = w.error; OK(w.renderer->set_mesh_uv_offset(w.scrolling, .25f, 0, error)); }},
    {"submission order of equal depths", [](World& w) { std::swap(w.instances[6], w.instances[7]); }},
    {"left out of the list", [](World& w) { w.instances.erase(w.instances.begin() + 6); }},
    {"camera position", [](World& w) { w.camera.position.x = .3f; w.set_camera(); }},
    {"field of view", [](World& w) { w.camera.fov_degrees = 65; w.set_camera(); }},
    {"near plane", [](World& w) { w.camera.near_plane = .2f; w.set_camera(); }},
    {"aspect ratio", [](World& w) { w.camera.aspect_ratio = 1.5f; w.set_camera(); }},
    {"light direction", [](World& w) { auto& error = w.error; OK(w.renderer->set_directional_light({-.3f,-1,.8f}, {255,255,255}, .6f, error)); }},
    {"light colour", [](World& w) { auto& error = w.error; OK(w.renderer->set_directional_light({-.3f,-1,.8f}, {255,120,60}, .6f, error)); }},
    {"light intensity", [](World& w) { auto& error = w.error; OK(w.renderer->set_directional_light({-.3f,-1,.8f}, {255,120,60}, .3f, error)); }},
    {"ambient", [](World& w) { auto& error = w.error; OK(w.renderer->set_ambient(.4f, error)); }},
    {"point light on", [](World& w) { auto& error = w.error; OK(w.renderer->set_point_light(1, {0,0,-1}, {0,255,0}, 6, .9f, error)); }},
    {"point light moved", [](World& w) { auto& error = w.error; OK(w.renderer->set_point_light(1, {1,0,-1}, {0,255,0}, 6, .9f, error)); }},
    {"point light off", [](World& w) { auto& error = w.error; OK(w.renderer->set_point_light(1, {1,0,-1}, {0,255,0}, 6, 0, error)); }},
    {"caster flag", [](World& w) {
        // Without shadows the flag alone draws nothing, so both change here.
        auto& error = w.error;
        OK(w.renderer->set_cast_shadows(w.caster, true, error));
        w.shadows.enabled = true;
        w.shadows.plane_y = -1.6f;
        w.set_shadows();
    }},
    {"shadow opacity", [](World& w) { w.shadows.opacity = .7f; w.set_shadows(); }},
    {"shadow colour", [](World& w) { w.shadows.color = {200,0,0}; w.set_shadows(); }},
    {"shadow plane", [](World& w) { w.shadows.plane_y = -1.3f; w.set_shadows(); }},
    // Above the floor there is no receiver, so the next shadow steps need the plane back on it.
    {"shadow plane back on the floor", [](World& w) { w.shadows.plane_y = -1.6f; w.set_shadows(); }},
    {"caster moved", [](World& w) { w.move(w.caster, {-1,-.3f,1}, .5f); }},
    {"second caster", [](World& w) { auto& error = w.error; OK(w.renderer->set_cast_shadows(w.dynamic, true, error)); }},
    {"first caster off", [](World& w) { auto& error = w.error; OK(w.renderer->set_cast_shadows(w.caster, false, error)); }},
    {"billboard moved", [](World& w) { w.cutout_pose.position.y = -.9f; w.set_sprites(); }},
    {"billboard size", [](World& w) { w.cutout.width = 1.4f; w.set_sprites(); }},
    {"billboard pivot", [](World& w) { w.cutout.pivot_x = .3f; w.set_sprites(); }},
    {"billboard flip", [](World& w) { w.cutout.flip_x = true; w.set_sprites(); }},
    {"billboard tint", [](World& w) { w.cutout.color = {255,90,90}; w.set_sprites(); }},
    {"billboard cutoff", [](World& w) { w.cutout.alpha_cutoff = 60; w.set_sprites(); }},
    {"billboard source", [](World& w) { w.cutout.source_width = 6; w.set_sprites(); }},
    {"billboard crop", [](World& w) { w.cutout.clip_bottom = .4f; w.set_sprites(); }},
    {"billboard lit", [](World& w) { w.cutout.lit = true; w.set_sprites(); }},
    {"billboard opacity", [](World& w) { w.glass.opacity = 150; w.set_sprites(); }},
    {"billboard blend", [](World& w) { w.glass.blend = sdk::BillboardBlend3D::Cutout; w.set_sprites(); }},
    {"billboard alpha only", [](World& w) {
        std::array<uint8_t, 64> alpha{};
        for(unsigned i = 0; i < 64; ++i) alpha[i] = i / 8 < 4 ? 255 : 0;
        w.repaint(w.holes, green, white, alpha.data());
    }},
    {"billboard texture", [](World& w) { auto& error = w.error; OK(w.renderer->set_billboard_texture(w.glass_sprite, w.other, error)); }},
    {"billboard texture as created", [](World& w) { auto& error = w.error; OK(w.renderer->set_billboard_texture(w.glass_sprite, w.opaque, error)); }},
    {"billboard texture, another as created", [](World& w) {
        auto& error = w.error;
        OK(w.renderer->set_billboard_texture(w.glass_sprite, w.texture(green, blue, nullptr), error));
    }},
    {"billboard hidden", [](World& w) { w.cutout.visible = false; w.set_sprites(); }},
    {"billboard destroyed", [](World& w) {
        auto& error = w.error;
        OK(w.renderer->destroy(w.glass_sprite, error));
        w.billboards.pop_back();
    }},
    {"billboard created in the same slot", [](World& w) {
        auto& error = w.error;
        w.glass_sprite = w.renderer->create_billboard(w.opaque, error);
        CHECK(w.glass_sprite);
        w.billboards.push_back(w.glass_sprite);
        w.set_sprites();
    }},
    {"instance destroyed", [](World& w) { w.remove(w.mover); }},
    {"instance created in the same slot", [](World& w) { w.mover = w.place(w.painted_mesh, {}, {-2.7f,2.2f,0}, .3f); }},
    {"mesh and texture replaced in the same slots", [](World& w) {
        auto& error = w.error;
        w.remove(w.mover);
        w.temporary = w.texture(red, blue, nullptr);
        auto vertices = quad(false);
        const auto first = w.renderer->create_mesh({vertices.data(), 4, indices.data(), 6}, error);
        CHECK(first);
        w.mover = w.place(first, w.temporary, {-2.7f,2.2f,0}, .3f);
        // Drawn on purpose: the slots must be remembered with their first contents.
        w.settle();
        w.remove(w.mover);
        OK(w.renderer->destroy(first, error));
        OK(w.renderer->destroy(w.temporary, error));
        w.temporary = w.texture(green, green, nullptr);
        vertices[1].position.x = .5f;
        const auto second = w.renderer->create_mesh({vertices.data(), 4, indices.data(), 6}, error);
        CHECK(second && second.value.slot == first.value.slot);
        w.mover = w.place(second, w.temporary, {-2.7f,2.2f,0}, .3f);
    }},
    {"metal", [](World& w) {
        auto& error = w.error;
        w.mirrored = w.renderer->create_reflection(sdk::Sky3DValue{}, error);
        CHECK(w.mirrored);
        sdk::MeshRenderOptions3D options;
        options.reflection.picture = w.mirrored;
        OK(w.renderer->set_render_options(w.twin_b, options, error));
        OK(w.renderer->set_render_options(w.twin_a, options, error));
    }},
    {"metal under another sky", [](World& w) {
        sdk::Sky3DValue evening;
        evening.top = {60,20,90};
        evening.middle = evening.horizon = {250,110,40};
        auto& error = w.error;
        OK(w.renderer->update_reflection(w.mirrored, evening, error));
    }},
    {"metal seen from the side", [](World& w) { w.camera.position.x = .6f; w.set_camera(); }},
    {"sky", [](World& w) { w.around.sky.enabled = true; w.around.sky.clouds = .6f; w.set_around(); }},
    {"clouds moved", [](World& w) { w.around.sky.cloud_phase = .1f; w.set_around(); }},
    {"cartoon clouds", [](World& w) { w.around.sky.cloud_softness = 0; w.set_around(); }},
    {"clouds without detail", [](World& w) { w.around.sky.cloud_detail = 0; w.set_around(); }},
    {"smaller clouds", [](World& w) { w.around.sky.cloud_size = .4f; w.set_around(); }},
    {"cloud shape", [](World& w) {
        const auto stripes = checker(0, white);
        w.around.sky.cloud_shape = w.renderer->create_cloud_shape({stripes.data(), 8, 8}, w.error);
        CHECK(w.around.sky.cloud_shape);
        w.set_around();
    }},
    {"cloud shape destroyed", [](World& w) {
        auto& error = w.error;
        OK(w.renderer->destroy(w.around.sky.cloud_shape, error));
        w.around.sky.cloud_shape = {};
    }},
    {"fog", [](World& w) { w.around.fog.enabled = true; w.around.fog.start = 3; w.around.fog.end = 12; w.set_around(); }},
    {"fog colour", [](World& w) { w.around.fog.color = {200,90,90}; w.set_around(); }},
    {"rain", [](World& w) { w.around.weather.enabled = true; w.around.weather.amount = 1; w.set_around(); }},
    {"rain fell", [](World& w) { w.around.weather.time = .05; w.set_around(); }},
    {"snow", [](World& w) { w.around.weather.kind = sdk::WeatherKind3D::Snow; w.set_around(); }},
    {"water", [](World& w) { w.around.water[0].position = {0,-1.5f,0}; w.around.water_count = 1; w.set_around(); }},
    {"ripples moved", [](World& w) { w.around.water[0].phase = .3f; w.set_around(); }},
    {"spot light", [](World& w) { w.set_spot({0,-.2f,1}, 1); }},
    {"spot light turned", [](World& w) { w.set_spot({.1f,-.2f,1}, 1); }},
    {"spot light dimmed", [](World& w) { w.set_spot({.1f,-.2f,1}, .5f); }},
    {"painted sky", [](World& w) { w.around.weather = {}; w.around.sky.clouds = 0; w.paint_sky(red, green, true); }},
    {"painted sky turned", [](World& w) { w.around.sky.picture_turn = .05f; w.set_around(); }},
    {"painted sky smooth", [](World& w) { w.around.sky.picture_smooth = true; w.set_around(); }},
    {"camera turned under it", [](World& w) { w.camera.target.x += .5f; w.set_camera(); }},
    {"clouds over it", [](World& w) { w.around.sky.clouds = .6f; w.set_around(); }},
    {"clouds over it moved", [](World& w) { w.around.sky.cloud_phase = .3f; w.set_around(); }},
    {"another painted sky", [](World& w) { w.paint_sky(blue, white, false); }},
    {"painted sky destroyed", [](World& w) { auto& error = w.error; OK(w.renderer->destroy(w.around.sky.picture, error)); }},
    {"surroundings off", [](World& w) { w.around = {}; w.set_around(); }},
    {"spot light off", [](World& w) { w.set_spot({.1f,-.2f,1}, 0); }},
    {"everything removed", [](World& w) { w.instances.clear(); w.billboards.clear(); }},
};
constexpr size_t step_count = sizeof(steps) / sizeof(steps[0]);

// settle() checks for full reuse, so the fresh renderer also turns it on, but only after the last
// step: enabling forgets everything and its first render draws every band.
Image fresh_image(size_t last_step) {
    World world(true);
    for(size_t i = 0; i <= last_step; ++i) steps[i].apply(world);
    auto& error = world.error;
    OK(world.renderer->set_band_reuse(false, error));
    const auto image = world.render();
    CHECK(world.reused() == 0);
    return image;
}
void every_change_matches_a_fresh_renderer() {
    std::vector<Image> frames;
    std::vector<unsigned> reused;
    {
        World world(true);
        for(const auto& step : steps) {
            step.apply(world);
            for(unsigned i = 0; i < renders_per_step; ++i) {
                frames.push_back(world.render());
                reused.push_back(world.reused());
            }
        }
    }
    Image previous;
    for(size_t i = 0; i < step_count; ++i) {
        const auto expected = fresh_image(i);
        for(unsigned repeat = 0; repeat < renders_per_step; ++repeat) {
            const bool stale = !(frames[i * renders_per_step + repeat] == expected);
            if(stale) std::fprintf(stderr, "stale image: step '%s', render %u\n", steps[i].name, repeat);
            CHECK(!stale);
        }
        // A step that changes nothing would prove nothing.
        const bool unchanged = i && expected == previous;
        if(unchanged) std::fprintf(stderr, "step '%s' does not change the image\n", steps[i].name);
        CHECK(!unchanged);
        CHECK(reused[i * renders_per_step] < bands);
        CHECK(reused[i * renders_per_step + renders_per_step - 1] == bands);
        previous = expected;
    }
}

void sky_pictures_have_one_use() {
    World world(false);
    auto& error = world.error;
    const Pixels pixels(64 * 64, red);
    sdk::Sky3DValue sky;
    for(const auto size : {std::array<uint16_t, 2>{64, 64}, {48, 24}, {8, 4}, {64, 8}})
        CHECK(!world.renderer->create_sky_picture({pixels.data(), size[0], size[1]}, sky, error) && error == sdk::Error3D::InvalidTexture);
    const auto picture = world.renderer->create_sky_picture({pixels.data(), 64, 32}, sky, error);
    CHECK(picture && sky.horizon.r == 255 && sky.horizon.g == 0 && sky.top.r == 255 && sky.ground.r == 255);
    CHECK(!world.renderer->update_texture(picture, {pixels.data(), 64, 32}, error));
    world.around.sky.enabled = true;
    world.around.sky.picture = world.opaque;
    OK(world.renderer->prepare_environment(error));
    CHECK(!world.renderer->set_environment(world.around, error) && error == sdk::Error3D::InvalidHandle);
}
void default_surroundings_draw_nothing() {
    World plain(false);
    const auto expected = plain.render();
    plain.set_around();
    CHECK(plain.render() == expected);
    plain.around.fog.enabled = true;
    plain.around.fog.start = 1;
    plain.set_around();
    CHECK(!(plain.render() == expected));
    plain.around.fog.end = .5f;
    CHECK(!plain.renderer->set_environment(plain.around, plain.error));
    CHECK(plain.error == sdk::Error3D::InvalidEnvironment);
    plain.around = {};
    plain.set_around();
    CHECK(plain.render() == expected);
}

struct Random {
    uint32_t state;
    unsigned below(unsigned limit) { state = state * 1664525u + 1013904223u; return (state >> 16) % limit; }
    float between(float low, float high) { return low + (high - low) * float(below(1000)) / 999.0f; }
};
// Mixed changes with one to four renders between them, so changes also land before, during and right
// after the frame that keeps a band's pixels.
std::vector<Image> random_frames(uint32_t seed, bool reuse, unsigned& reused) {
    World w(reuse);
    auto& error = w.error;
    w.shadows.enabled = true;
    w.shadows.plane_y = -1.6f;
    w.set_shadows();
    OK(w.renderer->set_cast_shadows(w.caster, true, error));
    Random random{seed};
    std::vector<Image> result;
    for(unsigned change = 0; change < 60; ++change) {
        switch(random.below(11)) {
            case 0: case 1: {
                const float y = random.between(-4, 4);
                w.move(w.mover, {-2.7f,y,0}, .3f);
                break;
            }
            case 2: {
                const float y = random.between(-1.2f, 1);
                w.move(w.caster, {-1,y,1}, .5f);
                break;
            }
            case 3: {
                auto positions = upright;
                positions[2].y = random.between(.5f, 1.5f);
                OK(w.renderer->update_dynamic_mesh(w.soft, positions.data(), toward_camera.data(), 4, error));
                break;
            }
            case 4: OK(w.renderer->set_mesh_uv_offset(w.scrolling, float(random.below(4)) / 4, 0, error)); break;
            case 5: w.repaint(w.opaque, uint16_t(random.below(65536)), white); break;
            case 6: w.glass_pose.position.y = random.between(-2, 2); w.set_sprites(); break;
            case 7: w.cutout.opacity = uint8_t(random.below(2) * 255); w.set_sprites(); break;
            case 8: std::swap(w.instances[6], w.instances[7]); break;
            case 9: OK(w.renderer->set_cast_shadows(w.caster, random.below(2) != 0, error)); break;
            default: w.camera.position.x = float(random.below(3)) * .2f; w.set_camera(); break;
        }
        for(unsigned renders = 1 + random.below(4); renders; --renders) {
            result.push_back(w.render());
            reused += w.reused();
        }
    }
    return result;
}
void random_changes_match_full_redraws() {
    for(uint32_t seed = 1; seed <= 6; ++seed) {
        unsigned reused = 0, none = 0;
        const auto copied = random_frames(seed, true, reused), drawn = random_frames(seed, false, none);
        CHECK(copied == drawn);
        CHECK(reused > 0 && none == 0);
    }
}
void reuse_starts_on_the_third_identical_frame_and_stays_local() {
    World world(true);
    auto& error = world.error;
    // A new view: draw, sign, keep, copy.
    for(unsigned expected : {0u, 0u, 0u, bands, bands}) { world.render(); CHECK(world.reused() == expected); }
    // Setters that repeat the current values, as a scene does every frame, keep everything reused.
    world.set_camera();
    world.set_shadows();
    world.set_sprites();
    world.set_options();
    world.move(world.mover, {-3,2.2f,0}, .3f);
    OK(world.renderer->set_cast_shadows(world.caster, false, error));
    OK(world.renderer->set_mesh_uv_offset(world.scrolling, 0, 0, error));
    OK(world.renderer->set_ambient(sdk::default_ambient3d, error));
    world.render();
    CHECK(world.reused() == bands);
    // One small object moving costs only its own bands, on every frame it moves.
    for(unsigned i = 1; i <= 3; ++i) {
        world.move(world.mover, {-3 + float(i) * .1f,2.2f,0}, .3f);
        world.render();
        CHECK(world.reused() > 0 && world.reused() < bands);
    }
    world.render();
    world.render();
    CHECK(world.reused() == bands);
    // A moving camera never reuses.
    for(unsigned i = 1; i <= 4; ++i) {
        world.camera.position.x = float(i) * .01f;
        world.set_camera();
        world.render();
        CHECK(world.reused() == 0);
    }
}
void reuse_is_opt_in_and_can_be_switched() {
    World world(false);
    auto& error = world.error;
    const auto expected = world.render();
    for(unsigned i = 0; i < 5; ++i) { CHECK(world.render() == expected); CHECK(world.reused() == 0); }
    OK(world.renderer->set_band_reuse(true, error));
    world.settle();
    CHECK(world.render() == expected);
    OK(world.renderer->set_band_reuse(false, error));
    CHECK(world.render() == expected);
    CHECK(world.reused() == 0);
    OK(world.renderer->set_band_reuse(true, error));
    CHECK(world.render() == expected);
    CHECK(world.reused() == 0);
    // Cleared resources leave nothing behind for the next scene.
    world.settle();
    world.renderer->clear();
    world.instances.clear();
    world.billboards.clear();
    const auto empty = world.render();
    CHECK(std::all_of(empty.color.begin(), empty.color.end(), [&](uint16_t pixel) { return pixel == empty.color[0]; }));
}
void depth_capture_enabled_later_is_complete() {
    Image expected;
    { World world(false); expected = world.render(); }
    World world(true, false);
    auto& error = world.error;
    world.settle();
    OK(world.renderer->set_depth_capture(true, error));
    for(unsigned i = 0; i < 5; ++i) CHECK(world.render() == expected);
    CHECK(world.reused() == bands);
}
void reused_bands_reach_another_surface_with_padded_rows() {
    World world(true);
    auto& error = world.error;
    world.settle();
    const auto expected = world.render();
    constexpr size_t padding = 6;
    const size_t stride = size_t(world.width) + padding;
    Pixels storage(stride * size_t(world.height), 0xa55a);
    blit::Surface padded(reinterpret_cast<uint8_t*>(storage.data()), blit::PixelFormat::RGB565,
                         blit::Size(world.width, world.height));
    padded.row_stride = uint16_t(stride * 2);
    OK(world.renderer->render_scene(padded, world.instances.data(), world.instances.size(),
                                    world.billboards.data(), world.billboards.size(), error));
    CHECK(world.reused() == bands);
    for(size_t y = 0; y < size_t(world.height); ++y) {
        const auto row = storage.begin() + std::ptrdiff_t(y * stride);
        CHECK(std::equal(row, row + world.width, expected.color.begin() + std::ptrdiff_t(y * size_t(world.width))));
        CHECK(std::all_of(row + world.width, row + std::ptrdiff_t(stride), [](uint16_t value) { return value == 0xa55a; }));
    }
}
}

int main() {
    reuse_starts_on_the_third_identical_frame_and_stays_local();
    reuse_is_opt_in_and_can_be_switched();
    depth_capture_enabled_later_is_complete();
    reused_bands_reach_another_surface_with_padded_rows();
    every_change_matches_a_fresh_renderer();
    default_surroundings_draw_nothing();
    sky_pictures_have_one_use();
    random_changes_match_full_redraws();
    std::puts("Blit3D band reuse: unchanged bands are copied and no change leaves a stale pixel");
    return EXIT_SUCCESS;
}
