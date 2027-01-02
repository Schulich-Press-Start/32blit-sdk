#pragma once

#include <cmath>
#include "SDL.h"
#include "types/vec2.hpp"

class System;

class Renderer {
	public:
		Renderer(SDL_Window *window, int width, int height);
		~Renderer();

#ifdef __EMSCRIPTEN__
		enum Mode {Stretch, KeepAspect, KeepPixels};

		void resize(int width, int height);
		void set_mode(Mode mode);
#else
		bool ready() const { return fb_texture && fb_565_texture; }
		// After SDL_RENDER_DEVICE_RESET: Direct3D 11 drops every texture. The next update fills them again.
		bool restore_textures();
    bool map_pointer(float x, float y, blit::Vec2 &position) const {
      return map_pointer(active_rect, panel_rect, x, y, position);
    }
    bool map_window_pointer(int x, int y, blit::Vec2 &position) const;
#endif
		void update(System *sys);
		void present();
		void read_pixels(int width, int height, Uint32 format, Uint8 *buffer);

    // SDL event coordinates already include window/DPI scaling. Undo only
    // the framebuffer-to-panel fit used by _render, including its borders.
    static bool map_pointer(const SDL_Rect &active, const SDL_Rect &panel,
                            float x, float y, blit::Vec2 &position) {
      if(active.w <= 0 || active.h <= 0 || panel.w <= 0 || panel.h <= 0 ||
         !std::isfinite(x) || !std::isfinite(y) ||
         x < panel.x || y < panel.y ||
         x >= panel.x + panel.w || y >= panel.y + panel.h)
        return false;
      position = blit::Vec2(active.x + std::floor((x - panel.x) * active.w / panel.w),
                            active.y + std::floor((y - panel.y) * active.h / panel.h));
      return true;
    }

	private:
		void create_textures();
		bool _render(SDL_Texture *target, SDL_Rect *destination);

		int sys_width, sys_height;
#ifdef __EMSCRIPTEN__
		int win_width, win_height;

    bool is_lores = false;
		Mode mode = KeepPixels;
#else
		SDL_Rect active_rect{};
		SDL_Rect panel_rect{};
    SDL_Window *window;
#endif
		SDL_Renderer *renderer = nullptr;

		SDL_Texture *fb_texture = nullptr;
		SDL_Texture *fb_565_texture = nullptr;
		SDL_Texture *current = nullptr;
};
