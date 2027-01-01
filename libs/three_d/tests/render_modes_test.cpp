#include "three_d.hpp"
#include "environment_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
[[noreturn]] void fail(const char* expression, int line) {
    std::fprintf(stderr, "render_modes_test.cpp:%d: assertion failed: %s\n", line, expression);
    std::exit(EXIT_FAILURE);
}
#define CHECK(expression) do { if(!(expression)) fail(#expression, __LINE__); } while(false)
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)
constexpr uint16_t rgb565(unsigned r, unsigned g, unsigned b) {
    return uint16_t((r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11));
}
constexpr std::array<sdk::Vertex3D, 4> quad{{
    {{-1,-1,0},{0,0,-1},0,1}, {{-1,1,0},{0,0,-1},0,0},
    {{1,1,0},{0,0,-1},1,0}, {{1,-1,0},{0,0,-1},1,1}
}};
constexpr std::array<uint32_t, 6> indices{{0,1,2, 0,2,3}};
constexpr std::array<uint16_t, 4> texels{{
    rgb565(255,0,0), rgb565(0,255,0), rgb565(0,0,255), rgb565(255,255,255)
}};
struct Frame {
    static constexpr size_t guards = 16;
    static constexpr uint16_t sentinel = 0xa55a;
    int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
    std::vector<uint16_t> storage;
    blit::Surface surface;
    Frame() : storage(size_t(width) * height + 2 * guards, sentinel),
              surface(reinterpret_cast<uint8_t*>(storage.data() + guards),
                      blit::PixelFormat::RGB565, blit::Size(width, height)) {}
    std::vector<uint16_t> capture(sdk::Renderer3D& renderer,
                                  const sdk::Instance3D* instances, size_t count) {
        sdk::Error3D error;
        OK(renderer.render_instances(surface, instances, count, error));
        CHECK(std::all_of(storage.begin(), storage.begin() + guards,
                          [](uint16_t p) { return p == sentinel; }));
        CHECK(std::all_of(storage.end() - guards, storage.end(),
                          [](uint16_t p) { return p == sentinel; }));
        return {storage.begin() + guards, storage.end() - guards};
    }
    std::vector<uint16_t> capture(sdk::Renderer3D& renderer, sdk::Instance3D instance) {
        return capture(renderer, &instance, 1);
    }
};
auto session(uint16_t max_meshes = 2) {
    sdk::Config3D config;
    config.max_meshes = max_meshes; config.max_textures = 2; config.max_instances = 4;
    config.max_billboards = 0; config.resource_budget_bytes = 8192;
    config.clear_color = {0,0,0};
    sdk::Error3D error;
    auto renderer = sdk::Renderer3D::create(config, error);
    CHECK(renderer); CHECK(error == sdk::Error3D::None);
    sdk::Camera3DValue camera;
    camera.far_plane = 30;
    OK(renderer->set_camera(camera, error));
    OK(renderer->set_directional_light({0,0,1}, {255,255,255}, .7f, error));
    return renderer;
}
sdk::Mesh3D mesh(sdk::Renderer3D& renderer) {
    sdk::Error3D error;
    auto result = renderer.create_mesh({quad.data(), quad.size(), indices.data(), indices.size()}, error);
    CHECK(result); CHECK(error == sdk::Error3D::None); return result;
}
sdk::Texture3D texture(sdk::Renderer3D& renderer) {
    sdk::Error3D error;
    auto result = renderer.create_texture({texels.data(), 2, 2}, error);
    CHECK(result); CHECK(error == sdk::Error3D::None); return result;
}
sdk::Instance3D instance(sdk::Renderer3D& renderer, sdk::Mesh3D geometry, sdk::Texture3D material = {}) {
    sdk::Error3D error;
    auto result = renderer.create_instance(geometry, material, error);
    CHECK(result); CHECK(error == sdk::Error3D::None); return result;
}
size_t covered(const std::vector<uint16_t>& image) {
    return size_t(std::count_if(image.begin(), image.end(), [](uint16_t p) { return p != 0; }));
}
void check_union(const std::vector<uint16_t>& a, const std::vector<uint16_t>& b,
                 const std::vector<uint16_t>& combined) {
    for(size_t i = 0; i < combined.size(); ++i) {
        CHECK(!(a[i] && b[i]));
        CHECK(combined[i] == (a[i] ? a[i] : b[i]));
    }
}
void lighting_and_transactional_options() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    // Distinct vertex normals make Gouraud visibly different from face lighting.
    auto vertices = quad;
    vertices[0].normal = {0,0,-1}; vertices[1].normal = {1,0,0};
    vertices[2].normal = {0,1,0}; vertices[3].normal = {0,0,-1};
    auto geometry = renderer->create_mesh({vertices.data(), vertices.size(), indices.data(), indices.size()}, error);
    CHECK(geometry); CHECK(error == sdk::Error3D::None);
    auto material = texture(*renderer);
    auto object = instance(*renderer, geometry);
    const sdk::Color3D tint{128,192,64};
    OK(renderer->set_material(object, {}, tint, error));
    const auto implicit_defaults = frame.capture(*renderer, object);
    OK(renderer->set_render_options(object, {}, error));
    CHECK(frame.capture(*renderer, object) == implicit_defaults);
    sdk::MeshRenderOptions3D options;
    options.lighting = sdk::LightingMode3D::Flat;
    OK(renderer->set_render_options(object, options, error));
    const auto flat = frame.capture(*renderer, object);
    CHECK(covered(flat) > 100); CHECK(flat != implicit_defaults);
    options.lighting = sdk::LightingMode3D::Unlit;
    OK(renderer->set_render_options(object, options, error));
    const auto unlit = frame.capture(*renderer, object);
    CHECK(unlit != flat); CHECK(unlit != implicit_defaults);
    for(auto pixel : unlit) CHECK(pixel == 0 || pixel == rgb565(tint.r,tint.g,tint.b));
    OK(renderer->set_directional_light({1,0,0}, {255,0,255}, 20, error));
    OK(renderer->set_point_light(0, {0,0,-2}, {0,255,0}, 10, 20, error));
    CHECK(frame.capture(*renderer, object) == unlit);
    OK(renderer->set_material(object, material, {255,255,255}, error));
    const auto unlit_texture = frame.capture(*renderer, object);
    CHECK(covered(unlit_texture) == covered(unlit));
    for(auto pixel : unlit_texture)
        CHECK(pixel == 0 || std::find(texels.begin(), texels.end(), pixel) != texels.end());
    OK(renderer->set_directional_light({0,1,0}, {0,0,255}, 0, error));
    OK(renderer->set_point_light(0, {0,0,-2}, {0,255,0}, 10, 0, error));
    CHECK(frame.capture(*renderer, object) == unlit_texture);
    OK(renderer->set_directional_light({0,0,1}, {255,255,255}, .7f, error));
    options.lighting = sdk::LightingMode3D::Flat;
    OK(renderer->set_render_options(object, options, error));
    const auto textured_flat = frame.capture(*renderer, object);
    options.lighting = sdk::LightingMode3D::Gouraud;
    OK(renderer->set_render_options(object, options, error));
    const auto textured_gouraud = frame.capture(*renderer, object);
    CHECK(textured_flat != textured_gouraud);
    CHECK(textured_flat != unlit_texture && textured_gouraud != unlit_texture);
    options.lighting = sdk::LightingMode3D::Unlit;
    OK(renderer->set_render_options(object, options, error));
    CHECK(frame.capture(*renderer, object) == unlit_texture);

    // Invalid members cannot partially commit another valid member (including culling).
    auto invalid = options;
    invalid.lighting = static_cast<sdk::LightingMode3D>(3);
    invalid.texture_mapping = sdk::TextureMapping3D::Affine; invalid.double_sided = false;
    CHECK(!renderer->set_render_options(object, invalid, error));
    CHECK(error == sdk::Error3D::InvalidRenderOptions);
    CHECK(frame.capture(*renderer, object) == unlit_texture);
    invalid = options;
    invalid.lighting = sdk::LightingMode3D::Flat;
    invalid.texture_mapping = static_cast<sdk::TextureMapping3D>(0xffffffffu);
    CHECK(!renderer->set_render_options(object, invalid, error));
    CHECK(error == sdk::Error3D::InvalidRenderOptions);
    CHECK(frame.capture(*renderer, object) == unlit_texture);
    auto foreign = object; ++foreign.value.owner;
    CHECK(!renderer->set_render_options(foreign, options, error));
    CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(frame.capture(*renderer, object) == unlit_texture);
    OK(renderer->destroy(object, error));
    CHECK(!renderer->set_render_options(object, options, error));
    CHECK(error == sdk::Error3D::InvalidHandle);
}
void independent_shared_mesh_and_culling() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    auto geometry = mesh(*renderer);
    auto material = texture(*renderer);
    std::array<sdk::Instance3D, 2> objects{{instance(*renderer, geometry, material), instance(*renderer, geometry, material)}};
    sdk::Transform3DValue left, right;
    left.position.x = -1.25f; right.position.x = 1.25f;
    left.scale = right.scale = {.8f,.8f,.8f};
    OK(renderer->set_transform(objects[0], left, error));
    OK(renderer->set_transform(objects[1], right, error));
    sdk::MeshRenderOptions3D options;
    options.lighting = sdk::LightingMode3D::Unlit;
    options.texture_mapping = sdk::TextureMapping3D::Affine;
    OK(renderer->set_render_options(objects[0], options, error));
    auto a = frame.capture(*renderer, objects[0]);
    auto b = frame.capture(*renderer, objects[1]);
    CHECK(covered(a) > 100 && covered(b) > 100);
    check_union(a, b, frame.capture(*renderer, objects.data(), objects.size()));
    // Changing one shared-mesh instance never mutates the other's shading/material.
    options.lighting = sdk::LightingMode3D::Flat;
    OK(renderer->set_render_options(objects[0], options, error));
    CHECK(frame.capture(*renderer, objects[1]) == b);
    CHECK(frame.capture(*renderer, objects[0]) != a);

    left.rotation_y = right.rotation_y = 1; left.rotation_w = right.rotation_w = 0;
    OK(renderer->set_transform(objects[0], left, error));
    OK(renderer->set_transform(objects[1], right, error));
    options.lighting = sdk::LightingMode3D::Unlit; options.double_sided = true;
    OK(renderer->set_render_options(objects[0], options, error));
    OK(renderer->set_render_options(objects[1], options, error));
    a = frame.capture(*renderer, objects[0]); b = frame.capture(*renderer, objects[1]);
    CHECK(covered(a) > 100 && covered(b) > 100);
    options.double_sided = false;
    OK(renderer->set_render_options(objects[0], options, error));
    CHECK(covered(frame.capture(*renderer, objects[0])) == 0);
    CHECK(frame.capture(*renderer, objects[1]) == b);
    CHECK(frame.capture(*renderer, objects.data(), objects.size()) == b);
    left.rotation_y = 0; left.rotation_w = 1;
    OK(renderer->set_transform(objects[0], left, error));
    CHECK(covered(frame.capture(*renderer, objects[0])) > 100);
    options.double_sided = true;
    OK(renderer->set_render_options(objects[0], options, error));
    for(int repeat = 0; repeat < 4; ++repeat) {
        a = frame.capture(*renderer, objects[0]);
        check_union(a, b, frame.capture(*renderer, objects.data(), objects.size()));
    }
}
void affine_and_perspective_reference_fixture() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    // At 90 degrees and aspect 1 these project to (.9,.9), (.9,.1), (.1,.9).
    // The third vertex has four times the depth: screen-linear UV and UV/w differ.
    const std::array<sdk::Vertex3D, 3> vertices{{
        {{-.8f,-.8f,1},{0,0,-1},0,1},
        {{-.8f,.8f,1},{0,0,-1},0,0},
        {{3.2f,-3.2f,4},{0,0,-1},1,1}
    }};
    const std::array<uint32_t, 3> triangle{{0,1,2}};
    auto geometry = renderer->create_mesh({vertices.data(), vertices.size(), triangle.data(), triangle.size()}, error);
    CHECK(geometry); CHECK(error == sdk::Error3D::None);
    auto material = texture(*renderer);
    auto object = instance(*renderer, geometry, material);
    sdk::Camera3DValue camera;
    camera.position = {0,0,0}; camera.target = {0,0,1};
    camera.fov_degrees = 90; camera.aspect_ratio = 1; camera.far_plane = 20;
    OK(renderer->set_camera(camera, error));
    sdk::MeshRenderOptions3D options;
    options.lighting = sdk::LightingMode3D::Unlit;
    OK(renderer->set_render_options(object, options, error));
    const auto perspective = frame.capture(*renderer, object);
    options.texture_mapping = sdk::TextureMapping3D::Affine;
    OK(renderer->set_render_options(object, options, error));
    const auto affine = frame.capture(*renderer, object);
    CHECK(covered(affine) > 100); CHECK(affine != perspective);
    size_t samples = 0, different_reference = 0;
    for(int y = 0; y < frame.height; ++y) for(int x = 0; x < frame.width; ++x) {
        const double sx = (x + .5) / frame.width, sy = (y + .5) / frame.height;
        const double b1 = (.9 - sy) / .8, b2 = (.9 - sx) / .8;
        const double b0 = 1 - b1 - b2;
        if(std::min({b0,b1,b2}) < .12) continue;
        const double affine_u = b2, affine_v = b0 + b2;
        const double q = b0 + b1 + b2 / 4;
        const double perspective_u = (b2 / 4) / q;
        const double perspective_v = (b0 + b2 / 4) / q;
        // Stay clear of texel thresholds in the independent analytic reference.
        if(std::min({std::fabs(affine_u-.5), std::fabs(affine_v-.5),
                     std::fabs(perspective_u-.5), std::fabs(perspective_v-.5)}) < .12) continue;
        const auto expected = [](double u, double v) { return texels[(v >= .5 ? 2u : 0u) + (u >= .5 ? 1u : 0u)]; };
        const size_t pixel = size_t(y) * frame.width + x;
        CHECK(affine[pixel] == expected(affine_u,affine_v));
        CHECK(perspective[pixel] == expected(perspective_u,perspective_v));
        ++samples;
        different_reference += expected(affine_u,affine_v) != expected(perspective_u,perspective_v);
    }
    CHECK(samples > 10); CHECK(different_reference > 10);
    for(size_t i = 0; i < affine.size(); ++i) CHECK((affine[i] != 0) == (perspective[i] != 0));
    options.texture_mapping = sdk::TextureMapping3D::Perspective;
    OK(renderer->set_render_options(object, options, error));
    CHECK(frame.capture(*renderer, object) == perspective);
    options.texture_mapping = static_cast<sdk::TextureMapping3D>(2);
    CHECK(!renderer->set_render_options(object, options, error));
    CHECK(error == sdk::Error3D::InvalidRenderOptions);
    CHECK(frame.capture(*renderer, object) == perspective);

    // Near-clipped affine triangles use the same clipped geometry/depth, not a separate rasterizer.
    camera.near_plane = 2;
    OK(renderer->set_camera(camera, error));
    const auto clipped_perspective = frame.capture(*renderer, object);
    options.texture_mapping = sdk::TextureMapping3D::Affine;
    OK(renderer->set_render_options(object, options, error));
    const auto clipped_affine = frame.capture(*renderer, object);
    CHECK(covered(clipped_affine) > 10);
    for(size_t i = 0; i < clipped_affine.size(); ++i)
        CHECK((clipped_affine[i] != 0) == (clipped_perspective[i] != 0));
    size_t clipped_samples = 0;
    for(int y = 0; y < frame.height; ++y) for(int x = 0; x < frame.width; ++x) {
        const size_t pixel = size_t(y) * frame.width + x;
        if(!clipped_perspective[pixel]) continue;
        const double sx = (x + .5) / frame.width, sy = (y + .5) / frame.height;
        const double b1 = (.9 - sy) / .8, b2 = (.9 - sx) / .8;
        const double b0 = 1 - b1 - b2, q = b0 + b1 + b2 / 4;
        if(std::min({b0,b1,b2}) < .02) continue;
        const double u = (b2 / 4) / q, v = (b0 + b2 / 4) / q;
        if(std::min(std::fabs(u-.5), std::fabs(v-.5)) < .001) continue;
        CHECK(clipped_perspective[pixel] == texels[(v >= .5 ? 2u : 0u) + (u >= .5 ? 1u : 0u)]);
        ++clipped_samples;
    }
    CHECK(clipped_samples > 10);
    options.filter = sdk::TextureFilter3D::PixelArt;
    OK(renderer->set_render_options(object, options, error));
    const auto clipped_filtered_affine = frame.capture(*renderer, object);
    options.texture_mapping = sdk::TextureMapping3D::Perspective;
    OK(renderer->set_render_options(object, options, error));
    const auto clipped_filtered_perspective = frame.capture(*renderer, object);
    for(size_t i=0;i<clipped_affine.size();++i) {
        CHECK(bool(clipped_filtered_affine[i]) == bool(clipped_affine[i]));
        CHECK(bool(clipped_filtered_perspective[i]) == bool(clipped_perspective[i]));
    }
}
void mesh_filter_alignment_motion_depth_and_independence() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    auto geometry = mesh(*renderer);
    auto material = texture(*renderer);
    const auto object = instance(*renderer, geometry, material);
    const auto sibling = instance(*renderer, geometry, material);
    const auto probe = instance(*renderer, geometry);
    sdk::Camera3DValue camera;
    camera.position = {0,0,4}; camera.target = {0,0,0};
    camera.fov_degrees = 90; camera.near_plane = .1f; camera.far_plane = 20;
    OK(renderer->set_camera(camera, error));
    sdk::Transform3DValue pose;
    // Exactly 16 screen pixels across, i.e. eight destination pixels per texel.
    const float scale = 64.f / float(frame.height);
    pose.scale = {scale,scale,scale};
    OK(renderer->set_transform(object, pose, error));
    auto sibling_pose = pose;
    sibling_pose.position.x = -20.f / float(frame.height);
    OK(renderer->set_transform(sibling, sibling_pose, error));
    sdk::MeshRenderOptions3D options;
    options.lighting = sdk::LightingMode3D::Unlit;
    OK(renderer->set_render_options(sibling, options, error));
    const auto sibling_nearest = frame.capture(*renderer, sibling);
    const sdk::Color3D probe_tint{96,160,224};
    OK(renderer->set_material(probe, {}, probe_tint, error));
    OK(renderer->set_render_options(probe, options, error));
    const std::array<sdk::Instance3D,2> together{{object,probe}};
    for(auto mapping : {sdk::TextureMapping3D::Perspective, sdk::TextureMapping3D::Affine}) {
        options.texture_mapping = mapping;
        options.filter = sdk::TextureFilter3D::Nearest;
        OK(renderer->set_transform(object, pose, error));
        OK(renderer->set_render_options(object, options, error));
        const auto aligned_nearest = frame.capture(*renderer, object);
        CHECK(covered(aligned_nearest) >= 200);
        options.filter = sdk::TextureFilter3D::PixelArt;
        OK(renderer->set_render_options(object, options, error));
        CHECK(frame.capture(*renderer, object) == aligned_nearest);
        auto moving = pose;
        // Half a destination pixel.
        moving.position.x = 4.f / float(frame.height);
        OK(renderer->set_transform(object, moving, error));
        const auto filtered = frame.capture(*renderer, object);
        size_t blended = 0;
        for(auto pixel : filtered)
            blended += pixel && std::find(texels.begin(),texels.end(),pixel) == texels.end();
        CHECK(blended >= 8);
        // A shared mesh/texture never carries one instance's filter mode.
        CHECK(frame.capture(*renderer, sibling) == sibling_nearest);

        // Invalid filter values cannot partially apply lighting, mapping or culling.
        auto invalid = options;
        invalid.filter = static_cast<sdk::TextureFilter3D>(0xffffffffu);
        invalid.lighting = sdk::LightingMode3D::Flat;
        invalid.texture_mapping = mapping == sdk::TextureMapping3D::Affine ?
            sdk::TextureMapping3D::Perspective : sdk::TextureMapping3D::Affine;
        invalid.double_sided = false;
        CHECK(!renderer->set_render_options(object, invalid, error));
        CHECK(error == sdk::Error3D::InvalidRenderOptions);
        CHECK(frame.capture(*renderer, object) == filtered);
        options.filter = sdk::TextureFilter3D::Nearest;
        OK(renderer->set_render_options(object, options, error));
        const auto nearest = frame.capture(*renderer, object);
        CHECK(nearest != filtered);
        for(size_t i=0;i<nearest.size();++i) CHECK(bool(nearest[i]) == bool(filtered[i]));

        // Probe both sides of the plane's depth, with overlapping coverage.
        // Comparing the probe's visible pixels catches colour-independent depth changes.
        for(float depth : {-.1f,.1f}) {
            auto probe_pose = pose;
            probe_pose.position = {scale*.5f,0,depth};
            OK(renderer->set_transform(probe, probe_pose, error));
            const auto nearest_depth = frame.capture(*renderer, together.data(), together.size());
            options.filter = sdk::TextureFilter3D::PixelArt;
            OK(renderer->set_render_options(object, options, error));
            const auto filtered_depth = frame.capture(*renderer, together.data(), together.size());
            size_t visible_probe = 0;
            for(size_t i=0;i<nearest_depth.size();++i) {
                const bool expected = nearest_depth[i] == rgb565(probe_tint.r,probe_tint.g,probe_tint.b);
                CHECK(expected == (filtered_depth[i] == rgb565(probe_tint.r,probe_tint.g,probe_tint.b)));
                CHECK(bool(nearest_depth[i]) == bool(filtered_depth[i]));
                visible_probe += expected;
            }
            CHECK(visible_probe > 10);
            options.filter = sdk::TextureFilter3D::Nearest;
            OK(renderer->set_render_options(object, options, error));
        }
    }
}

