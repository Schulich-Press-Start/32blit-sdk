// A game that prints the largest screen it can have, which is the emulated panel, and ends.
#include "32blit.hpp"

#include <cstdio>
#include <cstdlib>

void init() {
  blit::Size panel(96, 96);
  while(blit::set_screen_mode(blit::ScreenMode::hires, blit::PixelFormat::RGB565, {panel.w + 1, panel.h})) ++panel.w;
  while(blit::set_screen_mode(blit::ScreenMode::hires, blit::PixelFormat::RGB565, {panel.w, panel.h + 1})) ++panel.h;
  std::printf("panel %dx%d\n", int(panel.w), int(panel.h));
  std::_Exit(0);
}
void update(uint32_t) {}
void render(uint32_t) {}
