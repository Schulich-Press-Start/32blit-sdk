#include "three_d.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "billboard_math.hpp"
#include "vec3d_math.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <vector>

// Count ordinary STL/object allocations without vendor headers or HAL linkage.
// Native caches use the SDK platform allocator and are prepared at creation.
static volatile size_t &heap_allocations = test_support::allocations;
namespace {
#define OK(expression) do { CHECK(expression); CHECK(error == sdk::Error3D::None); } while(false)

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    // The SDK's RGB565 stores red in bits 0..4, not the vendor's red-high order.
    return uint16_t((r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11));
}
constexpr std::array<sdk::Vertex3D, 4> quad_vertices{{
    {{-1,-1,0},{0,0,-1},0,1}, {{-1,1,0},{0,0,-1},0,0},
    {{1,1,0},{0,0,-1},1,0}, {{1,-1,0},{0,0,-1},1,1}
}};
constexpr std::array<uint32_t, 6> quad_indices{{0,1,2, 0,2,3}};
sdk::Mesh3DView quad_view() {
    return {quad_vertices.data(), quad_vertices.size(), quad_indices.data(), quad_indices.size()};
}
sdk::Config3D small_config() {
    sdk::Config3D result;
    result.max_meshes = 4;
    result.max_textures = 4;
    result.max_instances = 8;
    result.resource_budget_bytes = 4096;
    result.clear_color = {0,0,0};
    return result;
}
std::unique_ptr<sdk::Renderer3D> session(const sdk::Config3D& config = small_config()) {
    sdk::Error3D error = sdk::Error3D::InvalidConfig;
    auto result = sdk::Renderer3D::create(config, error);
    CHECK(result);
    CHECK(error == sdk::Error3D::None);
    return result;
}
void same_stats(const sdk::Stats3D& a, const sdk::Stats3D& b) {
    CHECK(a.resource_bytes == b.resource_bytes);
    CHECK(a.meshes == b.meshes);
    CHECK(a.textures == b.textures);
    CHECK(a.instances == b.instances);
    CHECK(a.billboards == b.billboards);
    CHECK(a.submitted_triangles == b.submitted_triangles);
}

// Guard both ends of the caller's actual Surface buffer. Test dimensions are
// bounded independently of renderer metadata so a broken configuration cannot
// cause a large allocation in this process.
struct Frame {
    static constexpr uint16_t guard = 0xa55a;
    static constexpr size_t guard_words = 16;
    int width, height;
    std::vector<uint16_t> storage;
    blit::Surface surface;
    Frame() : width(sdk::Renderer3D::render_width()), height(sdk::Renderer3D::render_height()),
              storage(checked_pixels(width, height) + 2 * guard_words, guard),
              surface(reinterpret_cast<uint8_t*>(storage.data() + guard_words),
                      blit::PixelFormat::RGB565, blit::Size(width, height)) {}
    // The screen is the 3D size times the output scale; the render frame is that size plus any guard
    // band: G columns and 3G/4 rows a side, G 0, 16 or 32.
    static size_t checked_pixels(int w, int h) {
        const int sw = sdk::Renderer3D::screen_width(), sh = sdk::Renderer3D::screen_height();
        CHECK((sw == 160 && sh == 120) || (sw == 320 && sh == 240) ||
              (sw == 480 && sh == 272) || (sw == 640 && sh == 480));
        const int scale = sdk::Renderer3D::output_scale();
        CHECK(scale == 1 || scale == 2);
        const int vw = sw / scale, vh = sh / scale;
        const int guard = (w - vw) / 2;
        CHECK((guard == 0 || guard == 16 || guard == 32) && w == vw + 2 * guard && h == vh + 3 * guard / 2);
        return size_t(w) * size_t(h);
    }
    void check_guards() const {
        CHECK(std::all_of(storage.begin(), storage.begin() + guard_words,
                          [](uint16_t value) { return value == guard; }));
        CHECK(std::all_of(storage.end() - guard_words, storage.end(),
                          [](uint16_t value) { return value == guard; }));
    }
    std::vector<uint16_t> capture(sdk::Renderer3D& renderer) {
        sdk::Error3D error = sdk::Error3D::InvalidSurface;
        OK(renderer.render(surface, error));
        check_guards();
        return {storage.begin() + guard_words, storage.end() - guard_words};
    }
};
std::array<uint16_t, 64> checker() {
    std::array<uint16_t, 64> result{};
    for(size_t y = 0; y < 8; ++y)
        for(size_t x = 0; x < 8; ++x)
            result[y * 8 + x] = ((x / 2 + y / 2) & 1u)
                ? rgb565(255,0,0) : rgb565(0,0,255);
    return result;
}
void configure(sdk::Renderer3D& renderer) {
    sdk::Error3D error;
    sdk::Camera3DValue camera;
    camera.position = {0,0,-5}; camera.target = {0,0,0}; camera.up = {0,1,0};
    camera.fov_degrees = 60; camera.near_plane = .1f; camera.far_plane = 20;
    OK(renderer.set_camera(camera, error));
    OK(renderer.set_directional_light({0,0,1}, {255,255,255}, .7f, error));
}
struct Scene {
    sdk::Mesh3D mesh;
    sdk::Texture3D texture;
    sdk::Instance3D instance;
};
Scene make_scene(sdk::Renderer3D& renderer) {
    sdk::Error3D error;
    const auto pixels = checker();
    Scene result;
    result.mesh = renderer.create_mesh(quad_view(), error);
    CHECK(result.mesh); CHECK(error == sdk::Error3D::None);
    result.texture = renderer.create_texture({pixels.data(), 8, 8}, error);
    CHECK(result.texture); CHECK(error == sdk::Error3D::None);
    result.instance = renderer.create_instance(result.mesh, result.texture, error);
    CHECK(result.instance); CHECK(error == sdk::Error3D::None);
    sdk::Transform3DValue transform;
    OK(renderer.set_transform(result.instance, transform, error));
    OK(renderer.set_material(result.instance, result.texture, {255,255,255}, error));
    configure(renderer);
    return result;
}
struct PixelStats {
    uint64_t red = 0, green = 0, blue = 0, x_sum = 0;
    size_t covered = 0, red_pixels = 0, green_pixels = 0, blue_pixels = 0;
    double center_x() const { CHECK(covered != 0); return double(x_sum) / double(covered); }
};
PixelStats analyze(const std::vector<uint16_t>& image, int width, uint16_t background = 0) {
    PixelStats result;
    for(size_t i = 0; i < image.size(); ++i) {
        const unsigned r = (image[i] & 31u) << 3;
        const unsigned g = ((image[i] >> 5) & 63u) << 2;
        const unsigned b = ((image[i] >> 11) & 31u) << 3;
        result.red += r; result.green += g; result.blue += b;
        result.red_pixels += r > g + 24 && r > b + 24;
        result.green_pixels += g > r + 24 && g > b + 24;
        result.blue_pixels += b > r + 24 && b > g + 24;
        if(image[i] != background) { ++result.covered; result.x_sum += i % size_t(width); }
    }
    return result;
}
void visible_checker(const std::vector<uint16_t>& image, int width) {
    const auto pixels = analyze(image, width);
    CHECK(pixels.red_pixels > 10);
    CHECK(pixels.blue_pixels > 10);
}

void input_copy_and_reference_lifetimes() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    sdk::Mesh3D mesh;
    sdk::Texture3D texture;
    sdk::Instance3D instance;
    std::vector<uint16_t> original;
    {
        std::vector<sdk::Vertex3D> vertices(quad_vertices.begin(), quad_vertices.end());
        std::vector<uint32_t> indices(quad_indices.begin(), quad_indices.end());
        const auto colors = checker();
        std::vector<uint16_t> pixels(colors.begin(), colors.end());
        mesh = renderer->create_mesh({vertices.data(), vertices.size(), indices.data(), indices.size()}, error);
        CHECK(mesh); CHECK(error == sdk::Error3D::None);
        texture = renderer->create_texture({pixels.data(), 8, 8}, error);
        CHECK(texture); CHECK(error == sdk::Error3D::None);
        instance = renderer->create_instance(mesh, texture, error);
        CHECK(instance); CHECK(error == sdk::Error3D::None);
        configure(*renderer);
        original = frame.capture(*renderer);
        visible_checker(original, frame.width);
        CHECK(renderer->stats().submitted_triangles == 2);
        for(auto& vertex : vertices) { vertex.position = {100,100,100}; vertex.u = vertex.v = 0; }
        std::fill(indices.begin(), indices.end(), 0);
        std::fill(pixels.begin(), pixels.end(), 0);
        CHECK(frame.capture(*renderer) == original);
    }
    // The source allocations have now been released, not merely left untouched.
    CHECK(frame.capture(*renderer) == original);
    const auto before = renderer->stats();
    CHECK(!renderer->destroy(mesh, error)); CHECK(error == sdk::Error3D::ResourceInUse);
    same_stats(renderer->stats(), before);
    CHECK(!renderer->destroy(texture, error)); CHECK(error == sdk::Error3D::ResourceInUse);
    same_stats(renderer->stats(), before);
    CHECK(frame.capture(*renderer) == original);

    const auto colors = checker();
    const auto replacement = renderer->create_texture({colors.data(), 8, 8}, error);
    CHECK(replacement); CHECK(error == sdk::Error3D::None);
    OK(renderer->set_material(instance, replacement, {255,255,255}, error));
    OK(renderer->destroy(texture, error));
    CHECK(frame.capture(*renderer) == original);
    CHECK(!renderer->destroy(replacement, error)); CHECK(error == sdk::Error3D::ResourceInUse);
    OK(renderer->set_material(instance, {}, {255,0,0}, error));
    OK(renderer->destroy(replacement, error));
    const auto red = analyze(frame.capture(*renderer), frame.width);
    CHECK(red.red > red.green && red.red > red.blue);
    CHECK(renderer->stats().textures == 0);
    OK(renderer->destroy(instance, error));
    OK(renderer->destroy(mesh, error));
    CHECK(renderer->stats().resource_bytes == 0);
    CHECK(renderer->stats().instances == 0);
}

void actual_texture_light_transform_and_camera_pixels() {
    auto renderer = session();
    const auto scene = make_scene(*renderer);
    Frame frame;
    sdk::Error3D error;
    const auto textured = frame.capture(*renderer);
    visible_checker(textured, frame.width);
    std::array<uint16_t, 64> green{};
    green.fill(rgb565(0,255,0));
    const auto green_texture = renderer->create_texture({green.data(), 8, 8}, error);
    CHECK(green_texture); CHECK(error == sdk::Error3D::None);
    OK(renderer->set_material(scene.instance, green_texture, {255,255,255}, error));
    const auto green_image = frame.capture(*renderer);
    const auto green_stats = analyze(green_image, frame.width);
    CHECK(green_stats.green_pixels > 10);
    CHECK(green_stats.red_pixels == 0 && green_stats.blue_pixels == 0);
    CHECK(green_image != textured);

    OK(renderer->set_material(scene.instance, {}, {255,0,0}, error));
    const auto lit_red = frame.capture(*renderer);
    const auto lit_stats = analyze(lit_red, frame.width);
    CHECK(lit_stats.red > lit_stats.green && lit_stats.red > lit_stats.blue);
    // Decode via the real Surface service as well as the raw native word.
    bool sampled = false;
    for(int y = 0; y < frame.height && !sampled; ++y)
        for(int x = 0; x < frame.width && !sampled; ++x)
            {
                const auto pen = frame.surface.get_pixel(blit::Point(x,y));
                // Specular highlights may add white; red must remain dominant.
                if(pen.r > pen.g && pen.r > pen.b) {
                    CHECK(lit_red[size_t(y) * frame.width + x] == rgb565(pen.r,pen.g,pen.b));
                    CHECK((lit_red[size_t(y) * frame.width + x] & 31u) >
                          ((lit_red[size_t(y) * frame.width + x] >> 11) & 31u));
                    sampled = true;
                }
            }
    CHECK(sampled);
    OK(renderer->set_directional_light({0,0,-1}, {255,255,255}, .7f, error));
    const auto unlit = analyze(frame.capture(*renderer), frame.width);
    CHECK(lit_stats.red > unlit.red + 100);

    OK(renderer->set_material(scene.instance, {}, {255,255,255}, error));
    OK(renderer->set_directional_light({0,0,1}, {255,255,255}, 0, error));
    const auto ambient_image = frame.capture(*renderer);
    const auto ambient = analyze(ambient_image, frame.width);
    OK(renderer->set_point_light(0, {0,0,-2}, {0,255,0}, 10, 1, error));
    const auto point_image = frame.capture(*renderer);
    const auto point = analyze(point_image, frame.width);
    CHECK(point.green > ambient.green + 100);
    CHECK(point.green > point.red && point.green > point.blue);
    OK(renderer->set_point_light(0, {0,0,-50}, {0,255,0}, 1, 1, error));
    CHECK(frame.capture(*renderer) == ambient_image);
    OK(renderer->set_point_light(0, {0,0,-2}, {0,255,0}, 10, 0, error));
    CHECK(frame.capture(*renderer) == ambient_image);

    OK(renderer->set_directional_light({0,0,1}, {255,255,255}, .7f, error));
    const auto centered_image = frame.capture(*renderer);
    const auto centered = analyze(centered_image, frame.width);
    CHECK(centered.covered > 100);
    sdk::Transform3DValue transform;
    transform.position.x = 1.4f;
    OK(renderer->set_transform(scene.instance, transform, error));
    const auto moved = analyze(frame.capture(*renderer), frame.width);
    CHECK(std::abs(moved.center_x() - centered.center_x()) > frame.width / 10.0);
    transform.position.x = 0;
    transform.scale = {.5f,.5f,.5f};
    OK(renderer->set_transform(scene.instance, transform, error));
    const auto scaled = analyze(frame.capture(*renderer), frame.width);
    CHECK(scaled.covered > 10 && scaled.covered < centered.covered / 2);
    transform.scale = {1,1,1};
    transform.rotation_z = std::sin(.3f);
    transform.rotation_w = std::cos(.3f);
    OK(renderer->set_transform(scene.instance, transform, error));
    CHECK(frame.capture(*renderer) != centered_image);
    transform = {};
    OK(renderer->set_transform(scene.instance, transform, error));
    CHECK(frame.capture(*renderer) == centered_image);
    sdk::Camera3DValue camera;
    camera.position = {0,0,-5}; camera.target = {0,0,0};
    camera.fov_degrees = 40; camera.near_plane = .1f; camera.far_plane = 20;
    OK(renderer->set_camera(camera, error));
    CHECK(analyze(frame.capture(*renderer), frame.width).covered > centered.covered);
}