void moving_plane_bounded_temporal_reference() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    // A genuinely oblique plane, with constant V and alternating opaque stripes.
    // Its exact ray/plane intersection gives an independent subpixel area reference.
    const std::array<sdk::Vertex3D,4> vertices{{
        {{-2,-2,2.7f},{0,0,-1},0,.5f}, {{-2,2,2.7f},{0,0,-1},0,.5f},
        {{2,2,5.3f},{0,0,-1},1,.5f}, {{2,-2,5.3f},{0,0,-1},1,.5f}
    }};
    auto geometry = renderer->create_mesh({vertices.data(),vertices.size(),indices.data(),indices.size()},error);
    CHECK(geometry); CHECK(error == sdk::Error3D::None);
    std::array<uint16_t,8> stripes;
    for(size_t i=0;i<stripes.size();++i) stripes[i] = i&1 ? rgb565(0,0,255) : rgb565(255,0,0);
    auto material = renderer->create_texture({stripes.data(),8,1},error);
    CHECK(material); CHECK(error == sdk::Error3D::None);
    const auto object = instance(*renderer,geometry,material);
    sdk::Camera3DValue camera;
    camera.position = {0,0,0}; camera.target = {0,0,1};
    camera.fov_degrees = 90; camera.aspect_ratio = 1; camera.far_plane = 20;
    sdk::MeshRenderOptions3D options;
    options.lighting = sdk::LightingMode3D::Unlit;
    options.filter = sdk::TextureFilter3D::PixelArt;
    for(auto mapping : {sdk::TextureMapping3D::Perspective,sdk::TextureMapping3D::Affine}) {
        options.texture_mapping = mapping;
        OK(renderer->set_render_options(object,options,error));
        std::vector<uint16_t> previous;
        size_t partial_samples = 0, reference_samples = 0;
        unsigned long total_error = 0;
        for(int tick=0;tick<=16;++tick) {
            const float camera_x = float(tick-8) / float(frame.width);
            camera.position.x = camera.target.x = camera_x;
            OK(renderer->set_camera(camera,error));
            const auto image = frame.capture(*renderer,object);
            const double left = (.5 - (-2.-double(camera_x))/(2.*2.7))*frame.width;
            const double right = (.5 - (2.-double(camera_x))/(2.*5.3))*frame.width;
            for(int x=frame.width*36/100;x<frame.width*64/100;++x) {
                // Fixed 64-tap screen-space integration, not the implementation's
                // axis weights, finite differences, or 16-pixel chunk UVs.
                int red_samples = 0;
                for(int tap=0;tap<64;++tap) {
                    const double sx = double(x)+(double(tap)+.5)/64.;
                    const double ray = 1.-2.*sx/frame.width;
                    const double world_x = (double(camera_x)+4.*ray)/(1.-.65*ray);
                    const double u = mapping == sdk::TextureMapping3D::Perspective ?
                        2.*world_x+4. : 8.*(sx-left)/(right-left);
                    red_samples += (int(std::floor(u))&1) == 0;
                }
                const int expected_red = (31*red_samples+32)/64;
                const int expected_blue = (31*(64-red_samples)+32)/64;
                for(int y : {frame.height/3,frame.height/2,frame.height*2/3}) {
                    const size_t index = size_t(y)*frame.width+x;
                    const uint16_t pixel = image[index];
                    const int red = pixel&31, blue = (pixel>>11)&31;
                    CHECK((pixel&0x07e0u) == 0);
                    CHECK(std::abs(red-expected_red) <= 3);
                    CHECK(std::abs(blue-expected_blue) <= 3);
                    total_error += unsigned(std::abs(red-expected_red)+std::abs(blue-expected_blue));
                    ++reference_samples;
                    partial_samples += expected_red >= 3 && expected_red <= 28;
                    if(!previous.empty()) {
                        CHECK(std::abs(red-int(previous[index]&31)) <= 8);
                        CHECK(std::abs(blue-int((previous[index]>>11)&31)) <= 8);
                    }
                }
            }
            previous = image;
        }
        CHECK(partial_samples >= 12);
        // Mean summed RGB565 error < one channel unit.
        CHECK(total_error < reference_samples);
    }
}

