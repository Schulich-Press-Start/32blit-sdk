#include "SDL.h"

#include <algorithm>

#include "Input.hpp"
#include "engine/input.hpp"
#include "System.hpp"
#include "Renderer.hpp"

std::map<int, int> Input::keys = {
	// arrow keys
	{SDLK_DOWN,   blit::Button::DPAD_DOWN},
	{SDLK_UP,     blit::Button::DPAD_UP},
	{SDLK_LEFT,   blit::Button::DPAD_LEFT},
	{SDLK_RIGHT,  blit::Button::DPAD_RIGHT},

	// wasd
	{SDLK_w,       blit::Button::DPAD_UP},
	{SDLK_a,       blit::Button::DPAD_LEFT},
	{SDLK_s,       blit::Button::DPAD_DOWN},
	{SDLK_d,       blit::Button::DPAD_RIGHT},

	// action buttons
	{SDLK_z,       blit::Button::A},
	{SDLK_x,       blit::Button::B},
	{SDLK_c,       blit::Button::X},
	{SDLK_v,       blit::Button::Y},

	{SDLK_u,       blit::Button::A},
	{SDLK_i,       blit::Button::B},
	{SDLK_o,       blit::Button::X},
	{SDLK_p,       blit::Button::Y},

	// shoulder buttons, between the two hands
	{SDLK_g,       blit::Button::L},
	{SDLK_h,       blit::Button::R},
	{SDLK_b,       blit::Button::L2},
	{SDLK_n,       blit::Button::R2},

	// system buttons
	{SDLK_1,       blit::Button::HOME},
	{SDLK_2,       blit::Button::MENU},
	{SDLK_3,       blit::Button::JOYSTICK},

  {SDLK_ESCAPE,  blit::Button::MENU},
};

std::map<int, int> Input::buttons = {
	// dpad
	{SDL_CONTROLLER_BUTTON_DPAD_DOWN,   blit::Button::DPAD_DOWN},
	{SDL_CONTROLLER_BUTTON_DPAD_UP,     blit::Button::DPAD_UP},
	{SDL_CONTROLLER_BUTTON_DPAD_LEFT,   blit::Button::DPAD_LEFT},
	{SDL_CONTROLLER_BUTTON_DPAD_RIGHT,  blit::Button::DPAD_RIGHT},

	// action buttons
	{SDL_CONTROLLER_BUTTON_A,           blit::Button::A},
	{SDL_CONTROLLER_BUTTON_B,           blit::Button::B},
	{SDL_CONTROLLER_BUTTON_X,           blit::Button::X},
	{SDL_CONTROLLER_BUTTON_Y,           blit::Button::Y},

	// shoulder buttons; L2 and R2 are the triggers, which SDL reports as axes
	{SDL_CONTROLLER_BUTTON_LEFTSHOULDER,  blit::Button::L},
	{SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, blit::Button::R},

	// system buttons
	{SDL_CONTROLLER_BUTTON_BACK,        blit::Button::HOME},
	{SDL_CONTROLLER_BUTTON_START,       blit::Button::MENU},
	{SDL_CONTROLLER_BUTTON_LEFTSTICK,   blit::Button::JOYSTICK},
};

int Input::find_key(int key) {
	auto iter = keys.find(key);
	if (iter == keys.end()) return 0;
	else return iter->second;
}

int Input::find_button(int button) {
	auto iter = buttons.find(button);
	if (iter == buttons.end()) return 0;
	else return iter->second;
}

Input::Input(System *target, Renderer *renderer) : target(target), renderer(renderer) {
  // Open all joysticks as game controllers.
  const int count = SDL_NumJoysticks();
  for (int n = 0; n < count; ++n) {
    if (SDL_IsGameController(n)) {
      handle_controller_added(n);
    }
  }
}

Input::~Input() {
  for (const auto &controller : game_controllers) {
    SDL_GameControllerClose(controller.handle);
  }
}