void fixed_buffer_projection_aspect_changes_geometry_and_culling() {
    auto renderer = session();
    const auto scene = make_scene(*renderer);
    Frame frame;
    sdk::Error3D error;
    OK(renderer->set_material(scene.instance, {}, {255,255,255}, error));
    sdk::Camera3DValue camera;
    camera.far_plane = 20;
    const float compiled_aspect = float(frame.width) / float(frame.height);
    const auto* const surface_data = frame.surface.data;
    const auto capture = [&](float aspect) {
        camera.aspect_ratio = aspect;
        OK(renderer->set_camera(camera, error));
        // A shared renderer can alternate prepared views without resizing or
        // retaining another view's projection/cache state.
        OK(renderer->render_instances(frame.surface, &scene.instance, 1, error));
        frame.check_guards();
        CHECK(frame.surface.data == surface_data);
        CHECK(frame.surface.bounds.w == frame.width && frame.surface.bounds.h == frame.height);
        CHECK(sdk::Renderer3D::render_width() == frame.width);
        CHECK(sdk::Renderer3D::render_height() == frame.height);
        return std::vector<uint16_t>(frame.storage.begin() + Frame::guard_words,
                                     frame.storage.end() - Frame::guard_words);
    };
    const auto bounds = [&](const std::vector<uint16_t>& image) {
        std::array<int,4> result{{frame.width, frame.height, -1, -1}};
        for(int y = 0; y < frame.height; ++y)
            for(int x = 0; x < frame.width; ++x)
                if(image[size_t(y) * frame.width + x] != 0) {
                    result[0] = std::min(result[0], x); result[1] = std::min(result[1], y);
                    result[2] = std::max(result[2], x); result[3] = std::max(result[3], y);
                }
        CHECK(result[2] >= result[0] && result[3] >= result[1]);
        return std::array<int,2>{{result[2] - result[0] + 1, result[3] - result[1] + 1}};
    };
    const auto default_image = capture(0);
    const auto default_size = bounds(default_image);
    CHECK(std::abs(default_size[0] - default_size[1]) <= 2);
    CHECK(capture(compiled_aspect) == default_image);
    const auto wide_image = capture(compiled_aspect * 2);
    const auto wide_size = bounds(wide_image);
    CHECK(std::abs(wide_size[0] * 2 - default_size[0]) <= 3);
    CHECK(std::abs(wide_size[1] - default_size[1]) <= 2);
    // Scaling the fixed image to the chosen display rectangle must recover a
    // square in actual display pixels, not an independently stretched model.
    CHECK(std::abs(double(wide_size[0]) * 2 / wide_size[1] - 1) < .07);
    // Identical cached camera.
    CHECK(capture(compiled_aspect * 2) == wide_image);
    const auto portrait_size = bounds(capture(compiled_aspect * .5f));
    CHECK(std::abs(portrait_size[0] - default_size[0] * 2) <= 3);
    CHECK(std::abs(portrait_size[1] - default_size[1]) <= 2);
    CHECK(std::abs(double(portrait_size[0]) * .5 / portrait_size[1] - 1) < .07);
    CHECK(capture(compiled_aspect * 2) == wide_image);
    // Rejected aspects must retain the preceding non-default camera/projection.
    const std::array<float,6> invalid_aspects{{-1, std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::denorm_min(), std::numeric_limits<float>::min()}};
    for(const float aspect : invalid_aspects) {
        camera.aspect_ratio = aspect;
        CHECK(!renderer->set_camera(camera, error));
        CHECK(error == sdk::Error3D::InvalidCamera);
        CHECK(frame.capture(*renderer) == wide_image);
    }
    CHECK(capture(0) == default_image);

    // Entirely outside the game's frustum, but wholly visible in the wider
    // authoring view: catches a changed matrix with stale/default frustum culling.
    // Half the visible width at the quad's depth (5) under the default 60-degree FOV.
    const float half_width = compiled_aspect * 5 * std::tan(float(3.14159265358979323846 / 6));
    sdk::Transform3DValue transform;
    transform.position.x = 1.5f * half_width;
    OK(renderer->set_transform(scene.instance, transform, error));
    CHECK(analyze(capture(0), frame.width).covered == 0);
    const auto outside_game = capture(compiled_aspect * 2);
    CHECK(analyze(outside_game, frame.width).covered > 50);
    CHECK(analyze(capture(0), frame.width).covered == 0);
    CHECK(capture(compiled_aspect * 2) == outside_game);
}

void bounded_capacity_and_budget_failures_are_transactional() {
    auto config = small_config();
    config.max_meshes = config.max_textures = config.max_instances = 1;
    {
        auto renderer = session(config);
        const auto scene = make_scene(*renderer);
        Frame frame;
        sdk::Error3D error;
        const auto original = frame.capture(*renderer);
        const auto before = renderer->stats();
        const auto pixels = checker();
        CHECK(!renderer->create_mesh(quad_view(), error)); CHECK(error == sdk::Error3D::CapacityExceeded);
        same_stats(renderer->stats(), before);
        CHECK(!renderer->create_texture({pixels.data(),8,8}, error)); CHECK(error == sdk::Error3D::CapacityExceeded);
        same_stats(renderer->stats(), before);
        CHECK(!renderer->create_instance(scene.mesh, scene.texture, error)); CHECK(error == sdk::Error3D::CapacityExceeded);
        same_stats(renderer->stats(), before);
        CHECK(frame.capture(*renderer) == original);
        OK(renderer->destroy(scene.instance, error));
        OK(renderer->destroy(scene.mesh, error));
        OK(renderer->destroy(scene.texture, error));
        const auto recreated = make_scene(*renderer);
        CHECK(recreated.mesh.value.generation != scene.mesh.value.generation);
        CHECK(recreated.texture.value.generation != scene.texture.value.generation);
        CHECK(recreated.instance.value.generation != scene.instance.value.generation);
        CHECK(frame.capture(*renderer) == original);
        CHECK(!renderer->destroy(scene.instance, error)); CHECK(error == sdk::Error3D::InvalidHandle);
        CHECK(!renderer->destroy(scene.mesh, error)); CHECK(error == sdk::Error3D::InvalidHandle);
        CHECK(!renderer->destroy(scene.texture, error)); CHECK(error == sdk::Error3D::InvalidHandle);
        CHECK(frame.capture(*renderer) == original);
    }
    config = small_config();
    config.resource_budget_bytes = 512;
    auto renderer = session(config);
    const auto scene = make_scene(*renderer);
    Frame frame;
    sdk::Error3D error;
    const auto original = frame.capture(*renderer);
    const auto before = renderer->stats();
    CHECK(before.resource_bytes > 0 && before.resource_bytes <= 512);
    std::array<uint16_t, 256> large_texture{};
    large_texture.fill(rgb565(0,255,0));
    CHECK(!renderer->create_texture({large_texture.data(),16,16}, error));
    CHECK(error == sdk::Error3D::ResourceBudgetExceeded);
    same_stats(renderer->stats(), before);
    // Every grid vertex is referenced. Its 98 triangles exceed the budget
    // even after packing; duplicate/unused source vertices cannot mask it.
    std::array<sdk::Vertex3D, 64> large_vertices{};
    for(size_t y = 0; y < 8; ++y)
        for(size_t x = 0; x < 8; ++x)
            large_vertices[y * 8 + x] = {{-1.f + float(x) * (2.f / 7.f),
                                          -1.f + float(y) * (2.f / 7.f), 0},
                                         {0,0,-1}, float(x) / 7.f, float(y) / 7.f};
    std::array<uint32_t, 7 * 7 * 6> large_indices{};
    size_t next_index = 0;
    for(uint32_t y = 0; y < 7; ++y)
        for(uint32_t x = 0; x < 7; ++x) {
            const auto a = y * 8 + x;
            large_indices[next_index++] = a;
            large_indices[next_index++] = a + 8;
            large_indices[next_index++] = a + 9;
            large_indices[next_index++] = a;
            large_indices[next_index++] = a + 9;
            large_indices[next_index++] = a + 1;
        }
    CHECK(next_index == large_indices.size());
    CHECK(!renderer->create_mesh({large_vertices.data(), large_vertices.size(), large_indices.data(), large_indices.size()}, error));
    CHECK(error == sdk::Error3D::ResourceBudgetExceeded);
    same_stats(renderer->stats(), before);
    CHECK(frame.capture(*renderer) == original);
    OK(renderer->destroy(scene.instance, error));
    OK(renderer->destroy(scene.texture, error));
    OK(renderer->destroy(scene.mesh, error));
    CHECK(renderer->stats().resource_bytes == 0);
    const auto exact_budget = renderer->create_texture({large_texture.data(),16,16}, error);
    CHECK(exact_budget); CHECK(error == sdk::Error3D::None);
    CHECK(renderer->stats().resource_bytes == 512);
    CHECK(!renderer->create_mesh(quad_view(), error)); CHECK(error == sdk::Error3D::ResourceBudgetExceeded);
    CHECK(renderer->stats().textures == 1 && renderer->stats().meshes == 0);
    OK(renderer->destroy(exact_budget, error));
    CHECK(renderer->create_mesh(quad_view(), error)); CHECK(error == sdk::Error3D::None);
}

void malformed_inputs_preserve_existing_resources() {
    auto renderer = session();
    const auto scene = make_scene(*renderer);
    Frame frame;
    sdk::Error3D error;
    const auto original = frame.capture(*renderer);
    const auto before = renderer->stats();
    const auto invalid_mesh = [&](sdk::Mesh3DView view) {
        CHECK(!renderer->create_mesh(view, error)); CHECK(error == sdk::Error3D::InvalidMesh);
        same_stats(renderer->stats(), before); CHECK(frame.capture(*renderer) == original);
    };
    invalid_mesh({});
    invalid_mesh({nullptr,4,quad_indices.data(),6});
    invalid_mesh({quad_vertices.data(),4,nullptr,6});
    invalid_mesh({quad_vertices.data(),4,quad_indices.data(),5});
    auto indices = quad_indices; indices[0] = 4;
    invalid_mesh({quad_vertices.data(),4,indices.data(),6});
    auto vertices = quad_vertices; vertices[0].position.x = std::numeric_limits<float>::infinity();
    invalid_mesh({vertices.data(),4,quad_indices.data(),6});
    vertices = quad_vertices; vertices[0].u = std::numeric_limits<float>::quiet_NaN();
    invalid_mesh({vertices.data(),4,quad_indices.data(),6});
    const auto pixels = checker();
    const auto invalid_texture = [&](sdk::Texture3DView view) {
        CHECK(!renderer->create_texture(view, error)); CHECK(error == sdk::Error3D::InvalidTexture);
        same_stats(renderer->stats(), before); CHECK(frame.capture(*renderer) == original);
    };
    invalid_texture({}); invalid_texture({nullptr,8,8});
    invalid_texture({pixels.data(),0,8}); invalid_texture({pixels.data(),3,4});
    CHECK(!renderer->create_instance({},scene.texture,error)); CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(!renderer->set_material(scene.instance, sdk::Texture3D{{999,1,0}}, {255,255,255}, error));
    CHECK(error == sdk::Error3D::InvalidHandle);
    same_stats(renderer->stats(), before); CHECK(frame.capture(*renderer) == original);
}

void invalid_scene_values_preserve_rendered_state() {
    auto renderer = session();
    const auto scene = make_scene(*renderer);
    Frame frame;
    sdk::Error3D error;
    OK(renderer->set_point_light(2, {0,0,-2}, {0,255,0}, 10, .3f, error));
    const auto original = frame.capture(*renderer);
    const auto before = renderer->stats();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const auto unchanged = [&] { same_stats(renderer->stats(), before); CHECK(frame.capture(*renderer) == original); };
    const auto invalid_transform = [&](const sdk::Transform3DValue& value) {
        CHECK(!renderer->set_transform(scene.instance,value,error)); CHECK(error == sdk::Error3D::InvalidTransform); unchanged();
    };
    sdk::Transform3DValue transform;
    transform.position.x = nan; invalid_transform(transform);
    transform = {}; transform.scale.y = 0; invalid_transform(transform);
    transform = {}; transform.scale.z = inf; invalid_transform(transform);
    transform = {}; transform.rotation_x = nan; invalid_transform(transform);
    transform = {}; transform.rotation_w = 0; invalid_transform(transform);
    const auto invalid_camera = [&](const sdk::Camera3DValue& value) {
        CHECK(!renderer->set_camera(value,error)); CHECK(error == sdk::Error3D::InvalidCamera); unchanged();
    };
    sdk::Camera3DValue camera;
    camera.position.x = inf; invalid_camera(camera);
    camera = {}; camera.target = camera.position; invalid_camera(camera);
    camera = {}; camera.up = {0,0,0}; invalid_camera(camera);
    camera = {}; camera.up = {0,0,1}; invalid_camera(camera);
    camera = {}; camera.fov_degrees = 0; invalid_camera(camera);
    camera = {}; camera.fov_degrees = 180; invalid_camera(camera);
    camera = {}; camera.near_plane = 0; invalid_camera(camera);
    camera = {}; camera.near_plane = .0005f; invalid_camera(camera);
    camera = {}; camera.far_plane = camera.near_plane; invalid_camera(camera);
    camera = {}; camera.far_plane = camera.near_plane + .05f; invalid_camera(camera);
    camera = {}; camera.fov_degrees = nan; invalid_camera(camera);
    camera = {}; camera.aspect_ratio = -1; invalid_camera(camera);
    camera = {}; camera.aspect_ratio = nan; invalid_camera(camera);
    camera = {}; camera.aspect_ratio = inf; invalid_camera(camera);
    const auto invalid_directional = [&](sdk::Vec3D direction, float intensity) {
        CHECK(!renderer->set_directional_light(direction,{255,0,0},intensity,error));
        CHECK(error == sdk::Error3D::InvalidLight); unchanged();
    };
    invalid_directional({0,0,0},1); invalid_directional({nan,0,1},1);
    invalid_directional({0,0,1},-1); invalid_directional({0,0,1},inf);
    const auto invalid_point = [&](uint8_t slot, sdk::Vec3D position, float range, float intensity) {
        CHECK(!renderer->set_point_light(slot,position,{255,0,0},range,intensity,error));
        CHECK(error == sdk::Error3D::InvalidLight); unchanged();
    };
    invalid_point(4,{0,0,-2},10,1); invalid_point(2,{nan,0,-2},10,1);
    invalid_point(2,{0,0,-2},0,1); invalid_point(2,{0,0,-2},inf,1);
    invalid_point(2,{0,0,-2},10,-1); invalid_point(2,{0,0,-2},10,nan);
}