void one_axis_textures_repeat_with_frame_reference() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    auto vertices = quad;
    for(auto& vertex : vertices) {
        vertex.u = vertex.u*3.f-1.f;
        vertex.v = vertex.v*3.f-1.f;
    }
    auto geometry = renderer->create_mesh({vertices.data(),vertices.size(),indices.data(),indices.size()},error);
    CHECK(geometry); CHECK(error == sdk::Error3D::None);
    std::array<uint16_t,8> stripes;
    for(size_t i=0;i<stripes.size();++i) stripes[i] = i&1 ? rgb565(0,0,255) : rgb565(255,0,0);
    const auto horizontal = renderer->create_texture({stripes.data(),8,1},error);
    CHECK(horizontal); CHECK(error == sdk::Error3D::None);
    const auto vertical = renderer->create_texture({stripes.data(),1,8},error);
    CHECK(vertical); CHECK(error == sdk::Error3D::None);
    const auto object = instance(*renderer,geometry,horizontal);
    sdk::Camera3DValue camera;
    camera.position = {0,0,4}; camera.target = {0,0,0};
    camera.fov_degrees = 90; camera.near_plane = .1f; camera.far_plane = 20;
    OK(renderer->set_camera(camera,error));
    sdk::Transform3DValue pose;
    // 32 screen pixels across.
    const float scale = 128.f/float(frame.height);
    pose.scale = {scale,scale,scale};
    pose.position = {4.f/float(frame.height),-4.f/float(frame.height),0};
    OK(renderer->set_transform(object,pose,error));
    sdk::MeshRenderOptions3D options;
    options.lighting = sdk::LightingMode3D::Unlit;
    for(bool horizontal_stripes : {true,false}) {
        OK(renderer->set_material(object,horizontal_stripes ? horizontal : vertical,{255,255,255},error));
        for(auto mapping : {sdk::TextureMapping3D::Perspective,sdk::TextureMapping3D::Affine}) {
            options.texture_mapping = mapping;
            for(auto filter : {sdk::TextureFilter3D::Nearest,sdk::TextureFilter3D::PixelArt}) {
                options.filter = filter;
                OK(renderer->set_render_options(object,options,error));
                const auto image = frame.capture(*renderer,object);
                for(int y=frame.height/2-14;y<frame.height/2+14;++y)
                    for(int x=frame.width/2-14;x<frame.width/2+14;++x) {
                        const double coordinate = horizontal_stripes ? double(x) : double(y);
                        const double origin = double(horizontal_stripes ? frame.width : frame.height)*.5-16.+.5;
                        const double u = (coordinate+.5-origin)*.75-8.;
                        const auto pixel = image[size_t(y)*frame.width+x];
                        if(filter == sdk::TextureFilter3D::Nearest) {
                            // Exclude exact boundaries: the native fixed UV path
                            // deliberately retains its existing rounding convention.
                            if(std::fabs(u-std::round(u)) < .06) continue;
                            CHECK(pixel == stripes[unsigned(int(std::floor(u)))&7u]);
                        } else {
                            int red_samples = 0;
                            for(int tap=0;tap<64;++tap) {
                                const double source = (coordinate+(double(tap)+.5)/64.-origin)*.75-8.;
                                red_samples += (int(std::floor(source))&1) == 0;
                            }
                            CHECK((pixel&0x07e0u) == 0);
                            CHECK(std::abs(int(pixel&31)-(31*red_samples+32)/64) <= 2);
                            CHECK(std::abs(int((pixel>>11)&31)-(31*(64-red_samples)+32)/64) <= 2);
                        }
                    }
            }
        }
    }
}
unsigned red5(uint16_t pixel) { return pixel & 31u; }
unsigned green6(uint16_t pixel) { return (pixel >> 5) & 63u; }
unsigned blue5(uint16_t pixel) { return pixel >> 11; }
bool near565(uint16_t a, uint16_t b) {
    return std::abs(int(red5(a)) - int(red5(b))) <= 1 && std::abs(int(green6(a)) - int(green6(b))) <= 1 &&
           std::abs(int(blue5(a)) - int(blue5(b))) <= 1;
}
// Unlit output of a white instance: Pip3D rounds each channel to the nearest RGB565 level.
uint16_t unlit565(sdk::Color3D c) {
    const auto level = [](unsigned value, unsigned maximum) { return unsigned(value / 255.0 * maximum + .5); };
    return uint16_t(level(c.r, 31) | (level(c.g, 63) << 5) | (level(c.b, 31) << 11));
}
void vertex_colors_blend_on_smooth_and_average_on_flat() {
    auto renderer = session(3);
    Frame frame;
    sdk::Error3D error;
    const auto colored = [&](const sdk::Color3D* colors) {
        auto result = renderer->create_mesh({quad.data(), quad.size(), indices.data(), indices.size(), colors}, error);
        CHECK(result); CHECK(error == sdk::Error3D::None); return result;
    };
    const auto set = [&](sdk::Instance3D object, sdk::LightingMode3D lighting, sdk::Texture3D material, sdk::Color3D tint) {
        sdk::MeshRenderOptions3D options;
        options.lighting = lighting;
        OK(renderer->set_render_options(object, options, error));
        OK(renderer->set_material(object, material, tint, error));
    };

    // A colour stream costs three bytes per face corner; meshes without one cost nothing extra.
    auto plain = instance(*renderer, mesh(*renderer));
    const auto plain_bytes = renderer->stats().resource_bytes;
    const std::array<sdk::Color3D, 4> white{};
    auto whitened = instance(*renderer, colored(white.data()));
    CHECK(renderer->stats().resource_bytes == 2 * plain_bytes + indices.size() * 3);

    // White corners multiply by exactly one, so every mode stays bit-identical to the uncoloured mesh.
    auto material = texture(*renderer);
    for(const bool textured : {false, true}) {
        for(const auto lighting : {sdk::LightingMode3D::Unlit, sdk::LightingMode3D::Flat, sdk::LightingMode3D::Gouraud}) {
            set(plain, lighting, textured ? material : sdk::Texture3D{}, {128,192,64});
            set(whitened, lighting, textured ? material : sdk::Texture3D{}, {128,192,64});
            const auto expected = frame.capture(*renderer, plain);
            CHECK(covered(expected) > 100);
            CHECK(frame.capture(*renderer, whitened) == expected);
        }
    }

    // Red on the x=-1 edge, blue on the x=+1 edge. Smooth (Gouraud) shading blends across each row.
    // A grazing light: bright diffuse without the white specular highlight that would wash both colours out.
    OK(renderer->set_directional_light({0,-1,.18f}, {255,255,255}, 4, error));
    const std::array<sdk::Color3D, 4> gradient{{{255,0,0}, {255,0,0}, {0,0,255}, {0,0,255}}};
    auto blend = instance(*renderer, colored(gradient.data()));
    set(blend, sdk::LightingMode3D::Gouraud, {}, {255,255,255});
    const auto smooth = frame.capture(*renderer, blend);
    const int row = frame.height / 2;
    const auto at = [&](const std::vector<uint16_t>& image, int x) { return image[size_t(row) * frame.width + x]; };
    int first = -1, last = -1;
    for(int x = 0; x < frame.width; ++x) if(at(smooth, x)) { if(first < 0) first = x; last = x; }
    CHECK(first >= 0 && last - first > 20);
    const uint16_t left = at(smooth, first), right = at(smooth, last), middle = at(smooth, (first + last) / 2);
    // The camera looks down +z, so world x=-1 (red) is on the right of the image.
    CHECK(red5(right) > blue5(right) + 10 && blue5(left) > red5(left) + 10);
    CHECK(green6(left) == 0 && green6(middle) == 0 && green6(right) == 0);
    CHECK(red5(middle) > red5(left) && red5(middle) < red5(right));
    CHECK(blue5(middle) > blue5(right) && blue5(middle) < blue5(left));
    CHECK(std::abs(int(red5(middle)) - int(blue5(middle))) <= 1);
    // Ordered dithering may step a channel back by one level between neighbours, depending on where the
    // gradient lands on the pattern at each render size. A real blend still rises overall and never
    // falls more than one level below its best so far.
    CHECK(red5(right) > red5(left) + 10 && blue5(left) > blue5(right) + 10);
    int most_red = red5(left), least_blue = blue5(left);
    for(int x = first + 1; x <= last; ++x) {
        const int red = red5(at(smooth, x)), blue = blue5(at(smooth, x));
        CHECK(red >= most_red - 1 && blue <= least_blue + 1);
        most_red = std::max(most_red, red);
        least_blue = std::min(least_blue, blue);
    }

    // Flat paths use each face's corner average: (170,0,85) for face 0,1,2 and (85,0,170) for face 0,2,3.
    const sdk::Color3D face_a{170,0,85}, face_b{85,0,170};
    set(blend, sdk::LightingMode3D::Unlit, {}, {255,255,255});
    const auto unlit = frame.capture(*renderer, blend);
    size_t a_count = 0, b_count = 0;
    for(auto pixel : unlit) {
        CHECK(pixel == 0 || pixel == unlit565(face_a) || pixel == unlit565(face_b));
        a_count += pixel == unlit565(face_a); b_count += pixel == unlit565(face_b);
    }
    CHECK(a_count > 50 && b_count > 50);
    set(blend, sdk::LightingMode3D::Flat, {}, {255,255,255});
    const auto flat = frame.capture(*renderer, blend);
    // Uncoloured references tinted with each average; tint quantization allows one level per channel.
    set(plain, sdk::LightingMode3D::Flat, {}, face_a);
    const auto plain_a = frame.capture(*renderer, plain);
    set(plain, sdk::LightingMode3D::Flat, {}, face_b);
    const auto plain_b = frame.capture(*renderer, plain);
    a_count = b_count = 0;
    for(size_t i = 0; i < flat.size(); ++i) {
        CHECK(bool(flat[i]) == bool(plain_a[i]));
        if(!flat[i]) continue;
        if(near565(flat[i], plain_a[i])) ++a_count;
        else if(near565(flat[i], plain_b[i])) ++b_count;
        else CHECK(false);
    }
    CHECK(a_count > 50 && b_count > 50);
}
// Ignoring vertex colours draws exactly the uncoloured mesh, per instance of one shared mesh.
void vertex_color_toggle_draws_white_per_instance() {
    auto renderer = session(2);
    Frame frame;
    sdk::Error3D error;
    const std::array<sdk::Color3D, 4> red{{{255,0,0}, {255,0,0}, {255,0,0}, {255,0,0}}};
    auto colored = renderer->create_mesh({quad.data(), quad.size(), indices.data(), indices.size(), red.data()}, error);
    CHECK(colored);
    auto plain = instance(*renderer, mesh(*renderer));
    auto first = instance(*renderer, colored), second = instance(*renderer, colored);
    sdk::MeshRenderOptions3D options;
    options.lighting = sdk::LightingMode3D::Unlit;
    for(auto object : {plain, first, second}) OK(renderer->set_render_options(object, options, error));
    const auto white = frame.capture(*renderer, plain);
    CHECK(covered(white) > 100);
    const auto coloured = frame.capture(*renderer, first);
    CHECK(coloured != white);
    for(auto pixel : coloured) CHECK(pixel == 0 || pixel == unlit565({255,0,0}));
    options.vertex_colors = false;
    OK(renderer->set_render_options(first, options, error));
    CHECK(frame.capture(*renderer, first) == white);
    CHECK(frame.capture(*renderer, second) == coloured);
    options.vertex_colors = true;
    OK(renderer->set_render_options(first, options, error));
    CHECK(frame.capture(*renderer, first) == coloured);
}
// The ambient level brightens lit faces, leaves unlit ones alone, and rejects values outside 0 to 2.
void ambient_level_scales_lit_faces() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    auto object = instance(*renderer, mesh(*renderer));
    const auto sum = [](const std::vector<uint16_t>& image) {
        uint64_t total = 0;
        for(auto pixel : image) total += red5(pixel) + green6(pixel) + blue5(pixel);
        return total;
    };
    const auto standard = frame.capture(*renderer, object);
    OK(renderer->set_ambient(.1f, error));
    const auto dim = sum(frame.capture(*renderer, object));
    OK(renderer->set_ambient(1.5f, error));
    const auto bright = sum(frame.capture(*renderer, object));
    CHECK(dim < sum(standard) && sum(standard) < bright);
    CHECK(!renderer->set_ambient(2.5f, error) && error == sdk::Error3D::InvalidLight);
    CHECK(!renderer->set_ambient(-1, error) && error == sdk::Error3D::InvalidLight);
    CHECK(sum(frame.capture(*renderer, object)) == bright);
    OK(renderer->set_ambient(sdk::default_ambient3d, error));
    CHECK(frame.capture(*renderer, object) == standard);
    sdk::MeshRenderOptions3D unlit;
    unlit.lighting = sdk::LightingMode3D::Unlit;
    OK(renderer->set_render_options(object, unlit, error));
    const auto flat = frame.capture(*renderer, object);
    OK(renderer->set_ambient(.1f, error));
    CHECK(frame.capture(*renderer, object) == flat);
}

}
// Fog is a pass over finished pixels, so a mesh it does not reach must keep the exact pixels it had.
void fog_leaves_near_meshes_alone_and_can_skip_hidden_ones() {
    auto renderer = session();
    const auto geometry = mesh(*renderer);
    const sdk::Instance3D items[] = {instance(*renderer, geometry, texture(*renderer)), instance(*renderer, geometry)};
    sdk::Error3D error;
    sdk::Transform3DValue pose;
    pose.position = {0,0,20};
    pose.scale = {8,8,8};
    OK(renderer->set_transform(items[1], pose, error));
    OK(renderer->prepare_environment(error));
    OK(renderer->set_depth_capture(true, error));
    Frame frame;
    const auto clear = frame.capture(*renderer, items[0]);
    sdk::Environment3DValue around;
    around.fog.enabled = true;
    around.fog.start = 7;
    around.fog.end = 8;
    around.fog.color = {0,0,0};
    OK(renderer->set_environment(around, error));
    CHECK(frame.capture(*renderer, items[0]) == clear);
    around.fog.color = {120,130,140};
    OK(renderer->set_environment(around, error));
    const auto foggy = frame.capture(*renderer, items, 2);
    CHECK(foggy != clear);
    const auto drawn = [&] { return std::count_if(renderer->depth_capture(), renderer->depth_capture() + foggy.size(), [](uint16_t depth) { return depth != 0; }); };
    const auto all = drawn();
    around.fog.skip_hidden = true;
    OK(renderer->set_environment(around, error));
    CHECK(frame.capture(*renderer, items, 2) == foggy);
    CHECK(drawn() > 0 && drawn() < all);
}

int main() {
    lighting_and_transactional_options();
    independent_shared_mesh_and_culling();
    affine_and_perspective_reference_fixture();
    mesh_filter_alignment_motion_depth_and_independence();
    moving_plane_bounded_temporal_reference();
    one_axis_textures_repeat_with_frame_reference();
    vertex_colors_blend_on_smooth_and_average_on_flat();
    vertex_color_toggle_draws_white_per_instance();
    ambient_level_scales_lit_faces();
    fog_leaves_near_meshes_alone_and_can_skip_hidden_ones();
    std::puts("Blit3D render modes: passed");
}
