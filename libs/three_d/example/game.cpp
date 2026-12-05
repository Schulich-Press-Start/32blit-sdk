#include "32blit.hpp"
#include "three_d.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <memory>

namespace {
std::unique_ptr<sdk::Renderer3D> renderer;
std::array<sdk::Instance3D, 3> towers{};
sdk::Error3D error = sdk::Error3D::None;

constexpr uint16_t sdk_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return uint16_t((r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11));
}

// Face-local vertices give each side its own normal and a full checker tile.
constexpr sdk::Vertex3D cube_vertices[] = {
    {{-.5f,-.5f,-.5f},{0,0,-1},0,1}, {{-.5f,.5f,-.5f},{0,0,-1},0,0},
    {{.5f,.5f,-.5f},{0,0,-1},1,0}, {{.5f,-.5f,-.5f},{0,0,-1},1,1},
    {{.5f,-.5f,.5f},{0,0,1},0,1}, {{.5f,.5f,.5f},{0,0,1},0,0},
    {{-.5f,.5f,.5f},{0,0,1},1,0}, {{-.5f,-.5f,.5f},{0,0,1},1,1},
    {{-.5f,-.5f,.5f},{-1,0,0},0,1}, {{-.5f,.5f,.5f},{-1,0,0},0,0},
    {{-.5f,.5f,-.5f},{-1,0,0},1,0}, {{-.5f,-.5f,-.5f},{-1,0,0},1,1},
    {{.5f,-.5f,-.5f},{1,0,0},0,1}, {{.5f,.5f,-.5f},{1,0,0},0,0},
    {{.5f,.5f,.5f},{1,0,0},1,0}, {{.5f,-.5f,.5f},{1,0,0},1,1},
    {{-.5f,.5f,-.5f},{0,1,0},0,1}, {{-.5f,.5f,.5f},{0,1,0},0,0},
    {{.5f,.5f,.5f},{0,1,0},1,0}, {{.5f,.5f,-.5f},{0,1,0},1,1},
    {{-.5f,-.5f,.5f},{0,-1,0},0,1}, {{-.5f,-.5f,-.5f},{0,-1,0},0,0},
    {{.5f,-.5f,-.5f},{0,-1,0},1,0}, {{.5f,-.5f,.5f},{0,-1,0},1,1}
};
constexpr uint32_t cube_indices[] = {
    0,1,2, 0,2,3, 4,5,6, 4,6,7, 8,9,10, 8,10,11,
    12,13,14, 12,14,15, 16,17,18, 16,18,19, 20,21,22, 20,22,23
};
constexpr sdk::Vertex3D floor_vertices[] = {
    {{-3,-1,-2},{0,1,0},0,0}, {{-3,-1,3},{0,1,0},0,4},
    {{3,-1,3},{0,1,0},4,4}, {{3,-1,-2},{0,1,0},4,0}
};
constexpr uint32_t floor_indices[] = {0,1,2, 0,2,3};

bool animate(uint32_t time) {
    const float seconds = float(time % 60000) * .001f;
    for(size_t i = 0; i < towers.size(); ++i) {
        const float phase = seconds * .7f + float(i) * 1.3f;
        sdk::Transform3DValue transform;
        transform.position = {float(i) * 1.7f - 1.7f,
                              -.1f + .25f * std::sin(phase * 1.7f),
                              i == 1 ? .6f : 0.f};
        transform.rotation_y = std::sin(phase * .5f);
        transform.rotation_w = std::cos(phase * .5f);
        transform.scale = {1.f, 1.4f, 1.f};
        if(!renderer->set_transform(towers[i], transform, error)) return false;
    }
    return renderer->set_point_light(0, {2.f * std::sin(seconds), 1.5f, -2.f},
                                    {255, 130, 55}, 6.f, .9f, error);
}

void draw_hud() {
    blit::screen.pen = blit::Pen(12, 18, 28, 225);
    blit::screen.rectangle(blit::Rect(0, 0, blit::screen.bounds.w, 28));
    blit::screen.pen = blit::Pen(245, 245, 230);
    blit::screen.text("Blit3D / RGB565", blit::minimal_font, blit::Point(4, 3));
    char text[96];
    if(error != sdk::Error3D::None) {
        std::snprintf(text, sizeof(text), "%s", sdk::error_text(error));
    } else if(renderer) {
        const auto stats = renderer->stats();
        std::snprintf(text, sizeof(text), "%u inst  %lu tris  %lu B",
                      unsigned(stats.instances), static_cast<unsigned long>(stats.submitted_triangles),
                      static_cast<unsigned long>(stats.resource_bytes));
    } else {
        std::snprintf(text, sizeof(text), "No rendering session");
    }
    blit::screen.text(text, blit::minimal_font, blit::Point(4, 15));
}
}

void init() {
    renderer.reset();
    if(!blit::set_screen_mode(blit::ScreenMode::hires, blit::PixelFormat::RGB565,
                             blit::Size(sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height()))) {
        error = sdk::Error3D::InvalidSurface;
        return;
    }
    sdk::Config3D config;
    config.max_meshes = 2;
    config.max_textures = 1;
    config.max_instances = 4;
    config.resource_budget_bytes = 8 * 1024;
    config.clear_color = {20, 30, 48};
    renderer = sdk::Renderer3D::create(config, error);
    if(!renderer) return;

    // Creation copies these local pixels; no source texture lifetime is needed.
    std::array<uint16_t, 32 * 32> checker{};
    for(size_t y = 0; y < 32; ++y)
        for(size_t x = 0; x < 32; ++x)
            checker[y * 32 + x] = ((x / 4 + y / 4) & 1u)
                ? sdk_rgb565(40, 110, 155) : sdk_rgb565(230, 220, 175);
    const auto texture = renderer->create_texture({checker.data(), 32, 32}, error);
    const auto cube = texture ? renderer->create_mesh({cube_vertices, 24, cube_indices, 36}, error) : sdk::Mesh3D{};
    const auto floor = cube ? renderer->create_mesh({floor_vertices, 4, floor_indices, 6}, error) : sdk::Mesh3D{};
    if(!texture || !cube || !floor) { renderer.reset(); return; }

    const auto ground = renderer->create_instance(floor, texture, error);
    if(!ground || !renderer->set_material(ground, texture, {180, 195, 220}, error)) {
        renderer.reset(); return;
    }
    const sdk::Color3D colors[] = {{255, 230, 190}, {175, 245, 255}, {255, 190, 220}};
    for(size_t i = 0; i < towers.size(); ++i) {
        towers[i] = renderer->create_instance(cube, texture, error);
        if(!towers[i] || !renderer->set_material(towers[i], texture, colors[i], error)) {
            renderer.reset(); return;
        }
    }
    sdk::Camera3DValue camera;
    camera.position = {5.f, 3.f, -8.f};
    camera.target = {0, 0, .4f};
    camera.up = {0, 1, 0};
    camera.fov_degrees = 55;
    camera.near_plane = .1f;
    camera.far_plane = 30;
    if(!renderer->set_camera(camera, error) ||
       !renderer->set_directional_light({-.4f, -1.f, .4f}, {215, 235, 255}, .8f, error) ||
       !animate(0)) renderer.reset();
}

void update(uint32_t time) {
    if(renderer && error == sdk::Error3D::None) animate(time);
}

void render(uint32_t) {
    if(!renderer || error != sdk::Error3D::None || !renderer->render(blit::screen, error)) {
        blit::screen.pen = blit::Pen(20, 30, 48);
        blit::screen.clear();
    }
    // Ordinary SDK 2D drawing is composited after the full 3D clear-and-draw pass.
    draw_hud();
}