void invalid_surfaces_and_sdk_rgb565_clear() {
    auto config = small_config(); config.clear_color = {248,100,24};
    auto renderer = session(config);
    Frame frame;
    sdk::Error3D error;
    auto cleared = frame.capture(*renderer);
    CHECK(std::all_of(cleared.begin(),cleared.end(),[](uint16_t p) { return p == rgb565(248,100,24); }));
    const auto clear_pen = frame.surface.get_pixel(blit::Point(0,0));
    CHECK(clear_pen.r == 248 && clear_pen.g == 100 && clear_pen.b == 24);
    const auto scene = make_scene(*renderer);
    const auto original = frame.capture(*renderer);
    const auto before = renderer->stats();
    const auto invalid_surface = [&](blit::Surface& surface) {
        const auto storage = frame.storage;
        CHECK(!renderer->render(surface,error)); CHECK(error == sdk::Error3D::InvalidSurface);
        CHECK(frame.storage == storage); same_stats(renderer->stats(),before);
        CHECK(frame.capture(*renderer) == original);
    };
    blit::Surface null_data(nullptr,blit::PixelFormat::RGB565,blit::Size(frame.width,frame.height));
    invalid_surface(null_data);
    blit::Surface wrong_width(frame.surface.data,blit::PixelFormat::RGB565,blit::Size(frame.width-1,frame.height));
    invalid_surface(wrong_width);
    blit::Surface wrong_height(frame.surface.data,blit::PixelFormat::RGB565,blit::Size(frame.width,frame.height-1));
    invalid_surface(wrong_height);
    std::vector<uint8_t> rgb(size_t(frame.width) * frame.height * 3,0x5a);
    const auto rgb_before = rgb;
    blit::Surface wrong_format(rgb.data(),blit::PixelFormat::RGB,blit::Size(frame.width,frame.height));
    invalid_surface(wrong_format); CHECK(rgb == rgb_before);
    auto wrong_stride = frame.surface; wrong_stride.pixel_stride = 1;
    invalid_surface(wrong_stride);
    wrong_stride = frame.surface; wrong_stride.row_stride = uint16_t(frame.width * 2 - 2);
    invalid_surface(wrong_stride);
    CHECK(renderer->stats().instances == 1);
    OK(renderer->destroy(scene.instance,error));
    frame.surface.pen = blit::Pen(0,0,255);
    frame.surface.clear();
    frame.surface.clip = blit::Rect(1,1,1,1);
    cleared = frame.capture(*renderer);
    CHECK(std::all_of(cleared.begin(),cleared.end(),[](uint16_t p) { return p == rgb565(248,100,24); }));
    frame.surface.clip = blit::Rect(0,0,frame.width,frame.height);
    frame.surface.pen = blit::Pen(255,0,0);
    frame.surface.rectangle(blit::Rect(0,0,4,4));
    const auto hud = frame.surface.get_pixel(blit::Point(1,1));
    CHECK(hud.r == 248 && hud.g == 0 && hud.b == 0);
    CHECK(frame.storage[Frame::guard_words + size_t(frame.width) + 1] == rgb565(255,0,0));
    // The next full pass must also remove any previously composited 2D HUD.
    CHECK(frame.capture(*renderer) == cleared);
}

void profile_extent_and_padded_surface_rendering() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    std::array<uint16_t,64> pixels{}; pixels.fill(rgb565(255,0,0));
    const auto texture = renderer->create_texture({pixels.data(),8,8},error);
    CHECK(texture); CHECK(error == sdk::Error3D::None);
    const auto billboard = renderer->create_billboard(texture,error);
    CHECK(billboard); CHECK(error == sdk::Error3D::None);
    sdk::Billboard3DValue value;
    value.mode = sdk::BillboardMode3D::Camera;
    value.width = value.height = 100; value.pivot_y = .5f;
    OK(renderer->set_billboard(billboard,{},value,error));
    const auto image = frame.capture(*renderer);
    // A clipped full-frame sprite exercises the last column, last band and
    // non-4:3 480x272 aspect, not merely the center of a larger allocation.
    CHECK(std::all_of(image.begin(),image.end(),[](uint16_t p) { return p == rgb565(255,0,0); }));
    constexpr size_t padding = 16;
    const size_t stride = size_t(frame.width) + padding;
    std::vector<uint16_t> storage(stride * frame.height + 2 * Frame::guard_words,Frame::guard);
    blit::Surface padded(reinterpret_cast<uint8_t*>(storage.data() + Frame::guard_words),
                         blit::PixelFormat::RGB565,blit::Size(frame.width,frame.height));
    padded.row_stride = uint16_t(stride * sizeof(uint16_t));
    const auto allocations = heap_allocations;
    for(int i = 0; i < 8; ++i) OK(renderer->render(padded,error));
    CHECK(heap_allocations == allocations);
    for(int y = 0; y < frame.height; ++y) {
        const auto row = storage.begin() + Frame::guard_words + size_t(y) * stride;
        CHECK(std::equal(row,row + frame.width,image.begin() + size_t(y) * frame.width));
        CHECK(std::all_of(row + frame.width,row + stride,[](uint16_t p) { return p == Frame::guard; }));
    }
    CHECK(std::all_of(storage.begin(),storage.begin() + Frame::guard_words,[](uint16_t p) { return p == Frame::guard; }));
    CHECK(std::all_of(storage.end() - Frame::guard_words,storage.end(),[](uint16_t p) { return p == Frame::guard; }));
    // Ordinary tightly-packed SDK compositing also reaches the full profile.
    frame.surface.pen = blit::Pen(0,255,0);
    frame.surface.rectangle(blit::Rect(frame.width - 4,frame.height - 4,4,4));
    const auto pen = frame.surface.get_pixel(blit::Point(frame.width - 1,frame.height - 1));
    CHECK(pen.r == 0 && pen.g == 252 && pen.b == 0);
    // Every row, including a lane boundary or an unmatched final band, must
    // receive exactly one alpha blend; missing or duplicated bands are visible.
    value.blend = sdk::BillboardBlend3D::Alpha; value.opacity = 128;
    OK(renderer->set_billboard(billboard,{},value,error));
    const auto alpha_allocations = heap_allocations;
    for(int i = 0; i < 8; ++i) OK(renderer->render(frame.surface,error));
    CHECK(heap_allocations == alpha_allocations);
    CHECK(std::all_of(frame.storage.begin() + Frame::guard_words,
                      frame.storage.end() - Frame::guard_words,
                      [](uint16_t p) { return p == rgb565(128,0,0); }));
    frame.check_guards();
}

void native_mesh_shallow_edges_stay_bounded() {
    auto renderer = session();
    Frame frame;
    sdk::Error3D error;
    sdk::Camera3DValue camera;
    camera.position = {0,0,0}; camera.target = {0,0,1};
    OK(renderer->set_camera(camera,error));
    OK(renderer->set_directional_light({0,0,1},{255,255,255},.7f,error));
    auto vertices = quad_vertices;
    const float scale = 10.0f * std::tan(3.14159265358979323846f / 6.0f) / frame.height;
    const float half_width = frame.width * .4f * scale;
    const float bottom = (frame.height * .5f - frame.height * .75f) * scale;
    // This top edge straddles a pixel center with only .01 row of rise. At
    // 480/640 widths its 16.16 slope overflowed the native signed accumulator.
    const float left_top = (frame.height * .25f - .495f) * scale;
    const float right_top = (frame.height * .25f - .505f) * scale;
    vertices[0].position = {-half_width,bottom,5};
    vertices[1].position = {-half_width,left_top,5};
    vertices[2].position = {half_width,right_top,5};
    vertices[3].position = {half_width,bottom,5};
    const auto mesh = renderer->create_mesh({vertices.data(),vertices.size(),quad_indices.data(),quad_indices.size()},error);
    CHECK(mesh); CHECK(error == sdk::Error3D::None);
    std::array<uint16_t,64> pixels{}; pixels.fill(rgb565(255,0,0));
    const auto texture = renderer->create_texture({pixels.data(),8,8},error);
    CHECK(texture); CHECK(error == sdk::Error3D::None);
    const auto instance = renderer->create_instance(mesh,{},error);
    CHECK(instance); CHECK(error == sdk::Error3D::None);
    for(const auto material : {sdk::Texture3D{},texture}) {
        OK(renderer->set_material(instance,material,{255,255,255},error));
        const auto image = frame.capture(*renderer);
        CHECK(analyze(image,frame.width).covered > size_t(frame.width) * frame.height / 4);
        const auto allocations = heap_allocations;
        for(int i = 0; i < 8; ++i) OK(renderer->render(frame.surface,error));
        CHECK(heap_allocations == allocations);
        frame.check_guards();
        CHECK(std::equal(image.begin(),image.end(),frame.storage.begin() + Frame::guard_words));
    }
}

