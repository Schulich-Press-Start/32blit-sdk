#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

class System;
class Renderer;

class Input {
	public:
		static std::map<int, int> keys;
		static std::map<int, int> buttons;

    static int find_key(int key);
		static int find_button(int button);

    explicit Input(System *system, Renderer *renderer);
    ~Input();

		// Input handlers return true if they handled the event
		bool handle_mouse(int button, bool state, int x, int y);
    void handle_mouse_motion(uint32_t buttons, int x, int y);
#ifndef __EMSCRIPTEN__
    void refresh_pointer();
    void handle_mouse_leave();
    void handle_focus_gained();
#endif
		bool handle_keyboard(const SDL_Keysym &key, bool state);
		void handle_controller_button(SDL_JoystickID instance_id, int button, bool state);
		bool handle_controller_motion(SDL_JoystickID instance_id, int axis, int value);
    bool handle_controller_accel(float data[3]);
    void handle_focus_lost();

    // controller specific functions
    void handle_controller_added(int joystick_index);
    void handle_controller_removed(SDL_JoystickID instance_id);

    void rumble_controllers(const float& volume);

private:
		System *target;
    Renderer *renderer;
#ifndef __EMSCRIPTEN__
    bool pointer_down = false;
    bool has_pointer = false;
    bool pointer_focused = true;
    void handle_pointer(bool down);
#endif

    struct GameController {
      SDL_GameController *handle;
      SDL_JoystickID instance_id;
      bool can_rumble;
      // SDL controller buttons, one bit per SDL_GameControllerButton
      uint32_t held_buttons = 0;
      // triggers past their threshold, as blit::Button bits
      uint32_t held_triggers = 0;
    };

    // std::mutex is missing from the MinGW win32 thread model, so SDL's own mutex guards the controllers.
    class ControllerMutex {
     public:
      ControllerMutex() : handle(SDL_CreateMutex()) {}
      ~ControllerMutex() { SDL_DestroyMutex(handle); }
      ControllerMutex(const ControllerMutex &) = delete;
      ControllerMutex &operator=(const ControllerMutex &) = delete;
      void lock() { SDL_LockMutex(handle); }
      void unlock() { SDL_UnlockMutex(handle); }

     private:
      SDL_mutex *handle;
    };

    // Hotplug runs on the event thread, but rumble runs on the game thread.
    ControllerMutex controllers_mutex;
    std::vector<GameController> game_controllers;

    void _virtual_analog(int, int, int, int);
		void _virtual_tilt(int, int, int, int);

    std::vector<GameController>::iterator find_controller(SDL_JoystickID instance_id);
    void handle_controller_trigger(SDL_JoystickID instance_id, uint32_t button, int value);
    uint32_t held_controller_buttons() const;
    uint32_t held_blit_buttons() const;

		bool left_ctrl = false;
};
