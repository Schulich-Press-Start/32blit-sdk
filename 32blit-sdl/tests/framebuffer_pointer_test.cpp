// SDL window-pointer to framebuffer mapping. Built into blit_input_actions_tests,
// whose input_actions_test.cpp defines the engine API table for the program.
#include "../Renderer.hpp"
#include "../System.hpp"
#include "engine/api.hpp"
#include "graphics/screen_fit.hpp"

#include <gtest/gtest.h>
#include <limits>

TEST(FramebufferPointer, MapsLoresPanelPixelsToFramebufferPixels) {
  const SDL_Rect active{0, 0, 160, 120};
  const SDL_Rect panel{0, 0, 320, 240};
  blit::Vec2 position;
  ASSERT_TRUE(Renderer::map_pointer(active, panel, 0, 0, position));
  EXPECT_FLOAT_EQ(position.x, 0);
  EXPECT_FLOAT_EQ(position.y, 0);
  ASSERT_TRUE(Renderer::map_pointer(active, panel, 161, 121, position));
  EXPECT_FLOAT_EQ(position.x, 80);
  EXPECT_FLOAT_EQ(position.y, 60);
  ASSERT_TRUE(Renderer::map_pointer(active, panel, 319, 239, position));
  EXPECT_FLOAT_EQ(position.x, 159);
  EXPECT_FLOAT_EQ(position.y, 119);
}

TEST(FramebufferPointer, UsesTheSameFitAsCustomAspectRendering) {
  const SDL_Rect active{0, 0, 96, 96};
  const auto fit = blit::fit_screen({480, 272}, {active.w, active.h});
  const SDL_Rect panel{fit.x, fit.y, active.w * fit.scale, active.h * fit.scale};
  blit::Vec2 position;
  ASSERT_TRUE(Renderer::map_pointer(active, panel, panel.x, panel.y, position));
  EXPECT_FLOAT_EQ(position.x, 0);
  EXPECT_FLOAT_EQ(position.y, 0);
  ASSERT_TRUE(Renderer::map_pointer(active, panel, panel.x + panel.w - 1,
                                    panel.y + panel.h - 1, position));
  EXPECT_FLOAT_EQ(position.x, 95);
  EXPECT_FLOAT_EQ(position.y, 95);
  EXPECT_FALSE(Renderer::map_pointer(active, panel, panel.x - 1, panel.y, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, panel.x, panel.y - 1, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, panel.x + panel.w, panel.y, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, panel.x, panel.y + panel.h, position));
}

TEST(FramebufferPointer, KeepsFractionalLetterboxCoordinatesOutside) {
  const SDL_Rect active{0, 0, 320, 240};
  const SDL_Rect panel{0, 0, 320, 240};
  blit::Vec2 position(17, 23);
  EXPECT_FALSE(Renderer::map_pointer(active, panel, -0.25f, 12, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, 12, -0.25f, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, 320, 12, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, 12, 240, position));
  EXPECT_FLOAT_EQ(position.x, 17);
  EXPECT_FLOAT_EQ(position.y, 23);
  ASSERT_TRUE(Renderer::map_pointer(active, panel, 319.75f, 239.75f, position));
  EXPECT_FLOAT_EQ(position.x, 319);
  EXPECT_FLOAT_EQ(position.y, 239);
}

TEST(FramebufferPointer, RejectsUnreadyOrInvalidMappingWithoutChangingPosition) {
  const SDL_Rect active{0, 0, 160, 120};
  const SDL_Rect panel{0, 0, 320, 240};
  blit::Vec2 position(17, 23);
  EXPECT_FALSE(Renderer::map_pointer({}, panel, 10, 10, position));
  EXPECT_FALSE(Renderer::map_pointer(active, {}, 10, 10, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, std::numeric_limits<float>::quiet_NaN(), 10, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, 10, std::numeric_limits<float>::infinity(), position));
  EXPECT_FLOAT_EQ(position.x, 17);
  EXPECT_FLOAT_EQ(position.y, 23);
}

TEST(FramebufferPointer, FollowsChangedFramebufferDimensionsAndSourceOffsets) {
  blit::Vec2 position;
  const SDL_Rect panel{0, 0, 320, 240};
  ASSERT_TRUE(Renderer::map_pointer({0, 0, 160, 120}, panel, 160, 120, position));
  EXPECT_FLOAT_EQ(position.x, 80);
  EXPECT_FLOAT_EQ(position.y, 60);
  ASSERT_TRUE(Renderer::map_pointer({0, 0, 320, 240}, panel, 160, 120, position));
  EXPECT_FLOAT_EQ(position.x, 160);
  EXPECT_FLOAT_EQ(position.y, 120);
  ASSERT_TRUE(Renderer::map_pointer({8, 12, 160, 120}, panel, 160, 120, position));
  EXPECT_FLOAT_EQ(position.x, 88);
  EXPECT_FLOAT_EQ(position.y, 72);
}

