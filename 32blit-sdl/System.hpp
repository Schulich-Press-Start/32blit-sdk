#pragma once

#include "ActionInput.hpp"
#include "engine/input.hpp"
#include "engine/render_timing.hpp"
#include "engine/fps.hpp"
#ifndef __EMSCRIPTEN__
#include <atomic>
#endif

// Event-thread state. System protects it with the same mutex as other input.
// Edges survive render-only loops and are consumed by each actual Update.
class PointerInput {
public:
  void set(blit::Vec2 position, bool active, bool down) {
    cancel_update |= !active && (state.down || state.pressed || state.released);
    // Keep a cancelled drag cancelled until the physical button is released.
    if(!down) cancelled = false;
    if(!active && down) cancelled = true;
    down = active && down && !cancelled;
    state.pressed |= down && !state.down;
    state.released |= !down && state.down;
    if(active) state.position = position;
    state.active = active;
    state.down = down;
    if(!active) state.pressed = false;
  }

  blit::PointerState snapshot(bool consume_edges) {
    auto result = state;
    if(cancel_update) {
      result.active = result.down = result.pressed = false;
    }
    if(consume_edges) {
      state.pressed = state.released = false;
      cancel_update = false;
    } else {
      result.pressed = result.released = false;
    }
    return result;
  }

private:
  blit::PointerState state{};
  bool cancelled = false;
  bool cancel_update = false;
};

class System {
	public:
		static const Uint32 timer_event;
		static const Uint32 loop_event;

    static constexpr int default_width = 320;
    static constexpr int default_height = 240;

#ifndef __EMSCRIPTEN__
    static constexpr int lores_width = default_width / 2;
    static constexpr int lores_height = default_height / 2;
    static constexpr int max_panel_dimension = 4096;
#endif

    // Panel dimensions on native SDL; legacy game dimensions on the web.
		static int width;
		static int height;

    explicit System(bool show_fps = false);
		~System();

		void run();
		// false if the game thread was detached
		bool stop();

#ifndef __EMSCRIPTEN__
		int update_thread();
		int timer_thread();
#endif

		bool loop();

#ifdef __EMSCRIPTEN__
		Uint32 mode();
#else
    SDL_Rect frame_rect() const;
#endif
    Uint32 format();

		bool update_texture(SDL_Texture *);
		void notify_redraw();

		void set_joystick(int axis, float value);
		void set_tilt(int axis, float value);
		void set_keyboard_button(SDL_Scancode key, int button, bool state);
		void clear_action_keys();
		void set_controller_buttons(uint32_t pad, int button = 0, bool state = false);
    void set_pointer(blit::Vec2 position, bool active, bool down);
    // called immediately before the game's Update
    void publish_pointer();

	private:
		// caller holds m_input
		void set_button(int button, bool state);

		SDL_Thread *t_system_timer = nullptr;
		SDL_Thread *t_system_loop = nullptr;

		SDL_mutex *m_input = nullptr;

		SDL_sem *s_timer_wake = nullptr;
		SDL_sem *s_loop_update = nullptr;
		SDL_sem *s_loop_redraw = nullptr;
		SDL_sem *s_loop_ended = nullptr;

#ifdef __EMSCRIPTEN__
		bool running = false;
#else
    std::atomic<bool> running{false};
#endif

    blit::detail::RenderCadence render_cadence;
    const bool show_fps;
    blit::FrameRateCounter frame_rate;
#ifndef __EMSCRIPTEN__
    uint64_t frame_work_us = 0;
    std::atomic<uint64_t> active_work_started_us{0};
    std::atomic<uint64_t> completed_frame_work_us{0};
    std::atomic<uint64_t> render_deadline_us{0};
    std::atomic<uint64_t> frame_budget_us{16667};
    Uint32 last_budget_warning_time = 0;
    bool warned_frame_budget = false;
#endif

		// shadow input
		Uint32 shadow_buttons = 0;
		blit::ActionInput shadow_action_input;
    PointerInput shadow_pointer;
		float shadow_joystick[2] = {0, 0};
		float shadow_tilt[3] = {0, 0, 0};
};