void exclusivity_clear_recreation_and_foreign_handles() {
    sdk::Error3D error;
    for(int field = 0; field < 4; ++field) {
        auto invalid = small_config();
        if(field == 0) invalid.max_meshes = 0;
        if(field == 1) invalid.max_textures = 0;
        if(field == 2) invalid.max_instances = 0;
        if(field == 3) invalid.resource_budget_bytes = 0;
        CHECK(!sdk::Renderer3D::create(invalid,error)); CHECK(error == sdk::Error3D::InvalidConfig);
        auto released_after_failure = session();
    }
    Scene foreign;
    {
        auto renderer = session();
        const auto scene = make_scene(*renderer);
        foreign = scene;
        Frame frame;
        const auto original = frame.capture(*renderer);
        CHECK(!sdk::Renderer3D::create(small_config(),error)); CHECK(error == sdk::Error3D::SessionActive);
        CHECK(frame.capture(*renderer) == original);
        renderer->clear();
        CHECK(renderer->stats().meshes == 0 && renderer->stats().textures == 0 && renderer->stats().instances == 0);
        CHECK(renderer->stats().resource_bytes == 0);
        const auto empty = frame.capture(*renderer);
        CHECK(std::all_of(empty.begin(),empty.end(),[](uint16_t p) { return p == 0; }));
        CHECK(renderer->stats().submitted_triangles == 0);
        CHECK(!renderer->destroy(scene.mesh,error)); CHECK(error == sdk::Error3D::InvalidHandle);
        CHECK(!renderer->destroy(scene.texture,error)); CHECK(error == sdk::Error3D::InvalidHandle);
        CHECK(!renderer->destroy(scene.instance,error)); CHECK(error == sdk::Error3D::InvalidHandle);
        CHECK(!renderer->create_instance(scene.mesh,scene.texture,error)); CHECK(error == sdk::Error3D::InvalidHandle);
        const auto recreated = make_scene(*renderer);
        CHECK(recreated.mesh.value.owner == scene.mesh.value.owner);
        CHECK(recreated.mesh.value.generation != scene.mesh.value.generation);
        CHECK(recreated.texture.value.generation != scene.texture.value.generation);
        CHECK(recreated.instance.value.generation != scene.instance.value.generation);
        CHECK(!renderer->set_transform(scene.instance,{},error)); CHECK(error == sdk::Error3D::InvalidHandle);
        CHECK(!renderer->set_material(recreated.instance,scene.texture,{255,255,255},error));
        CHECK(error == sdk::Error3D::InvalidHandle);
        CHECK(frame.capture(*renderer) == original);
        foreign = recreated;
    }
    // Teardown releases both the renderer's upstream global session and its
    // owner identity. Old handles must not alias freshly reused pool slots.
    auto renderer = session();
    const auto current = make_scene(*renderer);
    CHECK(current.mesh.value.owner != foreign.mesh.value.owner);
    Frame frame;
    const auto original = frame.capture(*renderer);
    const auto before = renderer->stats();
    CHECK(!renderer->destroy(foreign.mesh,error)); CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(!renderer->destroy(foreign.texture,error)); CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(!renderer->destroy(foreign.instance,error)); CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(!renderer->create_instance(foreign.mesh,current.texture,error)); CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(!renderer->create_instance(current.mesh,foreign.texture,error)); CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(!renderer->set_material(current.instance,foreign.texture,{255,255,255},error)); CHECK(error == sdk::Error3D::InvalidHandle);
    CHECK(!renderer->set_transform(foreign.instance,{},error)); CHECK(error == sdk::Error3D::InvalidHandle);
    same_stats(renderer->stats(),before); CHECK(frame.capture(*renderer) == original);
    OK(renderer->destroy(current.instance,error));
    OK(renderer->destroy(current.texture,error));
    OK(renderer->destroy(current.mesh,error));
    CHECK(renderer->stats().resource_bytes == 0);
    CHECK(renderer->create_instance(renderer->create_mesh(quad_view(),error),{},error));
    CHECK(error == sdk::Error3D::None);
    CHECK(analyze(frame.capture(*renderer),frame.width).covered > 100);
    renderer.reset();
    CHECK(session());
}
void billboard_resources_updates_and_allocation_boundaries() {
    auto config=small_config();config.max_billboards=2;
    auto renderer=session(config);configure(*renderer);Frame frame;sdk::Error3D error;
    std::array<uint16_t,64> pixels{};pixels.fill(rgb565(255,0,0));
    std::array<uint8_t,64> alpha{};alpha.fill(255);
    const auto texture=renderer->create_texture({pixels.data(),8,8,alpha.data()},error);
    CHECK(texture);CHECK(renderer->stats().resource_bytes==192);
    const auto first=renderer->create_billboard(texture,error),second=renderer->create_billboard(texture,error);
    CHECK(first&&second);CHECK(renderer->stats().billboards==2);CHECK(renderer->stats().submitted_triangles==4);
    const auto before=renderer->stats();
    CHECK(!renderer->create_billboard(texture,error));CHECK(error==sdk::Error3D::CapacityExceeded);same_stats(before,renderer->stats());
    CHECK(!renderer->destroy(texture,error));CHECK(error==sdk::Error3D::ResourceInUse);
    sdk::Billboard3DValue value;value.mode=sdk::BillboardMode3D::Camera;value.pivot_y=.5f;
    const size_t allocations=heap_allocations;
    OK(renderer->set_billboard(first,{},value,error));
    OK(renderer->render_scene(frame.surface,nullptr,0,&first,1,error));
    for(unsigned i=0;i<16;++i) {
        pixels.fill(i&1?rgb565(0,255,0):rgb565(255,0,0));alpha.fill(i&1?128:255);
        OK(renderer->update_texture(texture,{pixels.data(),8,8,alpha.data()},error));
        value.flip_x=!value.flip_x;OK(renderer->set_billboard(first,{},value,error));
        OK(renderer->render_scene(frame.surface,nullptr,0,&first,1,error));
    }
    CHECK(heap_allocations==allocations);frame.check_guards();
    const auto original=frame.capture(*renderer);
    CHECK(!renderer->update_texture(texture,{pixels.data(),8,8},error));CHECK(error==sdk::Error3D::InvalidTexture);
    CHECK(!renderer->update_texture(texture,{pixels.data(),4,8,alpha.data()},error));CHECK(error==sdk::Error3D::InvalidTexture);
    CHECK(frame.capture(*renderer)==original);
    auto foreign=first;foreign.value.owner+=1;
    CHECK(!renderer->set_billboard(foreign,{},value,error));CHECK(error==sdk::Error3D::InvalidHandle);
    const auto guarded=frame.storage;
    const std::array<sdk::Billboard3D,2> invalid_view{{first,foreign}};
    CHECK(!renderer->render_scene(frame.surface,nullptr,0,invalid_view.data(),2,error));CHECK(error==sdk::Error3D::InvalidHandle);
    CHECK(frame.storage==guarded);
    CHECK(!renderer->render_scene(frame.surface,nullptr,0,nullptr,1,error));CHECK(frame.storage==guarded);
    value.source_x=7;value.source_width=2;
    CHECK(!renderer->set_billboard(first,{},value,error));CHECK(error==sdk::Error3D::InvalidTexture);
    CHECK(frame.capture(*renderer)==original);
    const auto alternate=renderer->create_texture({pixels.data(),8,8,alpha.data()},error);CHECK(alternate);
    OK(renderer->set_billboard_texture(first,alternate,error));
    CHECK(!renderer->destroy(alternate,error));CHECK(error==sdk::Error3D::ResourceInUse);
    // Second still owns original.
    CHECK(!renderer->destroy(texture,error));CHECK(error==sdk::Error3D::ResourceInUse);
    OK(renderer->set_billboard_texture(first,texture,error));OK(renderer->destroy(alternate,error));
    CHECK(frame.capture(*renderer)==original);
    OK(renderer->destroy(first,error));CHECK(!renderer->destroy(first,error));CHECK(error==sdk::Error3D::InvalidHandle);
    const auto replacement=renderer->create_billboard(texture,error);CHECK(replacement);
    CHECK(replacement.value.slot==first.value.slot&&replacement.value.generation!=first.value.generation);
    CHECK(!renderer->set_billboard_texture(first,texture,error));CHECK(error==sdk::Error3D::InvalidHandle);
    renderer->clear();CHECK(renderer->stats().billboards==0&&renderer->stats().resource_bytes==0);
    CHECK(!renderer->destroy(replacement,error));CHECK(!renderer->update_texture(texture,{pixels.data(),8,8,alpha.data()},error));
    renderer.reset();config.resource_budget_bytes=192;renderer=session(config);
    const auto exact=renderer->create_texture({pixels.data(),8,8,alpha.data()},error);CHECK(exact);
    CHECK(!renderer->create_texture({pixels.data(),8,8},error));CHECK(error==sdk::Error3D::ResourceBudgetExceeded);
    OK(renderer->destroy(exact,error));
    const auto opaque=renderer->create_texture({pixels.data(),8,8},error);CHECK(opaque);CHECK(renderer->stats().resource_bytes==128);
    CHECK(!renderer->update_texture(opaque,{pixels.data(),8,8,alpha.data()},error));CHECK(error==sdk::Error3D::InvalidTexture);
    OK(renderer->update_texture(opaque,{pixels.data(),8,8},error));
}
uint16_t sample(const std::vector<uint16_t>& image,const Frame& frame,int x,int y) {
    return image[size_t(y)*frame.width+x];
}
void billboard_cutout_black_mesh_depth_and_atlas_flip() {
    auto config=small_config();config.clear_color={255,255,0};
    auto renderer=session(config);configure(*renderer);Frame frame;sdk::Error3D error;
    std::array<uint16_t,64> black{},green{};green.fill(rgb565(0,255,0));
    std::array<uint8_t,64> alpha{};
    for(unsigned y=0;y<8;++y) for(unsigned x=0;x<8;++x) alpha[y*8+x]=x<4?255:0;
    const auto front_texture=renderer->create_texture({black.data(),8,8,alpha.data()},error);
    const auto back_texture=renderer->create_texture({green.data(),8,8},error);CHECK(front_texture&&back_texture);
    // Creation copied both planes; source now disagrees.
    alpha.fill(0);black.fill(rgb565(0,0,255));
    const auto front=renderer->create_billboard(front_texture,error),back=renderer->create_billboard(back_texture,error);CHECK(front&&back);
    sdk::Billboard3DValue value;value.mode=sdk::BillboardMode3D::Camera;value.width=value.height=2;value.pivot_y=.5f;
    OK(renderer->set_billboard(front,{},value,error));
    auto background=value;background.width=background.height=4;sdk::Affine3D pose;pose.m[11]=1;
    OK(renderer->set_billboard(back,pose,background,error));
    const int cx=frame.width/2,cy=frame.height/2,offset=frame.width/16;
    const std::array<sdk::Billboard3D,2> selected{{front,back}};
    OK(renderer->render_scene(frame.surface,nullptr,0,selected.data(),selected.size(),error));frame.check_guards();
    const auto original=frame.capture(*renderer);
    // Genuine opaque black writes depth.
    CHECK(sample(original,frame,cx-offset,cy)==0);
    // Hole writes neither color nor depth.
    CHECK(sample(original,frame,cx+offset,cy)==rgb565(0,255,0));
    const auto mesh=renderer->create_mesh(quad_view(),error);CHECK(mesh);
    const auto instance=renderer->create_instance(mesh,{},error);CHECK(instance);
    OK(renderer->set_material(instance,{}, {0,0,255},error));
    sdk::Transform3DValue transform;transform.position.z=.5f;OK(renderer->set_transform(instance,transform,error));
    const auto behind=frame.capture(*renderer);
    CHECK(sample(behind,frame,cx-offset,cy)==0);
    // Mesh visible through hole, in front of green.
    CHECK((sample(behind,frame,cx+offset,cy)>>11)>10);
    transform.position.z=-1;OK(renderer->set_transform(instance,transform,error));
    const auto in_front=frame.capture(*renderer);
    // Mesh also occludes opaque sprite texels.
    CHECK((sample(in_front,frame,cx-offset,cy)>>11)>10);
    OK(renderer->destroy(instance,error));OK(renderer->destroy(mesh,error));
    std::array<uint16_t,64> atlas{};atlas.fill(rgb565(0,0,255));alpha.fill(255);
    for(unsigned x=2;x<6;++x) {
        atlas[3*8+x]=x<4?rgb565(255,0,0):rgb565(0,255,0);
        atlas[4*8+x]=x<4?rgb565(255,255,0):rgb565(255,0,255);
    }
    OK(renderer->update_texture(front_texture,{atlas.data(),8,8,alpha.data()},error));
    value.source_x=2;value.source_y=3;value.source_width=4;value.source_height=2;
    OK(renderer->set_billboard(front,{},value,error));
    const auto unflipped=frame.capture(*renderer);
    CHECK(sample(unflipped,frame,cx-offset,cy-offset)==rgb565(255,0,0));
    CHECK(sample(unflipped,frame,cx+offset,cy-offset)==rgb565(0,255,0));
    CHECK(sample(unflipped,frame,cx-offset,cy+offset)==rgb565(255,255,0));
    CHECK(sample(unflipped,frame,cx+offset,cy+offset)==rgb565(255,0,255));
    value.flip_x=true;OK(renderer->set_billboard(front,{},value,error));
    const auto flipped=frame.capture(*renderer);
    CHECK(sample(flipped,frame,cx-offset,cy-offset)==rgb565(0,255,0));
    CHECK(sample(flipped,frame,cx+offset,cy-offset)==rgb565(255,0,0));
    // Opaque atlas borders must not leak even for a non-power-of-two cell.
    value.source_width=3;value.source_height=1;OK(renderer->set_billboard(front,{},value,error));
    const auto rectangular=frame.capture(*renderer);
    CHECK(sample(rectangular,frame,cx-offset,cy)==rgb565(0,255,0));
    CHECK(sample(rectangular,frame,cx+offset,cy)==rgb565(255,0,0));
    value.alpha_cutoff=128;alpha.fill(127);OK(renderer->update_texture(front_texture,{atlas.data(),8,8,alpha.data()},error));
    CHECK(sample(frame.capture(*renderer),frame,cx,cy)==rgb565(0,255,0));
    alpha.fill(128);OK(renderer->update_texture(front_texture,{atlas.data(),8,8,alpha.data()},error));
    CHECK(sample(frame.capture(*renderer),frame,cx+offset,cy)==rgb565(255,0,0));
    OK(renderer->render_instances(frame.surface,nullptr,0,error));
    const auto clear=rgb565(255,255,0);
    CHECK(sample(std::vector<uint16_t>(frame.storage.begin()+Frame::guard_words,frame.storage.end()-Frame::guard_words),frame,cx,cy)==clear);
}
void mesh_cutout_keeps_black_and_does_not_occlude_through_holes() {
    auto renderer=session();configure(*renderer);Frame frame;sdk::Error3D error;
    std::array<uint16_t,64> black{};
    std::array<uint8_t,64> alpha{};
    for(unsigned y=0;y<8;++y) for(unsigned x=0;x<8;++x) alpha[y*8+x]=x<4?128:127;
    const auto texture=renderer->create_texture({black.data(),8,8,alpha.data()},error);
    const auto mesh=renderer->create_mesh(quad_view(),error);CHECK(texture&&mesh);
    const auto front=renderer->create_instance(mesh,texture,error),back=renderer->create_instance(mesh,{},error);
    CHECK(front&&back);
    sdk::Transform3DValue pose;pose.position.z=1;
    OK(renderer->set_transform(back,pose,error));
    OK(renderer->set_material(back,{}, {0,255,0},error));
    sdk::MeshRenderOptions3D options;options.double_sided=true;options.lighting=sdk::LightingMode3D::Unlit;
    OK(renderer->set_render_options(back,options,error));
    const int cx=frame.width/2,cy=frame.height/2,offset=frame.width/16;
    const auto *pixels=frame.storage.data()+Frame::guard_words;
    OK(renderer->render_instances(frame.surface,&back,1,error));
    CHECK(pixels[cy*frame.width+cx-offset]==rgb565(0,255,0));
    CHECK(pixels[cy*frame.width+cx+offset]==rgb565(0,255,0));
    for(auto mapping : {sdk::TextureMapping3D::Perspective,sdk::TextureMapping3D::Affine}) {
        options.texture_mapping=mapping;
        for(auto filter : {sdk::TextureFilter3D::Nearest,sdk::TextureFilter3D::PixelArt}) {
            options.filter=filter;
            OK(renderer->set_render_options(front,options,error));
            const std::array<sdk::Instance3D,2> ordered{{front,back}};
            OK(renderer->render_instances(frame.surface,ordered.data(),ordered.size(),error));frame.check_guards();
            const auto left=pixels[cy*frame.width+cx-offset],right=pixels[cy*frame.width+cx+offset];
            CHECK((left==0 && right==rgb565(0,255,0)) || (right==0 && left==rgb565(0,255,0)));
        }
    }
}
void nearest_mesh_cutout_matches_mapped_color_and_depth_on_padded_rows() {
    auto config=small_config();config.clear_color={255,255,0};
    auto renderer=session(config);configure(*renderer);Frame frame;sdk::Error3D error;
    OK(renderer->set_depth_capture(true,error));
    constexpr int width=16,height=8;
    constexpr auto green=rgb565(0,255,0),magenta=rgb565(255,0,255),blue=rgb565(0,0,255);
    std::array<uint16_t,width*height> colors{},updated_colors{};
    std::array<uint8_t,width*height> alpha{},updated_alpha{};
    for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
        const int i=y*width+x;
        const bool solid=((x/3+y/2)&1)==0;
        colors[i]=solid?0:magenta;
        alpha[i]=solid?128:127;
        updated_colors[i]=blue;
        updated_alpha[i]=solid?127:128;
    }
    const auto opaque=renderer->create_texture({colors.data(),width,height},error);CHECK(opaque);
    const auto cutout=renderer->create_texture({colors.data(),width,height,alpha.data()},error);CHECK(cutout);
    auto vertices=quad_vertices;
    for(auto& vertex : vertices) vertex.position.z=vertex.position.x;
    const auto slanted=renderer->create_mesh({vertices.data(),vertices.size(),quad_indices.data(),quad_indices.size()},error);
    const auto quad=renderer->create_mesh(quad_view(),error);CHECK(slanted&&quad);
    const auto front=renderer->create_instance(slanted,opaque,error),back=renderer->create_instance(quad,{},error);
    CHECK(front&&back);
    sdk::Transform3DValue pose;pose.position.z=2;pose.scale={2,2,1};
    OK(renderer->set_transform(back,pose,error));
    OK(renderer->set_material(back,{}, {0,255,0},error));
    sdk::MeshRenderOptions3D options;options.double_sided=true;options.lighting=sdk::LightingMode3D::Unlit;
    OK(renderer->set_render_options(back,options,error));
    const std::array<sdk::Instance3D,2> ordered{{front,back}};
    OK(renderer->render_instances(frame.surface,&back,1,error));
    const size_t count=size_t(frame.width)*frame.height;
    const auto* depth=renderer->depth_capture();
    const std::vector<uint16_t> background_depth(depth,depth+count);
    const auto* tight=frame.storage.data()+Frame::guard_words;
    const std::vector<uint16_t> background(tight,tight+count);
    const size_t stride=size_t(frame.width)+7;
    std::vector<uint16_t> storage(stride*frame.height+2*Frame::guard_words,Frame::guard);
    blit::Surface padded(reinterpret_cast<uint8_t*>(storage.data()+Frame::guard_words),
                         blit::PixelFormat::RGB565,blit::Size(frame.width,frame.height));
    padded.row_stride=uint16_t(stride*sizeof(uint16_t));
    for(auto mapping : {sdk::TextureMapping3D::Affine,sdk::TextureMapping3D::Perspective}) {
        options.texture_mapping=mapping;
        OK(renderer->set_render_options(front,options,error));
        OK(renderer->set_material(front,opaque,{255,255,255},error));
        OK(renderer->render_instances(frame.surface,ordered.data(),ordered.size(),error));
        frame.check_guards();
        const std::vector<uint16_t> reference(tight,tight+count),reference_depth(depth,depth+count);
        CHECK(std::find(reference.begin(),reference.end(),0)!=reference.end());
        CHECK(std::find(reference.begin(),reference.end(),magenta)!=reference.end());
        OK(renderer->set_material(front,cutout,{255,255,255},error));
        OK(renderer->update_texture(cutout,{colors.data(),width,height,alpha.data()},error));
        const auto verify=[&](uint16_t solid, uint16_t updated) {
            OK(renderer->render_instances(padded,ordered.data(),ordered.size(),error));
            for(int y=0;y<frame.height;++y) {
                const auto* row=storage.data()+Frame::guard_words+size_t(y)*stride;
                for(int x=0;x<frame.width;++x) {
                    const size_t i=size_t(y)*frame.width+x;
                    const bool covered=reference[i]==solid;
                    if(covered) { CHECK(background[i]==green);CHECK(reference_depth[i]>background_depth[i]); }
                    CHECK(row[x]==(covered?updated:background[i]));
                    CHECK(depth[i]==(covered?reference_depth[i]:background_depth[i]));
                }
                CHECK(std::all_of(row+frame.width,row+stride,[](uint16_t p) { return p==Frame::guard; }));
            }
        };
        verify(0,0);
        // Cannot discard the alpha plane while live instances still sample it.
        CHECK(!renderer->update_texture(cutout,{updated_colors.data(),width,height},error));
        CHECK(error==sdk::Error3D::InvalidTexture);
        verify(0,0);
        const auto allocations=heap_allocations;
        OK(renderer->update_texture(cutout,{updated_colors.data(),width,height,updated_alpha.data()},error));
        verify(magenta,blue);
        CHECK(heap_allocations==allocations);
    }
    CHECK(std::all_of(storage.begin(),storage.begin()+Frame::guard_words,[](uint16_t p) { return p==Frame::guard; }));
    CHECK(std::all_of(storage.end()-Frame::guard_words,storage.end(),[](uint16_t p) { return p==Frame::guard; }));
}

