#include "SDL.h"
#include "Input.hpp"
#include "Multiplayer.hpp"
#include "Renderer.hpp"
#include "System.hpp"
#include "32blit.hpp"
#include "engine/api_private.hpp"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <gtest/gtest.h>

System *blit_system = nullptr;
Input *blit_input = nullptr;
Multiplayer *blit_multiplayer = nullptr;
const char *launch_path = nullptr;

namespace {
  std::atomic<unsigned> completed_renders{0}, updates{0}, altered_state{0};
  const blit::Rect game_clip(200, 150, 10, 10);
  const blit::Pen game_pen(13, 17, 19, 23);
  std::array<uint8_t, 320 * 240> mask_pixels{};
  blit::Surface game_mask(mask_pixels.data(), blit::PixelFormat::M, blit::Size(320, 240));

  class FrameRateSDL : public testing::TestWithParam<bool> {};
}

void init() {
  blit::set_screen_mode(blit::ScreenMode::hires);
  blit::set_render_rate(20);
  blit::api_data.tick_function_changed = true;
}

void update(uint32_t) { ++updates; }

void render(uint32_t) {
  if(completed_renders.load() &&
     (blit::screen.clip != game_clip || !(blit::screen.pen == game_pen) ||
      blit::screen.alpha != 11 || blit::screen.mask != &game_mask))
    ++altered_state;
  blit::screen.clip = blit::Rect(0, 0, 320, 240);
  blit::screen.alpha = 255;
  blit::screen.mask = nullptr;
  blit::screen.pen = blit::Pen(31, 63, 95);
  blit::screen.clear();
  blit::screen.clip = game_clip;
  blit::screen.alpha = 11;
  blit::screen.mask = &game_mask;
  blit::screen.pen = game_pen;
  ++completed_renders;
}

TEST_P(FrameRateSDL, WorkerCountsGameRendersAndNativeTextureContainsOptionalHud) {
  ASSERT_EQ(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER), 0) << SDL_GetError();
  const int old_width = System::width, old_height = System::height;
  System::width = 320;
  System::height = 240;
  auto *window = SDL_CreateWindow("32blit Render FPS regression", SDL_WINDOWPOS_UNDEFINED,
    SDL_WINDOWPOS_UNDEFINED, 640, 480, SDL_WINDOW_SHOWN);
  ASSERT_NE(window, nullptr) << SDL_GetError();
  {
    Renderer renderer(window, 320, 240);
    ASSERT_TRUE(renderer.ready()) << SDL_GetError();
    System system(GetParam());
    Input input(&system, &renderer);
    Multiplayer multiplayer(Multiplayer::Mode::Auto, "localhost");
    blit_system = &system;
    blit_input = &input;
    blit_multiplayer = &multiplayer;
    completed_renders = updates = altered_state = 0;
    std::vector<uint8_t> captured(320 * 240 * 3);
    const auto begin = SDL_GetTicks();
    const auto duration = GetParam() ? 1300u : 250u;
    unsigned presented = 0;
    system.run();
    while(SDL_GetTicks() - begin < duration) {
      SDL_Event event;
      if(!SDL_WaitEventTimeout(&event, 100))
        continue;
      if(event.type != System::loop_event)
        continue;
      renderer.update(&system);
      const auto renders_before_redraw = completed_renders.load();
      renderer.present();
      renderer.present();
      renderer.read_pixels(320, 240, SDL_PIXELFORMAT_RGB24, captured.data());
      EXPECT_EQ(completed_renders.load(), renders_before_redraw);
      system.notify_redraw();
      ++presented;
    }
    EXPECT_TRUE(system.stop());
    EXPECT_EQ(altered_state.load(), 0u);
    EXPECT_GT(presented, 2u);
    EXPECT_GT(updates.load(), completed_renders.load() * 3);
    const auto elapsed = SDL_GetTicks() - begin;
    const auto renders = completed_renders.load();
    EXPECT_GE(renders * 1000 / elapsed, 15u);
    EXPECT_LE(renders * 1000 / elapsed, 25u);

    std::vector<uint8_t> reference(320 * 240 * 3);
    blit::Surface label(reference.data(), blit::PixelFormat::RGB, blit::Size(320, 240));
    label.pen = blit::Pen(31, 63, 95);
    label.clear();
    if(GetParam()) {
      label.pen = blit::Pen(0, 0, 0);
      label.text("Render FPS", blit::minimal_font, blit::Point(3, 3));
      label.pen = blit::Pen(255, 255, 255);
      label.text("Render FPS", blit::minimal_font, blit::Point(2, 2));
    }
    const int label_width = label.measure_text("Render FPS", blit::minimal_font).w;
    for(int y = 2; y <= 2 + blit::minimal_font.char_h; ++y) {
      for(int x = 2; x < 2 + label_width; ++x) {
        const auto offset = (y * 320 + x) * 3;
        for(int channel = 0; channel < 3; ++channel)
          EXPECT_EQ(captured[offset + channel], reference[offset + channel]);
      }
    }
    if(GetParam()) {
      unsigned measured_tenths = 0;
      for(unsigned rate = 150; rate <= 250 && !measured_tenths; ++rate) {
        char text[32];
        std::snprintf(text, sizeof(text), "Render FPS %u.%u", rate / 10, rate % 10);
        label.pen = blit::Pen(31, 63, 95);
        label.clear();
        label.pen = blit::Pen(0, 0, 0);
        label.text(text, blit::minimal_font, blit::Point(3, 3));
        label.pen = blit::Pen(255, 255, 255);
        label.text(text, blit::minimal_font, blit::Point(2, 2));
        bool matches = true;
        for(int y = 2; y <= 2 + blit::minimal_font.char_h && matches; ++y)
          for(int x = 2; x < 120 && matches; ++x) {
            const auto offset = (y * 320 + x) * 3;
            for(int channel = 0; channel < 3; ++channel)
              matches &= captured[offset + channel] == reference[offset + channel];
          }
        if(matches)
          measured_tenths = rate;
      }
      EXPECT_GE(measured_tenths, 150u);
      EXPECT_LE(measured_tenths, 250u);
      std::printf("Native texture measured Render FPS %u.%u\n", measured_tenths / 10, measured_tenths % 10);
      if(const auto *path = std::getenv("BLIT_FPS_SCREENSHOT")) {
        auto *image = SDL_CreateRGBSurfaceWithFormatFrom(captured.data(), 320, 240, 24, 320 * 3, SDL_PIXELFORMAT_RGB24);
        EXPECT_NE(image, nullptr);
        if(image) {
          EXPECT_EQ(SDL_SaveBMP(image, path), 0) << SDL_GetError();
          SDL_FreeSurface(image);
        }
      }
    } else {
      EXPECT_EQ(captured, reference);
    }
    std::printf("Native SDL driver=%s fps=%s game_renders=%u updates=%u presents=%u elapsed_ms=%u\n",
      SDL_GetCurrentVideoDriver(), GetParam() ? "on" : "off", renders, updates.load(), presented * 2, elapsed);
    blit_system = nullptr;
    blit_input = nullptr;
    blit_multiplayer = nullptr;
  }
  SDL_DestroyWindow(window);
  System::width = old_width;
  System::height = old_height;
  SDL_Quit();
}

