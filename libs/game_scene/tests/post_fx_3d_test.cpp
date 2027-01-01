// The second core must not change a graded picture: every size, effect and lane count gives the same pixels.
#include "post_fx_3d.hpp"
#include "screen_layers_3d.hpp"
#include "graphics/surface.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"

#include <algorithm>
#include <random>
#include <thread>
#include <vector>

namespace {
  constexpr int largest_width = 352, largest_height = 264;

  struct Lanes {
    std::thread::id thread[2];
    int runs[2] = {};
  };
  void note_lane(void *context, int lane) {
    auto &lanes = *static_cast<Lanes *>(context);
    lanes.thread[lane] = std::this_thread::get_id();
    ++lanes.runs[lane];
  }

  void a_task_runs_once_on_each_lane(sdk::Renderer3D &renderer) {
    Lanes lanes;
    renderer.run_on_lanes(note_lane, &lanes);
    CHECK(lanes.runs[0] == 1 && lanes.runs[1] == 1);
    CHECK(lanes.thread[0] == std::this_thread::get_id());
    CHECK(sdk::Renderer3D::lanes() == BLIT3D_TEST_LANES);
    CHECK((lanes.thread[1] != lanes.thread[0]) == (BLIT3D_TEST_LANES == 2));
  }

  sdk::PostFx3D effects(int kind) {
    sdk::PostFx3D fx;
    fx.bloom_enabled = kind & 1;
    fx.bloom_threshold = .4f;
    fx.bloom_intensity = .9f;
    if(kind & 2) fx.vignette = .8f;
    if(kind & 4) { fx.exposure = .85f; fx.tint_b = 200; }
    // Strong enough to leave the byte-wide NEON path.
    if(kind == 8) { fx.exposure = 8; fx.bloom_enabled = true; fx.bloom_intensity = 4; }
    return fx;
  }

  void both_lanes_give_the_pixels_of_one(sdk::Renderer3D &renderer) {
    sdk::detail::PostFx3DPass alone, shared;
    alone.prepare(largest_width, largest_height);
    shared.prepare(largest_width, largest_height);
    std::mt19937 random(3);
    // Whole screens, a guard-band frame, and heights around every rounding of blocks and halves.
    std::vector<blit::Size> sizes{{160, 120}, {320, 240}, {352, 264}, {1, 40}};
    for(int height = 1; height <= 34; ++height) sizes.push_back({17 + height, height});
    for(const auto size : sizes) {
      const int stride = size.w + 3;
      std::vector<uint16_t> source(size_t(stride) * size.h);
      for(size_t i = 0; i < source.size(); ++i) source[i] = uint16_t((i / 23) % 3 ? random() & 0x39e7 : random());
      for(int kind = 0; kind <= 8; ++kind) {
        auto one = source, two = source;
        const auto draw = [&](sdk::detail::PostFx3DPass &pass, std::vector<uint16_t> &pixels, sdk::Renderer3D *lanes) {
          blit::Surface surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, size);
          surface.row_stride = uint16_t(stride * 2);
          const size_t before = test_support::allocations;
          CHECK(pass.apply(surface, effects(kind), lanes));
          CHECK(test_support::allocations == before);
        };
        draw(alone, one, nullptr);
        draw(shared, two, &renderer);
        CHECK(one == two);
        if(kind == 7 && size.h > 8 && size.w > 8) CHECK(one != source);
      }
    }
  }

  void both_lanes_draw_the_same_lens_flare(sdk::Renderer3D &renderer) {
    const blit::Size sizes[] = {{sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height()},
                                {sdk::Renderer3D::screen_width() / sdk::Renderer3D::output_scale(),
                                 sdk::Renderer3D::screen_height() / sdk::Renderer3D::output_scale()}};
    std::mt19937 random(9);
    sdk::detail::ScreenLayers3D layers;
    layers.camera.position = {0, 0, 5};
    layers.sky.enabled = true;
    layers.sky.lens_flare = 1;
    // The sun in the middle, in two corners, at an edge, and partly hidden.
    for(const sdk::Vec3D sun : {sdk::Vec3D{0, .01f, -1}, {-.45f, .3f, -1}, {.5f, .38f, -1}, {.1f, -.35f, -1}}) for(const float free : {1.f, .3f}) {
      layers.sky.sun = sun;
      layers.sun_visible = free;
      for(const auto size : sizes) {
        const int stride = size.w + 5;
        std::vector<uint16_t> source(size_t(stride) * size.h);
        for(auto &pixel : source) pixel = uint16_t(random() & 0x7bef);
        auto one = source, two = source;
        const auto draw = [&](std::vector<uint16_t> &pixels, sdk::Renderer3D *lanes) {
          blit::Surface surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, size);
          surface.row_stride = uint16_t(stride * 2);
          const size_t before = test_support::allocations;
          sdk::detail::draw_lens_flare3d(surface, layers, lanes);
          CHECK(test_support::allocations == before);
        };
        draw(one, nullptr);
        draw(two, &renderer);
        CHECK(one != source);
        CHECK(one == two);
      }
    }
  }
}

int main() {
  sdk::Config3D config;
  config.max_meshes = config.max_textures = config.max_instances = 1;
  sdk::Error3D error;
  const auto renderer = sdk::Renderer3D::create(config, error);
  CHECK(renderer);
  a_task_runs_once_on_each_lane(*renderer);
  both_lanes_give_the_pixels_of_one(*renderer);
  both_lanes_draw_the_same_lens_flare(*renderer);
}