void distant_textured_quad_does_not_wrap_depth_in_front_of_foreground() {
    auto renderer=session();Frame frame;sdk::Error3D error;
    sdk::Camera3DValue camera;
    camera.position={0,0,0};camera.target={0,0,-10};camera.up={0,1,0};
    camera.fov_degrees=55;camera.near_plane=.1f;camera.far_plane=1600;
    OK(renderer->set_camera(camera,error));
    OK(renderer->set_directional_light({0,0,1},{255,255,255},.7f,error));
    std::array<uint16_t,64> green{},red{};
    green.fill(rgb565(0,255,0));red.fill(rgb565(255,0,0));
    const auto far_tex=renderer->create_texture({green.data(),8,8},error);
    const auto near_tex=renderer->create_texture({red.data(),8,8},error);
    const auto mesh=renderer->create_mesh(quad_view(),error);CHECK(far_tex&&near_tex&&mesh);
    const auto far_inst=renderer->create_instance(mesh,far_tex,error);
    const auto near_inst=renderer->create_instance(mesh,near_tex,error);
    CHECK(far_inst&&near_inst);
    sdk::Transform3DValue far_pose;far_pose.position={0,0,-650};far_pose.scale={700,40,1};
    sdk::Transform3DValue near_pose;near_pose.position={0,0,-10};near_pose.scale={20,20,1};
    OK(renderer->set_transform(far_inst,far_pose,error));
    OK(renderer->set_transform(near_inst,near_pose,error));
    sdk::MeshRenderOptions3D options;options.double_sided=true;options.lighting=sdk::LightingMode3D::Unlit;
    OK(renderer->set_render_options(far_inst,options,error));
    OK(renderer->set_render_options(near_inst,options,error));
    const std::array<sdk::Instance3D,2> ordered{{near_inst,far_inst}};
    OK(renderer->render_instances(frame.surface,ordered.data(),ordered.size(),error));frame.check_guards();
    const auto *pixels=frame.storage.data()+Frame::guard_words;
    const uint16_t expected=rgb565(255,0,0);
    for(int y=0;y<frame.height;y+=8)
        for(int x=0;x<frame.width;x+=8)
            CHECK(pixels[y*frame.width+x]==expected);
}
void billboard_pixel_art_filter_preserves_details_and_atlas_bounds() {
    auto config=small_config();config.clear_color={0,255,0};
    auto renderer=session(config);Frame frame;sdk::Error3D error;
    sdk::Camera3DValue camera;camera.position={0,0,5};camera.target={0,0,0};
    camera.fov_degrees=90;camera.near_plane=.1f;camera.far_plane=20;
    OK(renderer->set_camera(camera,error));
    std::array<uint16_t,64> pixels;pixels.fill(rgb565(255,0,255));
    pixels[3*8+2]=rgb565(255,255,255);pixels[3*8+3]=0;pixels[3*8+4]=rgb565(255,255,255);
    const auto texture=renderer->create_texture({pixels.data(),8,8},error);CHECK(texture);
    const auto card=renderer->create_billboard(texture,error);CHECK(card);
    const float focal=float(frame.height)*.5f;
    sdk::Billboard3DValue value;value.mode=sdk::BillboardMode3D::Camera;
    value.width=6.f*5.f/focal;value.height=2.f*5.f/focal;value.pivot_y=.5f;
    value.source_x=2;value.source_y=3;value.source_width=3;value.source_height=1;
    OK(renderer->set_billboard(card,{},value,error));
    const auto nearest=frame.capture(*renderer);
    value.filter=sdk::TextureFilter3D::PixelArt;
    OK(renderer->set_billboard(card,{},value,error));
    // Aligned 2x pixels must stay exact.
    CHECK(frame.capture(*renderer)==nearest);
    sdk::Affine3D shifted;shifted.m[3]=.5f*5.f/focal;
    OK(renderer->set_billboard(card,shifted,value,error));
    const auto filtered=frame.capture(*renderer);
    const int cx=frame.width/2,cy=frame.height/2;
    const uint16_t edge=sample(filtered,frame,cx-1,cy);
    CHECK(std::abs(int(edge&31u)-16)<=1);
    CHECK(std::abs(int((edge>>5)&63u)-32)<=1);
    CHECK(std::abs(int((edge>>11)&31u)-16)<=1);
    // The black eye stays opaque and intact.
    CHECK(sample(filtered,frame,cx,cy)==0);
    CHECK(std::find(filtered.begin(),filtered.end(),rgb565(255,0,255))==filtered.end());
    value.filter=static_cast<sdk::TextureFilter3D>(0x100u);
    CHECK(!renderer->set_billboard(card,shifted,value,error));
    CHECK(error==sdk::Error3D::InvalidTransform);CHECK(frame.capture(*renderer)==filtered);
}