bool Input::handle_mouse(int button, bool state, int x, int y) {
#ifndef __EMSCRIPTEN__
  if(button == SDL_BUTTON_LEFT)
    handle_pointer(state);
#endif

#ifdef __EMSCRIPTEN__
  int half_w = target->mode() ? target->width / 2 : target->width / 4;
  int half_h = target->mode() ? target->height / 2 : target->height / 4;
#else
  // SDL delivers mouse events in the renderer's logical panel coordinates.
  int half_w = target->width / 2;
  int half_h = target->height / 2;
#endif

	if (button == SDL_BUTTON_LEFT) {
		if (state) {
			if(left_ctrl){
				_virtual_tilt(x, y, half_w, half_h);
			} else {
				x = x - half_w;
				y = y - half_h;
				_virtual_analog(x, y, half_w, half_h);
			}
		} else {
			_virtual_analog(0, 0, half_w, half_h);
		}
		return true;
	}
	return false;
}

void Input::handle_mouse_motion(uint32_t buttons, int x, int y) {
  if(buttons & SDL_BUTTON_LMASK) {
    handle_mouse(SDL_BUTTON_LEFT, true, x, y);
  }
#ifndef __EMSCRIPTEN__
  else {
    handle_pointer(false);
  }
#endif
}

#ifndef __EMSCRIPTEN__
void Input::handle_pointer(bool down) {
  has_pointer = true;
  pointer_down = down;
  refresh_pointer();
}

void Input::refresh_pointer() {
  if(!has_pointer)
    return;
  if(!pointer_focused) {
    target->set_pointer(blit::Vec2(), false, pointer_down);
    return;
  }
  // SDL's integer event scaling truncates small negative letterbox coordinates
  // to zero. Raw window coordinates preserve those bounds and also keep a
  // stationary pointer correct after resize, framebuffer changes and high DPI.
  int x, y;
  SDL_GetMouseState(&x, &y);
  blit::Vec2 position;
  const bool active = renderer->map_window_pointer(x, y, position);
  target->set_pointer(position, active, pointer_down);
}

void Input::handle_focus_gained() {
  pointer_focused = true;
  refresh_pointer();
}

void Input::handle_mouse_leave() {
  has_pointer = false;
  target->set_pointer(blit::Vec2(), false, pointer_down);
  if(pointer_down) {
    target->set_joystick(0, 0);
    target->set_joystick(1, 0);
  }
}
#endif

bool Input::handle_keyboard(const SDL_Keysym &key, bool state) {
	const int blit_button = find_key(key.sym);
	target->set_keyboard_button(key.scancode, blit_button, state);
	if (blit_button) {
		return true;
	} else if (key.sym == SDLK_LCTRL) {
		left_ctrl = state;
		return true;
	}
	return false;
}

void Input::handle_controller_button(SDL_JoystickID instance_id, int button, bool state) {
  static_assert(SDL_CONTROLLER_BUTTON_MAX <= 32, "Action input pad mask must hold all SDL controller buttons");
  const int blit_button = find_button(button);

  std::lock_guard<ControllerMutex> lock(controllers_mutex);
  const auto controller = find_controller(instance_id);
  if (controller != game_controllers.end() && button >= 0 && button < SDL_CONTROLLER_BUTTON_MAX) {
    const uint32_t bit = uint32_t{1} << button;
    if (state) {
      controller->held_buttons |= bit;
    } else {
      controller->held_buttons &= ~bit;
    }
  } else if (!blit_button) {
    return;
  }

  target->set_controller_buttons(held_controller_buttons(), blit_button, state);
}

void Input::handle_controller_trigger(SDL_JoystickID instance_id, uint32_t button, int value) {
  // A trigger runs from 0 to 32767. It goes down at half travel and comes up below a quarter, so a finger
  // resting near either point cannot make the button flicker.
  constexpr int press_at = 16384, release_below = 8192;

  std::lock_guard<ControllerMutex> lock(controllers_mutex);
  const auto controller = find_controller(instance_id);
  if (controller == game_controllers.end()) {
    return;
  }

  const bool was_down = (controller->held_triggers & button) != 0;
  const bool down = value >= (was_down ? release_below : press_at);
  if (down == was_down) {
    return;
  }

  controller->held_triggers ^= button;
  target->set_controller_buttons(held_controller_buttons(), button, (held_blit_buttons() & button) != 0);
}