TEST(FramebufferPointer, StartsInactiveAndHoverDoesNotCreateAnEdge) {
  PointerInput input;
  const auto initial = input.snapshot(true);
  EXPECT_FALSE(initial.active);
  EXPECT_FALSE(initial.down);
  EXPECT_FALSE(initial.pressed);
  EXPECT_FALSE(initial.released);
  input.set(blit::Vec2(12, 34), true, false);
  const auto hover = input.snapshot(true);
  EXPECT_TRUE(hover.active);
  EXPECT_FLOAT_EQ(hover.position.x, 12);
  EXPECT_FLOAT_EQ(hover.position.y, 34);
  EXPECT_FALSE(hover.down);
  EXPECT_FALSE(hover.pressed);
  EXPECT_FALSE(hover.released);
}

TEST(FramebufferPointer, ConsumesEdgesOnlyAtUpdateEvenAcrossRenderAndCatchup) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  for(int render = 0; render < 3; ++render) {
    const auto snapshot = input.snapshot(false);
    EXPECT_TRUE(snapshot.down);
    EXPECT_FALSE(snapshot.pressed);
    EXPECT_FALSE(snapshot.released);
  }
  const auto press = input.snapshot(true);
  EXPECT_TRUE(press.down);
  EXPECT_TRUE(press.pressed);
  EXPECT_FALSE(press.released);
  input.set(blit::Vec2(13, 35), true, true);
  const auto catchup = input.snapshot(true);
  EXPECT_TRUE(catchup.down);
  EXPECT_FALSE(catchup.pressed);
  EXPECT_FALSE(catchup.released);
  input.set(blit::Vec2(13, 35), true, false);
  EXPECT_TRUE(input.snapshot(true).released);
  EXPECT_FALSE(input.snapshot(true).released);
}

TEST(FramebufferPointer, RetainsACompleteClickBetweenUpdates) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  input.set(blit::Vec2(12, 34), true, false);
  const auto click = input.snapshot(true);
  EXPECT_TRUE(click.active);
  EXPECT_FALSE(click.down);
  EXPECT_TRUE(click.pressed);
  EXPECT_TRUE(click.released);
  const auto next = input.snapshot(true);
  EXPECT_FALSE(next.pressed);
  EXPECT_FALSE(next.released);
}

TEST(FramebufferPointer, OutsideOrFocusLossCancelsEvenWhenReenteredBeforeUpdate) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  ASSERT_TRUE(input.snapshot(true).pressed);
  input.set(blit::Vec2(), false, true);
  input.set(blit::Vec2(12, 34), true, true);
  const auto cancel = input.snapshot(true);
  EXPECT_FALSE(cancel.active);
  EXPECT_FALSE(cancel.down);
  EXPECT_FALSE(cancel.pressed);
  EXPECT_TRUE(cancel.released);
  const auto reentered = input.snapshot(true);
  EXPECT_TRUE(reentered.active);
  EXPECT_FALSE(reentered.down);
  EXPECT_FALSE(reentered.pressed);
  EXPECT_FALSE(reentered.released);
  input.set(blit::Vec2(12, 34), true, false);
  EXPECT_FALSE(input.snapshot(true).released);
  input.set(blit::Vec2(12, 34), true, true);
  EXPECT_TRUE(input.snapshot(true).pressed);
}

TEST(FramebufferPointer, CancelsAPendingPressRatherThanReportingAShortClick) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  input.set(blit::Vec2(), false, true);
  input.set(blit::Vec2(12, 34), true, false);
  const auto cancel = input.snapshot(true);
  EXPECT_FALSE(cancel.active);
  EXPECT_FALSE(cancel.down);
  EXPECT_FALSE(cancel.pressed);
  EXPECT_TRUE(cancel.released);
}

TEST(FramebufferPointer, FocusLossCancelsAReleasePendingForAnEarlierPress) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  ASSERT_TRUE(input.snapshot(true).pressed);
  input.set(blit::Vec2(12, 34), true, false);
  input.set(blit::Vec2(), false, false);
  input.set(blit::Vec2(12, 34), true, false);
  const auto cancel = input.snapshot(true);
  EXPECT_FALSE(cancel.active);
  EXPECT_FALSE(cancel.down);
  EXPECT_FALSE(cancel.pressed);
  EXPECT_TRUE(cancel.released);
  EXPECT_TRUE(input.snapshot(true).active);
}