void billboard_alpha_ordering_coverage_and_opaque_depth() {
    auto renderer=session();configure(*renderer);Frame frame;sdk::Error3D error;
    std::array<uint16_t,64> red{},blue{};red.fill(rgb565(255,0,0));blue.fill(rgb565(0,0,255));
    std::array<uint8_t,64> alpha{};alpha.fill(128);
    const auto rt=renderer->create_texture({red.data(),8,8,alpha.data()},error),bt=renderer->create_texture({blue.data(),8,8,alpha.data()},error);CHECK(rt&&bt);
    const auto front=renderer->create_billboard(rt,error),back=renderer->create_billboard(bt,error);CHECK(front&&back);
    sdk::Billboard3DValue value;value.mode=sdk::BillboardMode3D::Camera;value.width=value.height=4;value.pivot_y=.5f;value.blend=sdk::BillboardBlend3D::Alpha;
    OK(renderer->set_billboard(front,{},value,error));sdk::Affine3D pose;pose.m[11]=1;OK(renderer->set_billboard(back,pose,value,error));
    const std::array<sdk::Billboard3D,2> forward{{front,back}},reverse{{back,front}};
    OK(renderer->render_scene(frame.surface,nullptr,0,forward.data(),2,error));
    const std::vector<uint16_t> first(frame.storage.begin()+Frame::guard_words,frame.storage.end()-Frame::guard_words);
    OK(renderer->render_scene(frame.surface,nullptr,0,reverse.data(),2,error));
    CHECK(std::equal(first.begin(),first.end(),frame.storage.begin()+Frame::guard_words));
    const auto center=sample(first,frame,frame.width/2,frame.height/2);
    // 8-bit straight-over with RGB565 rounding.
    CHECK((center&31u)==16u&&((center>>11)&31u)==8u);
    // No shared-diagonal double blend: all interior texels have identical output.
    for(int y=frame.height/2-5;y<frame.height/2+5;++y)
        for(int x=frame.width/2-5;x<frame.width/2+5;++x) CHECK(sample(first,frame,x,y)==center);
    const auto mesh=renderer->create_mesh(quad_view(),error);CHECK(mesh);
    const auto instance=renderer->create_instance(mesh,{},error);CHECK(instance);OK(renderer->set_material(instance,{}, {0,255,0},error));
    sdk::Transform3DValue transform;transform.position.z=-1;OK(renderer->set_transform(instance,transform,error));
    OK(renderer->render_instances(frame.surface,&instance,1,error));
    const uint16_t opaque=reinterpret_cast<uint16_t*>(frame.surface.data)[size_t(frame.height/2)*frame.width+frame.width/2];
    CHECK(sample(frame.capture(*renderer),frame,frame.width/2,frame.height/2)==opaque);
    OK(renderer->destroy(instance,error));
    alpha.fill(255);OK(renderer->update_texture(rt,{red.data(),8,8,alpha.data()},error));
    CHECK(sample(frame.capture(*renderer),frame,frame.width/2,frame.height/2)==rgb565(255,0,0));
    alpha.fill(0);OK(renderer->update_texture(rt,{red.data(),8,8,alpha.data()},error));
    CHECK((sample(frame.capture(*renderer),frame,frame.width/2,frame.height/2)&31u)==0);
    red.fill(0);alpha.fill(128);OK(renderer->update_texture(rt,{red.data(),8,8,alpha.data()},error));
    const auto black_over_blue=sample(frame.capture(*renderer),frame,frame.width/2,frame.height/2);
    CHECK((black_over_blue>>11)==8u);frame.check_guards();
}
void billboard_bottom_crop_preserves_top_texels_and_hides_pixels() {
    auto renderer=session();configure(*renderer);Frame frame;sdk::Error3D error;
    std::array<uint16_t,256> pixels{};pixels.fill(rgb565(255,255,0));
    std::array<uint8_t,256> alpha{};alpha.fill(255);
    for(unsigned y=4;y<12;++y) for(unsigned x=4;x<12;++x)
        pixels[y*16+x]=rgb565(uint8_t(32+(y-4)*24),uint8_t(32+(x-4)*24),128);
    const auto texture=renderer->create_texture({pixels.data(),16,16,alpha.data()},error);CHECK(texture);
    const auto billboard=renderer->create_billboard(texture,error);CHECK(billboard);
    sdk::Billboard3DValue value;value.width=value.height=2;value.pivot_y=.5f;
    value.source_x=value.source_y=4;value.source_width=value.source_height=8;
    for(auto mode:{sdk::BillboardMode3D::Fixed,sdk::BillboardMode3D::AxialY,sdk::BillboardMode3D::Camera})
      for(auto filter:{sdk::TextureFilter3D::Nearest,sdk::TextureFilter3D::PixelArt})
        for(bool flipped:{false,true}) for(bool blended:{false,true}) {
            value.mode=mode;value.filter=filter;value.flip_x=flipped;
            value.blend=blended?sdk::BillboardBlend3D::Alpha:sdk::BillboardBlend3D::Cutout;
            value.opacity=blended?128:255;value.clip_bottom=0;value.lit=blended;
            OK(renderer->set_billboard(billboard,{},value,error));const auto original=frame.capture(*renderer);
            value.clip_bottom=.5f;OK(renderer->set_billboard(billboard,{},value,error));
            const auto cropped=frame.capture(*renderer);
            CHECK(sample(original,frame,frame.width/2,frame.height/2+frame.height/12)!=0);
            CHECK(sample(cropped,frame,frame.width/2,frame.height/2-frame.height/12)!=0);
            for(int y=0;y<frame.height;++y) for(int x=0;x<frame.width;++x) {
                if(y<frame.height/2-2) CHECK(sample(cropped,frame,x,y)==sample(original,frame,x,y));
                if(y>frame.height/2+2) CHECK(sample(cropped,frame,x,y)==0);
            }
            const auto allocations=heap_allocations;
            for(float clip:{.25f,.75f,std::nextafter(1.f,0.f),1.f}) {
                value.clip_bottom=clip;OK(renderer->set_billboard(billboard,{},value,error));
                OK(renderer->render(frame.surface,error));
            }
            CHECK(heap_allocations==allocations);
            CHECK(std::all_of(frame.storage.begin()+Frame::guard_words,frame.storage.end()-Frame::guard_words,
                              [](uint16_t pixel) {return pixel==0;}));
            value.clip_bottom=0;OK(renderer->set_billboard(billboard,{},value,error));
            CHECK(frame.capture(*renderer)==original);frame.check_guards();
            for(float invalid:{-.01f,1.01f,std::numeric_limits<float>::infinity(),
                               -std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
                value.clip_bottom=invalid;CHECK(!renderer->set_billboard(billboard,{},value,error));
                CHECK(error==sdk::Error3D::InvalidTransform);
            }
            CHECK(frame.capture(*renderer)==original);
        }
}
void billboard_bottom_crop_geometry_retains_original_anchor_and_axes() {
    sdk::Camera3DValue camera;camera.position={4,2,-5};camera.up={.2f,1,.3f};
    sdk::Affine3D pose;pose.m[0]=2;pose.m[1]=.5f;pose.m[5]=3;pose.m[3]=7;pose.m[7]=-2;pose.m[11]=4;
    sdk::Billboard3DValue value;value.width=2;value.height=3;value.pivot_x=.3f;value.pivot_y=.7f;
    sdk::Vec3D original[4],cropped[4];
    for(auto mode:{sdk::BillboardMode3D::Fixed,sdk::BillboardMode3D::AxialY,sdk::BillboardMode3D::Camera}) {
        value.mode=mode;value.clip_bottom=0;CHECK(sdk::billboard_corners3d(pose,value,camera,original));
        for(float clip:{.25f,.5f,.9f,1.f}) {
            value.clip_bottom=clip;CHECK(sdk::billboard_corners3d(pose,value,camera,cropped));
            for(unsigned i=0;i<4;++i) {
                const auto top=original[i<2?3-i:i];
                const auto bottom=original[i];
                const auto check=[&](float actual,float lower,float upper) {
                    CHECK(std::fabs(double(actual)-(double(lower)+(double(upper)-double(lower))*double(clip)))<1e-5);
                };
                if(i<2) {check(cropped[i].x,bottom.x,top.x);check(cropped[i].y,bottom.y,top.y);check(cropped[i].z,bottom.z,top.z);}
                else CHECK(cropped[i].x==top.x&&cropped[i].y==top.y&&cropped[i].z==top.z);
            }
            if(clip==1) {
                float distance=13,u=14,v=15;
                CHECK(!sdk::ray_triangle3d(camera.position,{0,0,1},cropped[0],cropped[1],cropped[2],distance,u,v));
                CHECK(!sdk::ray_triangle3d(camera.position,{0,0,1},cropped[0],cropped[2],cropped[3],distance,u,v));
                CHECK(distance==13&&u==14&&v==15);
            }
        }
        const auto preserved=cropped[0];
        for(float invalid:{-.01f,1.01f,std::numeric_limits<float>::infinity(),
                           -std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
            value.clip_bottom=invalid;CHECK(!sdk::billboard_corners3d(pose,value,camera,cropped));
            CHECK(cropped[0].x==preserved.x&&cropped[0].y==preserved.y&&cropped[0].z==preserved.z);
        }
    }
    pose={};value={};value.mode=sdk::BillboardMode3D::Fixed;value.width=value.height=2;value.pivot_y=.5f;value.clip_bottom=.5f;
    CHECK(sdk::billboard_corners3d(pose,value,camera,cropped));float distance,u,v;
    CHECK(sdk::ray_triangle3d({.25f,.75f,-5},{0,0,1},cropped[0],cropped[2],cropped[3],distance,u,v));
    CHECK(!sdk::ray_triangle3d({0,-.5f,-5},{0,0,1},cropped[0],cropped[1],cropped[2],distance,u,v));
    CHECK(!sdk::ray_triangle3d({0,-.5f,-5},{0,0,1},cropped[0],cropped[2],cropped[3],distance,u,v));
}
void billboard_near_clipping_facing_and_ray_geometry() {
    sdk::Camera3DValue camera;
    sdk::Billboard3DValue value;value.width=2;value.height=3;value.pivot_y=.5f;
    sdk::Affine3D shear;shear.m[0]=2;shear.m[1]=.5f;shear.m[5]=3;
    sdk::Vec3D corners[4];value.mode=sdk::BillboardMode3D::Fixed;
    CHECK(sdk::billboard_corners3d(shear,value,camera,corners));
    CHECK(std::fabs(corners[1].x-corners[0].x-4)<1e-5f);
    CHECK(std::fabs(corners[3].x-corners[0].x-1.5f)<1e-5f);
    CHECK(std::fabs(corners[3].y-corners[0].y-9)<1e-5f);
    camera.position={4,2,-5};camera.up={.2f,1,.3f};
    auto forward=sdk::vec3d_subtract(camera.target,camera.position);CHECK(sdk::vec3d_normalize(forward));
    value.mode=sdk::BillboardMode3D::Camera;CHECK(sdk::billboard_corners3d(shear,value,camera,corners));
    auto right=sdk::vec3d_subtract(corners[1],corners[0]),up=sdk::vec3d_subtract(corners[3],corners[0]);
    CHECK(std::fabs(sdk::vec3d_dot(right,forward))<1e-5&&std::fabs(sdk::vec3d_dot(up,forward))<1e-5);
    CHECK(std::fabs(std::sqrt(sdk::vec3d_dot(right,right))-4)<1e-5);
    CHECK(std::fabs(std::sqrt(sdk::vec3d_dot(up,up))-3*std::sqrt(9.25))<1e-5);
    value.mode=sdk::BillboardMode3D::AxialY;CHECK(sdk::billboard_corners3d(shear,value,camera,corners));
    CHECK(corners[3].x==corners[0].x&&corners[3].z==corners[0].z);
    value.pivot_x=value.pivot_y=0;CHECK(sdk::billboard_corners3d(shear,value,camera,corners));
    CHECK(corners[0].x==0&&corners[0].y==0&&corners[0].z==0);
    sdk::Vec3D origin{123,456,789},direction{9,8,7};
    CHECK(sdk::camera_ray3d(camera,80,60,160,120,origin,direction));
    CHECK(std::fabs(direction.x-forward.x)<1e-6f&&std::fabs(direction.y-forward.y)<1e-6f&&std::fabs(direction.z-forward.z)<1e-6f);
    camera={};camera.aspect_ratio=2;CHECK(sdk::camera_ray3d(camera,120,60,160,120,origin,direction));
    CHECK(direction.x<0&&direction.z>0);
    const auto preserved_origin=origin,preserved_direction=direction;camera.up={0,0,1};
    CHECK(!sdk::camera_ray3d(camera,80,60,160,120,origin,direction));
    CHECK(origin.x==preserved_origin.x&&direction.x==preserved_direction.x);
    float distance=13,u=14,v=15;
    CHECK(sdk::ray_triangle3d({0,0,-5},{0,0,1},{-1,-1,0},{1,-1,0},{0,1,0},distance,u,v));
    CHECK(distance==5&&std::fabs(u-.25f)<1e-6&&std::fabs(v-.5f)<1e-6);
    CHECK(!sdk::ray_triangle3d({3,0,-5},{0,0,1},{-1,-1,0},{1,-1,0},{0,1,0},distance,u,v));
    CHECK(distance==5&&std::fabs(u-.25f)<1e-6&&std::fabs(v-.5f)<1e-6);
    const auto preserved_corner=corners[0];value.width=std::numeric_limits<float>::quiet_NaN();
    CHECK(!sdk::billboard_corners3d(shear,value,camera,corners));CHECK(corners[0].x==preserved_corner.x&&corners[0].y==preserved_corner.y);
    auto renderer=session();Frame frame;sdk::Error3D error;camera={};camera.position={0,0,0};camera.target={0,0,1};
    OK(renderer->set_camera(camera,error));std::array<uint16_t,64> pixels{};pixels.fill(rgb565(255,0,0));
    const auto texture=renderer->create_texture({pixels.data(),8,8},error);CHECK(texture);
    const auto billboard=renderer->create_billboard(texture,error);CHECK(billboard);
    value={};value.mode=sdk::BillboardMode3D::Fixed;value.width=value.height=.5f;value.pivot_y=.5f;
    sdk::Transform3DValue transform;transform.position.z=.15f;transform.rotation_y=.5f;transform.rotation_w=.8660254f;
    OK(renderer->set_billboard(billboard,sdk::affine3d(transform),value,error));
    CHECK(analyze(frame.capture(*renderer),frame.width).red_pixels>10);frame.check_guards();
    value.blend=sdk::BillboardBlend3D::Alpha;value.opacity=128;
    OK(renderer->set_billboard(billboard,sdk::affine3d(transform),value,error));
    CHECK(analyze(frame.capture(*renderer),frame.width).red_pixels>10);frame.check_guards();
    transform.position.z=-1;OK(renderer->set_billboard(billboard,sdk::affine3d(transform),value,error));
    CHECK(analyze(frame.capture(*renderer),frame.width).covered==0);
    transform.position={0,0,2};
    for(auto mode:{sdk::BillboardMode3D::Fixed,sdk::BillboardMode3D::AxialY,sdk::BillboardMode3D::Camera}) {
        value.mode=mode;OK(renderer->set_billboard(billboard,sdk::affine3d(transform),value,error));
        CHECK(analyze(frame.capture(*renderer),frame.width).red_pixels>10);frame.check_guards();
    }
    value.mode=sdk::BillboardMode3D::Camera;value.blend=sdk::BillboardBlend3D::Cutout;value.opacity=255;
    OK(renderer->set_billboard(billboard,sdk::affine3d(transform),value,error));const auto unlit=frame.capture(*renderer);
    OK(renderer->set_directional_light({0,0,1},{255,255,255},0,error));value.lit=true;
    OK(renderer->set_billboard(billboard,sdk::affine3d(transform),value,error));
    CHECK(analyze(frame.capture(*renderer),frame.width).red<analyze(unlit,frame.width).red);
    transform.position.x=100;OK(renderer->set_billboard(billboard,sdk::affine3d(transform),value,error));
    CHECK(analyze(frame.capture(*renderer),frame.width).covered==0);
}
void billboard_one_row_default_extent_stays_in_owned_storage() {
    auto renderer=session();Frame frame;sdk::Error3D error;
    std::array<uint16_t,8> pixels{};pixels.fill(rgb565(255,0,0));
    std::array<uint8_t,8> alpha{};alpha.fill(255);
    const auto texture=renderer->create_texture({pixels.data(),8,1,alpha.data()},error);CHECK(texture);
    const auto billboard=renderer->create_billboard(texture,error);CHECK(billboard);
    sdk::Billboard3DValue value;value.mode=sdk::BillboardMode3D::Camera;value.width=2;value.height=2;value.pivot_y=.5f;
    OK(renderer->set_billboard(billboard,{},value,error));
    const auto image=frame.capture(*renderer);frame.check_guards();
    const int cx=frame.width/2,cy=frame.height/2;
    CHECK(sample(image,frame,cx,cy-frame.height/16)==rgb565(255,0,0));
    CHECK(sample(image,frame,cx,cy+frame.height/16)==rgb565(255,0,0));
    value.source_width=8;value.source_height=1;OK(renderer->set_billboard(billboard,{},value,error));
    CHECK(frame.capture(*renderer)==image);
}
constexpr std::array<sdk::Vertex3D,4> ground_shadow_vertices{{
    {{-.5f,1,-.5f},{0,1,0},0,0}, {{.5f,1,-.5f},{0,1,0},1,0},
    {{.5f,1,.5f},{0,1,0},1,1}, {{-.5f,1,.5f},{0,1,0},0,1}
}};
struct GroundShadowScene {
    std::unique_ptr<sdk::Renderer3D> renderer;
    Frame frame;
    sdk::Error3D error{};
    sdk::Camera3DValue camera{};
    sdk::Instance3D floor{},caster{};
    sdk::Mesh3D mesh{};
    sdk::DirectionalShadow3DValue settings{};
    explicit GroundShadowScene(const sdk::Config3D& configuration=small_config()) :renderer(session(configuration)) {
        camera.position={0,8,0};camera.target={0,0,0};camera.up={0,0,-1};camera.far_plane=40;
        OK(renderer->set_camera(camera,error));
        OK(renderer->set_directional_light({2,-1,0},{255,255,255},1,error));
        mesh=renderer->create_mesh({ground_shadow_vertices.data(),4,quad_indices.data(),6},error);CHECK(mesh);
        caster=renderer->create_instance(mesh,{},error);CHECK(caster);
        OK(renderer->set_material(caster,{}, {255,0,0},error));
        floor=renderer->create_instance(mesh,{},error);CHECK(floor);
        sdk::Transform3DValue pose;pose.position.y=-1;pose.scale={40,1,40};
        OK(renderer->set_transform(floor,pose,error));
        settings.opacity=.6f;
    }
    size_t pixel(sdk::Vec3D world) const {
        sdk::Vec3D forward,right,up;
        CHECK(sdk::camera_basis3d(camera,forward,right,up));
        const auto delta=sdk::vec3d_subtract(world,camera.position);
        const double distance=sdk::vec3d_dot(delta,forward);
        const double scale=frame.height/(2*std::tan(camera.fov_degrees*std::acos(-1.0)/360)*distance);
        const int x=int(frame.width*.5+sdk::vec3d_dot(delta,right)*scale);
        const int y=int(frame.height*.5-sdk::vec3d_dot(delta,up)*scale);
        CHECK(x>=0&&x<frame.width&&y>=0&&y<frame.height);
        return size_t(y)*frame.width+x;
    }
    std::vector<uint16_t> capture(bool enabled) {
        settings.enabled=enabled;OK(renderer->set_directional_shadows(settings,error));
        return frame.capture(*renderer);
    }
    void shadow_at(sdk::Vec3D location) {
        const auto baseline=capture(false),shadowed=capture(true);
        const auto index=pixel(location);
        CHECK(shadowed[index]!=baseline[index]);
        CHECK((shadowed[index]&31u)<(baseline[index]&31u));
    }
};
void directional_ground_shadows_are_opt_in_and_transactional() {
    GroundShadowScene scene;auto &renderer=*scene.renderer;auto &error=scene.error;
    const auto original=scene.frame.capture(renderer);
    // No caster flags is exactly legacy output.
    CHECK(scene.capture(true)==original);
    OK(renderer.set_cast_shadows(scene.caster,true,error));
    scene.shadow_at({2,0,0});
    const auto shadowed=scene.capture(true);
    CHECK(shadowed[scene.pixel({-2,0,0})]==original[scene.pixel({-2,0,0})]);
    const auto center=scene.pixel({2,0,0});
    for(int y=-3;y<=3;++y) for(int x=-3;x<=3;++x)
        CHECK(shadowed[size_t(std::ptrdiff_t(center)+y*scene.frame.width+x)]==shadowed[center]);
    auto invalid=scene.settings;invalid.opacity=std::numeric_limits<float>::quiet_NaN();
    CHECK(!renderer.set_directional_shadows(invalid,error));CHECK(error==sdk::Error3D::InvalidLight);
    CHECK(scene.frame.capture(renderer)==shadowed);
    for(float opacity:{-.01f,1.01f,std::numeric_limits<float>::infinity()}) {
        invalid=scene.settings;invalid.opacity=opacity;
        CHECK(!renderer.set_directional_shadows(invalid,error));CHECK(error==sdk::Error3D::InvalidLight);
        CHECK(scene.frame.capture(renderer)==shadowed);
    }
    invalid=scene.settings;invalid.plane_y=std::numeric_limits<float>::infinity();
    CHECK(!renderer.set_directional_shadows(invalid,error));CHECK(scene.frame.capture(renderer)==shadowed);
    CHECK(!renderer.set_cast_shadows({},false,error));CHECK(error==sdk::Error3D::InvalidHandle);
    CHECK(scene.frame.capture(renderer)==shadowed);
    OK(renderer.set_directional_light({0,-1,2},{255,255,255},1,error));
    scene.shadow_at({0,0,2});
    const auto rotated=scene.capture(true),unshadowed=scene.capture(false);
    CHECK(rotated[scene.pixel({2,0,0})]==unshadowed[scene.pixel({2,0,0})]);
    OK(renderer.set_cast_shadows(scene.caster,false,error));CHECK(scene.capture(true)==unshadowed);
    OK(renderer.set_cast_shadows(scene.caster,true,error));
    OK(renderer.set_directional_light({0,1,0},{255,255,255},1,error));CHECK(scene.capture(true)==scene.capture(false));
    OK(renderer.set_directional_light({1,0,0},{255,255,255},1,error));CHECK(scene.capture(true)==scene.capture(false));
    OK(renderer.set_directional_light({0,-1,0},{255,255,255},0,error));CHECK(scene.capture(true)==scene.capture(false));
    OK(renderer.set_directional_light({2,-1,0},{255,255,255},1,error));
    scene.settings.color={255,0,0};scene.settings.opacity=.5f;
    const auto destination=scene.capture(false),red=scene.capture(true);
    const auto original_color=destination[center],blended=red[center];
    // Half-opacity red must blend once against the actual lit receiver, not
    // assume the lighting pass left that receiver at full white. Allow one
    // RGB565 channel step for rounding.
    CHECK(std::abs(int(blended&31u)*2-int(original_color&31u)-31)<=1);
    CHECK(std::abs(int((blended>>5)&63u)*2-int((original_color>>5)&63u))<=1);
    CHECK(std::abs(int((blended>>11)&31u)*2-int((original_color>>11)&31u))<=1);
    scene.settings.color={0,0,0};scene.settings.plane_y=1;
    sdk::Transform3DValue pose;pose.scale={40,1,40};OK(renderer.set_transform(scene.floor,pose,error));
    pose={};pose.position.y=1;OK(renderer.set_transform(scene.caster,pose,error));scene.shadow_at({2,1,0});
    scene.settings.opacity=0;CHECK(scene.capture(true)==scene.capture(false));
}
void directional_shadows_preserve_shared_instance_and_affine_state() {
    GroundShadowScene scene;auto &renderer=*scene.renderer;auto &error=scene.error;
    const auto second=renderer.create_instance(scene.mesh,{},error);CHECK(second);
    sdk::Transform3DValue pose;pose.position={-3,0,-2};OK(renderer.set_transform(second,pose,error));
    OK(renderer.set_cast_shadows(scene.caster,true,error));
    auto baseline=scene.capture(false),shadowed=scene.capture(true);
    CHECK(shadowed[scene.pixel({2,0,0})]!=baseline[scene.pixel({2,0,0})]);
    CHECK(shadowed[scene.pixel({-1,0,-2})]==baseline[scene.pixel({-1,0,-2})]);
    OK(renderer.set_cast_shadows(second,true,error));OK(renderer.set_cast_shadows(scene.caster,false,error));
    baseline=scene.capture(false);shadowed=scene.capture(true);
    CHECK(shadowed[scene.pixel({2,0,0})]==baseline[scene.pixel({2,0,0})]);
    CHECK(shadowed[scene.pixel({-1,0,-2})]!=baseline[scene.pixel({-1,0,-2})]);
    OK(renderer.set_cast_shadows(second,false,error));OK(renderer.set_cast_shadows(scene.caster,true,error));
    pose.position={1,1,1};OK(renderer.set_transform(scene.caster,pose,error));scene.shadow_at({5,0,1});
    sdk::Affine3D affine;affine.m[1]=.4f;affine.m[3]=-2;affine.m[5]=1.5f;affine.m[11]=-.5f;
    OK(renderer.set_affine_transform(scene.caster,affine,error));scene.shadow_at({1.4f,0,-.5f});
    // The source is outside the camera frustum; its ground projection is not.
    pose={};pose.position={10,3,0};OK(renderer.set_transform(scene.caster,pose,error));
    OK(renderer.set_directional_light({-2,-1,0},{255,255,255},1,error));scene.shadow_at({2,0,0});
    const auto resources=renderer.stats();
    const auto allocations=heap_allocations;
    for(int i=0;i<12;++i) {
        scene.settings.enabled=bool(i&1);OK(renderer.set_directional_shadows(scene.settings,error));
        OK(renderer.set_cast_shadows(scene.caster,bool(i%3),error));
        pose.position.z=float(i)*.02f;OK(renderer.set_transform(scene.caster,pose,error));
        OK(renderer.set_directional_light({-2,-1,float(i)*.01f},{255,255,255},1,error));
        OK(renderer.render(scene.frame.surface,error));
    }
    CHECK(heap_allocations==allocations);same_stats(resources,renderer.stats());scene.frame.check_guards();
}
void directional_shadows_clip_bands_and_respect_foreground_and_billboard_depth() {
    GroundShadowScene scene;auto &renderer=*scene.renderer;auto &error=scene.error;
    OK(renderer.set_cast_shadows(scene.caster,true,error));
    sdk::Transform3DValue pose;pose.scale.z=6;OK(renderer.set_transform(scene.caster,pose,error));
    for(float z:{-2.5f,-1.5f,-.5f,.5f,1.5f,2.5f}) scene.shadow_at({2,0,z});
    const auto foreground=renderer.create_instance(scene.mesh,{},error);CHECK(foreground);
    pose={};pose.position={2,-.5f,0};pose.scale={2,1,2};OK(renderer.set_transform(foreground,pose,error));
    OK(renderer.set_material(foreground,{}, {0,0,255},error));
    auto baseline=scene.capture(false),shadowed=scene.capture(true);
    CHECK(shadowed[scene.pixel({2,.5f,0})]==baseline[scene.pixel({2,.5f,0})]);
    CHECK(shadowed[scene.pixel({2,0,2})]!=baseline[scene.pixel({2,0,2})]);
    OK(renderer.destroy(foreground,error));
    std::array<uint16_t,64> pixels{};pixels.fill(rgb565(0,255,0));
    std::array<uint8_t,64> coverage{};coverage.fill(255);
    for(unsigned y=0;y<8;++y) for(unsigned x=0;x<4;++x) { pixels[y*8+x]=0;coverage[y*8+x]=0; }
    const auto texture=renderer.create_texture({pixels.data(),8,8,coverage.data()},error);CHECK(texture);
    const auto billboard=renderer.create_billboard(texture,error);CHECK(billboard);
    sdk::Billboard3DValue value;value.mode=sdk::BillboardMode3D::Camera;value.pivot_y=.5f;
    pose={};pose.position={2,.25f,0};OK(renderer.set_billboard(billboard,sdk::affine3d(pose),value,error));
    baseline=scene.capture(false);shadowed=scene.capture(true);
    // Cutout holes reveal shadowed ground; opaque texels remain unchanged.
    const auto left=scene.pixel({1.75f,.25f,0}),right=scene.pixel({2.25f,.25f,0});
    CHECK((shadowed[left]==baseline[left])!=(shadowed[right]==baseline[right]));
    value.blend=sdk::BillboardBlend3D::Alpha;value.opacity=128;
    OK(renderer.set_billboard(billboard,sdk::affine3d(pose),value,error));
    baseline=scene.capture(false);shadowed=scene.capture(true);
    CHECK(shadowed[left]!=baseline[left]);CHECK(shadowed[right]!=baseline[right]);
    // A billboard behind shaded ground stays hidden.
    pose.position.y=-.25f;OK(renderer.set_billboard(billboard,sdk::affine3d(pose),value,error));
    shadowed=scene.capture(true);OK(renderer.destroy(billboard,error));CHECK(scene.capture(true)==shadowed);
    scene.frame.check_guards();
}
void directional_shadows_darken_ground_once_and_leave_depth_alone() {
    GroundShadowScene scene;auto &renderer=*scene.renderer;auto &error=scene.error;
    OK(renderer.set_depth_capture(true,error));
    OK(renderer.set_cast_shadows(scene.caster,true,error));
    const auto depth_of=[&] { return std::vector<uint16_t>(renderer.depth_capture(),renderer.depth_capture()+scene.frame.width*scene.frame.height); };
    const auto single=scene.capture(true);
    // The same shadow from three more casters, and a partly overlapping one.
    for(int i=0;i<3;++i) {
        const auto copy=renderer.create_instance(scene.mesh,{},error);CHECK(copy);
        OK(renderer.set_material(copy,{}, {255,0,0},error));OK(renderer.set_cast_shadows(copy,true,error));
    }
    CHECK(scene.capture(true)==single);
    const auto shifted=renderer.create_instance(scene.mesh,{},error);CHECK(shifted);
    sdk::Transform3DValue pose;pose.position={.5f,0,.5f};
    OK(renderer.set_transform(shifted,pose,error));OK(renderer.set_cast_shadows(shifted,true,error));
    const auto both=scene.capture(true);
    const auto dark=both[scene.pixel({2,0,0})];
    CHECK(dark==single[scene.pixel({2,0,0})]);
    for(const sdk::Vec3D overlap:{sdk::Vec3D{2.25f,0,.25f},{2.4f,0,.4f},{2.75f,0,.75f}}) CHECK(both[scene.pixel(overlap)]==dark);

    const auto shadowed_depth=depth_of(),shadowed=scene.capture(true);
    const auto plain=scene.capture(false),plain_again=scene.capture(false);
    CHECK(plain!=shadowed);CHECK(plain==plain_again);
    CHECK(depth_of()==shadowed_depth);
    scene.frame.check_guards();
}
void directional_shadows_stay_off_props_walls_and_cutouts() {
    GroundShadowScene scene;auto &renderer=*scene.renderer;auto &error=scene.error;
    OK(renderer.set_cast_shadows(scene.caster,true,error));
    scene.shadow_at({2,0,0});
    // A low slab inside the shadow: its top is a quarter unit above the ground.
    const auto prop=renderer.create_instance(scene.mesh,{},error);CHECK(prop);
    sdk::Transform3DValue pose;pose.position={2,-.75f,0};pose.scale={.4f,1,.4f};
    OK(renderer.set_transform(prop,pose,error));OK(renderer.set_material(prop,{}, {0,255,0},error));
    auto plain=scene.capture(false),shadowed=scene.capture(true);
    CHECK(shadowed[scene.pixel({2,.25f,0})]==plain[scene.pixel({2,.25f,0})]);
    CHECK(shadowed[scene.pixel({2.35f,0,.35f})]!=plain[scene.pixel({2.35f,0,.35f})]);
    // A wall that stands in the shadow.
    pose={};pose.position={1,.3f,0};pose.scale={.8f,1,.5f};pose.rotation_z=std::sqrt(.5f);pose.rotation_w=std::sqrt(.5f);
    OK(renderer.set_transform(prop,pose,error));
    sdk::Camera3DValue side=scene.camera;side.position={6,4,0};side.target={1,0,0};side.up={0,1,0};
    OK(renderer.set_camera(side,error));
    plain=scene.capture(false);shadowed=scene.capture(true);
    unsigned walls=0,grounds=0;
    for(size_t i=0;i<plain.size();++i) {
        // Only the wall is green alone; the floor is white.
        const bool wall=((plain[i]>>5)&63u)>8&&!(plain[i]&31u)&&!(plain[i]>>11);
        if(wall) {++walls;CHECK(shadowed[i]==plain[i]);}
        else if(shadowed[i]!=plain[i]) ++grounds;
    }
    CHECK(walls>20);CHECK(grounds>20);
    OK(renderer.set_camera(scene.camera,error));

    // A cutout prop: ground seen through the holes is shaded, its opaque half is not.
    const std::array<uint16_t,2> pixels{0xffff,0xffff};const std::array<uint8_t,2> alpha{255,0};
    const auto texture=renderer.create_texture({pixels.data(),2,1,alpha.data()},error);CHECK(texture);
    pose={};pose.position={2,-.5f,0};pose.scale={.6f,1,.6f};OK(renderer.set_transform(prop,pose,error));
    OK(renderer.set_material(prop,texture,{0,255,0},error));
    plain=scene.capture(false);shadowed=scene.capture(true);
    const auto opaque=scene.pixel({1.85f,.5f,0}),hole=scene.pixel({2.15f,.5f,0});
    CHECK(plain[opaque]!=plain[hole]);
    CHECK(shadowed[opaque]==plain[opaque]);CHECK(shadowed[hole]!=plain[hole]);
}
void directional_shadows_keep_chunked_source_and_shadow_caches_independent() {
    auto configuration=small_config();configuration.resource_budget_bytes=128*1024;
    GroundShadowScene scene(configuration);auto &renderer=*scene.renderer;auto &error=scene.error;
    std::vector<sdk::Vertex3D> vertices;std::vector<uint32_t> indices;
    for(unsigned z=0;z<10;++z) for(unsigned x=0;x<10;++x) {
        const uint32_t base=uint32_t(vertices.size());
        const float cx=-.9f+float(x)*.2f,cz=-.9f+float(z)*.2f;
        for(const auto &v:ground_shadow_vertices)
            vertices.push_back({{cx+v.position.x*.4f,1,cz+v.position.z*.4f},{0,1,0},v.u,v.v});
        for(uint32_t index:quad_indices) indices.push_back(base+index);
    }
    const auto mesh=renderer.create_mesh({vertices.data(),vertices.size(),indices.data(),indices.size()},error);CHECK(mesh);
    const auto caster=renderer.create_instance(mesh,{},error);CHECK(caster);
    OK(renderer.set_cast_shadows(caster,true,error));scene.shadow_at({2.1f,0,.1f});
    auto baseline=scene.capture(false),shadowed=scene.capture(true);
    // The first and last source chunks both contribute; drawing source chunks
    // cannot overwrite full-mesh world/projected shadow positions between bands.
    // The raised source projects beyond x=1.1 (to about1.26 on the floor),
    // so sample its first-chunk shadow outside that opaque silhouette.
    CHECK(shadowed[scene.pixel({1.4f,0,-.8f})]!=baseline[scene.pixel({1.4f,0,-.8f})]);
    CHECK(shadowed[scene.pixel({2.8f,0,.8f})]!=baseline[scene.pixel({2.8f,0,.8f})]);
    const auto allocations=heap_allocations;
    for(unsigned i=0;i<8;++i) OK(renderer.render(scene.frame.surface,error));
    CHECK(heap_allocations==allocations);scene.frame.check_guards();
}
void shared_mesh_instances_keep_independent_materials() {
    auto renderer=session();Frame frame;sdk::Error3D error;
    const auto mesh=renderer->create_mesh(quad_view(),error);CHECK(mesh);
    std::array<uint16_t,64> red,blue;
    red.fill(rgb565(255,0,0));blue.fill(rgb565(0,0,255));
    const auto red_texture=renderer->create_texture({red.data(),8,8},error);CHECK(red_texture);
    const auto blue_texture=renderer->create_texture({blue.data(),8,8},error);CHECK(blue_texture);
    const auto left=renderer->create_instance(mesh,red_texture,error);CHECK(left);
    const auto right=renderer->create_instance(mesh,blue_texture,error);CHECK(right);
    sdk::Transform3DValue pose;pose.position.x=-1.2f;OK(renderer->set_transform(left,pose,error));
    pose.position.x=1.2f;OK(renderer->set_transform(right,pose,error));configure(*renderer);
    // Locate each projected instance through its own prepared view.
    OK(renderer->render_instances(frame.surface,&left,1,error));frame.check_guards();
    const std::vector<uint16_t> red_view(frame.storage.begin()+Frame::guard_words,frame.storage.end()-Frame::guard_words);
    const auto red_stats=analyze(red_view,frame.width);CHECK(red_stats.red_pixels>10);
    OK(renderer->render_instances(frame.surface,&right,1,error));frame.check_guards();
    const std::vector<uint16_t> blue_view(frame.storage.begin()+Frame::guard_words,frame.storage.end()-Frame::guard_words);
    const auto blue_stats=analyze(blue_view,frame.width);CHECK(blue_stats.blue_pixels>10);
    const size_t left_pixel=size_t(frame.height/2)*frame.width+size_t(red_stats.center_x());
    const size_t right_pixel=size_t(frame.height/2)*frame.width+size_t(blue_stats.center_x());
    for(unsigned repeat=0;repeat<16;++repeat) {
        const auto image=frame.capture(*renderer);
        CHECK((image[left_pixel]&31u)>(image[left_pixel]>>11));
        CHECK((image[right_pixel]>>11)>(image[right_pixel]&31u));
    }
    sdk::MeshRenderOptions3D filtered;
    filtered.filter=sdk::TextureFilter3D::PixelArt;
    const auto allocations=heap_allocations;
    const auto resources=renderer->stats();
    for(unsigned repeat=0;repeat<8;++repeat) {
        filtered.texture_mapping=repeat&1 ? sdk::TextureMapping3D::Affine : sdk::TextureMapping3D::Perspective;
        OK(renderer->set_render_options(left,filtered,error));
        OK(renderer->render(frame.surface,error));
        const auto* image=frame.storage.data()+Frame::guard_words;
        CHECK((image[left_pixel]&31u)>(image[left_pixel]>>11));
        CHECK((image[right_pixel]>>11)>(image[right_pixel]&31u));
    }
    CHECK(heap_allocations==allocations);same_stats(resources,renderer->stats());frame.check_guards();
    // An explicit untextured material must not inherit the shared mesh's texture.
    OK(renderer->set_material(left,{}, {0,255,0},error));
    for(unsigned repeat=0;repeat<16;++repeat) {
        const auto image=frame.capture(*renderer);
        CHECK(((image[left_pixel]>>5)&63u)>(image[left_pixel]&31u));
        CHECK(((image[left_pixel]>>5)&63u)>(image[left_pixel]>>11));
        CHECK((image[right_pixel]>>11)>(image[right_pixel]&31u));
    }
}
void depth_capture_is_opt_in_and_reports_view_depth() {
    auto renderer=session();Frame frame;sdk::Error3D error;
    CHECK(renderer->depth_capture()==nullptr);
    const auto mesh=renderer->create_mesh(quad_view(),error);CHECK(mesh);
    const auto instance=renderer->create_instance(mesh,{},error);CHECK(instance);
    configure(*renderer);
    OK(renderer->set_depth_capture(true,error));
    const uint16_t* depth=renderer->depth_capture();CHECK(depth!=nullptr);
    OK(renderer->render_instances(frame.surface,&instance,1,error));frame.check_guards();
    // The quad at z=0 seen from z=-5 with near plane 0.1: 32766 * 0.1 / 5.
    const size_t centre=size_t(frame.height/2)*frame.width+size_t(frame.width/2);
    CHECK(std::abs(int(depth[centre])-655)<=7);
    // Background has no surface.
    CHECK(depth[0]==0);
    // Capture keeps its buffer across renders; disabling frees it.
    OK(renderer->render_instances(frame.surface,nullptr,0,error));
    CHECK(renderer->depth_capture()==depth&&depth[centre]==0);
    OK(renderer->set_depth_capture(false,error));
    CHECK(renderer->depth_capture()==nullptr);
}
void dynamic_mesh_updates_positions_and_normals_in_place_without_allocating() {
    auto renderer=session();Frame frame;sdk::Error3D error;
    configure(*renderer);
    // Match quad_view()'s upright quad at z=0, seen from z=-5 looking toward +z.
    const sdk::Vertex3D rest[4]={
        {{-1,-1,0},{0,0,-1},0,0},
        {{1,-1,0},{0,0,-1},1,0},
        {{1,1,0},{0,0,-1},1,1},
        {{-1,1,0},{0,0,-1},0,1},
    };
    const uint32_t indices[6]={0,1,2,0,2,3};
    const sdk::Mesh3DView view{rest,4,indices,6,nullptr};

    const auto static_mesh=renderer->create_mesh(view,error);CHECK(static_mesh);
    const auto dynamic_mesh=renderer->create_dynamic_mesh(view,error);CHECK(dynamic_mesh);
    const auto static_inst=renderer->create_instance(static_mesh,{},error);CHECK(static_inst);
    const auto dynamic_inst=renderer->create_instance(dynamic_mesh,{},error);CHECK(dynamic_inst);
    OK(renderer->set_material(static_inst,{},{220,180,140},error));
    OK(renderer->set_material(dynamic_inst,{},{220,180,140},error));
    const sdk::Transform3DValue identity{};
    OK(renderer->set_transform(static_inst,identity,error));
    OK(renderer->set_transform(dynamic_inst,identity,error));

    const auto capture_one=[&](sdk::Instance3D inst) {
        OK(renderer->render_instances(frame.surface,&inst,1,error));
        frame.check_guards();
        const auto* p=frame.storage.data()+Frame::guard_words;
        return std::vector<uint16_t>(p,p+size_t(frame.width)*frame.height);
    };
    const auto lit=[](const std::vector<uint16_t>& pixels) {
        size_t count=0;
        for(uint16_t p:pixels) if(p!=0) ++count;
        return count;
    };

    // Rest pose must match the static mesh's rendered pixels.
    const auto static_pixels=capture_one(static_inst);
    const auto dynamic_pixels=capture_one(dynamic_inst);
    CHECK(static_pixels==dynamic_pixels);
    CHECK(lit(dynamic_pixels)>0);

    // Move the quad +3m in x (well past the rest extent) inside a zero-allocation window.
    const sdk::Vec3D shifted_pos[4]={{2,-1,0},{4,-1,0},{4,1,0},{2,1,0}};
    const sdk::Vec3D rest_nrm[4]={{0,0,-1},{0,0,-1},{0,0,-1},{0,0,-1}};
    {
        const auto before=heap_allocations;
        OK(renderer->update_dynamic_mesh(dynamic_mesh,shifted_pos,rest_nrm,4,error));
        CHECK(heap_allocations==before);
    }
    const auto shifted_pixels=capture_one(dynamic_inst);
    CHECK(shifted_pixels!=dynamic_pixels);
    CHECK(lit(shifted_pixels)>0);

    // Turning normals away from the directional light must change the lit pixels in place.
    const sdk::Vec3D rest_pos[4]={{-1,-1,0},{1,-1,0},{1,1,0},{-1,1,0}};
    const sdk::Vec3D turned_nrm[4]={{0,0,1},{0,0,1},{0,0,1},{0,0,1}};
    OK(renderer->update_dynamic_mesh(dynamic_mesh,rest_pos,turned_nrm,4,error));
    const auto dark_pixels=capture_one(dynamic_inst);
    CHECK(dark_pixels!=dynamic_pixels);

    // Restoring rest positions and normals reproduces the exact rest-pose pixels.
    OK(renderer->update_dynamic_mesh(dynamic_mesh,rest_pos,rest_nrm,4,error));
    CHECK(capture_one(dynamic_inst)==dynamic_pixels);

    // Refusals are transactional and leave the mesh untouched.
    CHECK(!renderer->update_dynamic_mesh(static_mesh,rest_pos,rest_nrm,4,error)&&error==sdk::Error3D::InvalidMesh);
    CHECK(!renderer->update_dynamic_mesh(dynamic_mesh,rest_pos,rest_nrm,3,error)&&error==sdk::Error3D::InvalidMesh);
    const sdk::Vec3D zero_nrm[4]={{0,0,0},{0,0,-1},{0,0,-1},{0,0,-1}};
    CHECK(!renderer->update_dynamic_mesh(dynamic_mesh,rest_pos,zero_nrm,4,error)&&error==sdk::Error3D::InvalidMesh);
    const sdk::Vec3D zero_pos[4]={{0,0,0},{0,0,0},{0,0,0},{0,0,0}};
    CHECK(!renderer->update_dynamic_mesh(dynamic_mesh,zero_pos,rest_nrm,4,error)&&error==sdk::Error3D::InvalidMesh);
    CHECK(capture_one(dynamic_inst)==dynamic_pixels);

    // Destroying the instance and mesh releases the dynamic buffers cleanly.
    OK(renderer->destroy(dynamic_inst,error));
    OK(renderer->destroy(dynamic_mesh,error));
    CHECK(!renderer->update_dynamic_mesh(dynamic_mesh,rest_pos,rest_nrm,4,error)&&error==sdk::Error3D::InvalidHandle);
}
}

void frustum_rejects_boxes_behind_the_near_plane_and_keeps_side_straddlers() {
    sdk::Camera3DValue camera;
    camera.position = {0, 0, 0};
    camera.target = {0, 0, 10};
    camera.fov_degrees = 90;
    camera.aspect_ratio = 1;
    camera.near_plane = 1;
    camera.far_plane = 50;
    const sdk::Frustum3D frustum(camera);
    CHECK(frustum.valid());
    // In front of the camera, but nearer than the near plane.
    CHECK(!frustum.intersects_box({-.2f, -.2f, .2f}, {.2f, .2f, .5f}));
    // Behind the camera.
    CHECK(!frustum.intersects_box({-1, -1, -5}, {1, 1, -2}));
    // At depth z the 90-degree view spans x in [-z, z]; this box crosses the -x side plane.
    CHECK(frustum.intersects_box({-12, -1, 9}, {-9, 1, 11}));
    // Entirely beyond that side plane.
    CHECK(!frustum.intersects_box({-15, -1, 9}, {-12, 1, 11}));
    // Past the far plane.
    CHECK(!frustum.intersects_box({-1, -1, 51}, {1, 1, 52}));
    camera.fov_degrees = 0;
    CHECK(!sdk::Frustum3D(camera).valid());
}

int main() {
    dynamic_mesh_updates_positions_and_normals_in_place_without_allocating();
    frustum_rejects_boxes_behind_the_near_plane_and_keeps_side_straddlers();
    depth_capture_is_opt_in_and_reports_view_depth();
    shared_mesh_instances_keep_independent_materials();
    directional_ground_shadows_are_opt_in_and_transactional();
    directional_shadows_preserve_shared_instance_and_affine_state();
    directional_shadows_clip_bands_and_respect_foreground_and_billboard_depth();
    directional_shadows_darken_ground_once_and_leave_depth_alone();
    directional_shadows_stay_off_props_walls_and_cutouts();
    directional_shadows_keep_chunked_source_and_shadow_caches_independent();
    input_copy_and_reference_lifetimes();
    actual_texture_light_transform_and_camera_pixels();
    fixed_buffer_projection_aspect_changes_geometry_and_culling();
    bounded_capacity_and_budget_failures_are_transactional();
    malformed_inputs_preserve_existing_resources();
    invalid_scene_values_preserve_rendered_state();
    invalid_surfaces_and_sdk_rgb565_clear();
    profile_extent_and_padded_surface_rendering();
    native_mesh_shallow_edges_stay_bounded();
    exclusivity_clear_recreation_and_foreign_handles();
    billboard_resources_updates_and_allocation_boundaries();
    billboard_cutout_black_mesh_depth_and_atlas_flip();
    mesh_cutout_keeps_black_and_does_not_occlude_through_holes();
    distant_textured_quad_does_not_wrap_depth_in_front_of_foreground();
    nearest_mesh_cutout_matches_mapped_color_and_depth_on_padded_rows();
    billboard_pixel_art_filter_preserves_details_and_atlas_bounds();
    billboard_alpha_ordering_coverage_and_opaque_depth();
    billboard_bottom_crop_preserves_top_texels_and_hides_pixels();
    billboard_bottom_crop_geometry_retains_original_anchor_and_axes();
    billboard_near_clipping_facing_and_ray_geometry();
    billboard_one_row_default_extent_stays_in_owned_storage();
    std::puts("Blit3D public API: ownership, validation, limits, sessions and real RGB565 rendering passed");
    return EXIT_SUCCESS;
}