#ifdef _WIN32
TEST(RenderDriver, GamesUseDirect3D11UnlessTheEnvironmentChoosesAnother) {
  const auto *set = std::getenv("SDL_RENDER_DRIVER");
  const std::string outside = set ? set : "";
  const auto driver = [](const char *environment) -> std::string {
    SDL_setenv("SDL_RENDER_DRIVER", environment, 1);
    auto *window = SDL_CreateWindow("32blit render driver", 0, 0, 320, 240, SDL_WINDOW_HIDDEN);
    EXPECT_NE(window, nullptr) << SDL_GetError();
    SDL_RendererInfo info{};
    {
      Renderer renderer(window, 320, 240);
      EXPECT_TRUE(renderer.ready()) << SDL_GetError();
      EXPECT_TRUE(renderer.restore_textures()) << SDL_GetError();
      EXPECT_EQ(SDL_GetRendererInfo(SDL_GetRenderer(window), &info), 0);
    }
    SDL_DestroyWindow(window);
    return info.name ? info.name : "";
  };
  ASSERT_EQ(SDL_Init(SDL_INIT_VIDEO), 0) << SDL_GetError();
  // A session without a desktop has no Direct3D.
  bool available = false;
  for(int i = 0; i < SDL_GetNumRenderDrivers(); ++i) {
    SDL_RendererInfo info{};
    if(SDL_GetRenderDriverInfo(i, &info) != 0 || std::string(info.name) != "direct3d11") continue;
    auto *window = SDL_CreateWindow("32blit render driver", 0, 0, 320, 240, SDL_WINDOW_HIDDEN);
    auto *renderer = SDL_CreateRenderer(window, i, 0);
    available = renderer != nullptr;
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
  }
  const auto chosen = driver("software"), usual = driver("");
  // A name SDL does not know stands in for a driver that cannot start.
  const auto fallback = driver("none of them");
  SDL_setenv("SDL_RENDER_DRIVER", outside.c_str(), 1);
  SDL_Quit();
  EXPECT_EQ(chosen, "software");
  EXPECT_FALSE(fallback.empty());
  if(!available) GTEST_SKIP() << "No Direct3D 11 here; games use " << usual;
  EXPECT_EQ(usual, "direct3d11");
}
#endif

INSTANTIATE_TEST_SUITE_P(EnabledAndDisabled, FrameRateSDL, testing::Values(false, true));