bool Input::handle_controller_motion(SDL_JoystickID instance_id, int axis, int value) {
	float fvalue = value / 32768.0f;
	switch(axis) {
		case SDL_CONTROLLER_AXIS_LEFTX:
			target->set_joystick(0, fvalue);
			return true;
		case SDL_CONTROLLER_AXIS_LEFTY:
			target->set_joystick(1, fvalue);
			return true;
		case SDL_CONTROLLER_AXIS_RIGHTX:
			target->set_tilt(0, fvalue);
			return true;
		case SDL_CONTROLLER_AXIS_RIGHTY:
			target->set_tilt(1, fvalue);
			return true;
		case SDL_CONTROLLER_AXIS_TRIGGERLEFT:
			handle_controller_trigger(instance_id, blit::Button::L2, value);
			return true;
		case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
			handle_controller_trigger(instance_id, blit::Button::R2, value);
			return true;
		default:
			break;
	}
	return false;
}

bool Input::handle_controller_accel(float data[3]) {
  target->set_tilt(0, -data[0]);
  target->set_tilt(1, -data[2]);
  target->set_tilt(2,  data[1]);
  return true;
}

void Input::handle_focus_lost() {
  left_ctrl = false;
  target->clear_action_keys();
  #ifndef __EMSCRIPTEN__
  pointer_focused = false;
  handle_mouse_leave();
  #endif
}

void Input::handle_controller_added(int joystick_index) {
  auto *handle = SDL_GameControllerOpen(joystick_index);
  if (!handle) {
    return;
  }

  const auto instance_id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(handle));
  std::lock_guard<ControllerMutex> lock(controllers_mutex);
  if (instance_id < 0 || find_controller(instance_id) != game_controllers.end()) {
    // SDL can also enqueue an add event for a controller opened at startup.
    SDL_GameControllerClose(handle);
    return;
  }

  // Welcome rumble to test if it can rumble.
  const bool can_rumble = SDL_GameControllerRumble(handle, 0xFFFF, 0xFFFF, 200) == 0;

#if SDL_VERSION_ATLEAST(2, 0, 14)
  // Enable accelerometer if present.
  SDL_GameControllerSetSensorEnabled(handle, SDL_SENSOR_ACCEL, SDL_TRUE);
#endif

  game_controllers.push_back({handle, instance_id, can_rumble});
}

void Input::handle_controller_removed(SDL_JoystickID instance_id) {
  std::lock_guard<ControllerMutex> lock(controllers_mutex);
  const auto controller = find_controller(instance_id);
  if (controller == game_controllers.end()) {
    return;
  }

  // No release events follow, so let go of everything that only this controller held.
  auto *handle = controller->handle;
  const uint32_t held_before = held_blit_buttons();
  game_controllers.erase(controller);
  target->set_controller_buttons(held_controller_buttons(), held_before & ~held_blit_buttons(), false);
  SDL_GameControllerClose(handle);
}

void Input::rumble_controllers(const float& volume) {
  if (volume > 0) {
    const auto frequency = volume * 0xFFFF;
    std::lock_guard<ControllerMutex> lock(controllers_mutex);
    for (const auto &controller : game_controllers) {
      if (controller.can_rumble) {
        SDL_GameControllerRumble(controller.handle, frequency, frequency, 50);
      }
    }
  }
}

void Input::_virtual_tilt(int x, int y, int half_w, int half_h) {
	float z = 80.0f;
	x = x - half_w;
	y = y - half_h;
	blit::Vec3 shadow_tilt(x, y, z);
	shadow_tilt.normalize();
	target->set_tilt(0, shadow_tilt.x);
	target->set_tilt(1, shadow_tilt.y);
	target->set_tilt(2, shadow_tilt.z);
}

void Input::_virtual_analog(int x, int y, int half_w, int half_h) {
	float jx = (float)x / half_w;
	float jy = (float)y / half_h;
	target->set_joystick(0, jx);
	target->set_joystick(1, jy);
}

std::vector<Input::GameController>::iterator Input::find_controller(SDL_JoystickID instance_id) {
  return std::find_if(game_controllers.begin(), game_controllers.end(), [instance_id](const GameController &controller) {
    return controller.instance_id == instance_id;
  });
}

uint32_t Input::held_blit_buttons() const {
  uint32_t held = 0;
  for (const auto &controller : game_controllers) {
    held |= controller.held_triggers;
  }
  const uint32_t pad = held_controller_buttons();
  for (const auto &mapping : buttons) {
    if (pad & (uint32_t{1} << mapping.first)) {
      held |= mapping.second;
    }
  }
  return held;
}

uint32_t Input::held_controller_buttons() const {
  uint32_t held = 0;
  for (const auto &controller : game_controllers) {
    held |= controller.held_buttons;
  }
  return held;
}
