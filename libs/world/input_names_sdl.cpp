// Physical key and controller names from SDL, for the desktop SDL port and the editor.
// SDL's name tables need no SDL_Init, so the editor can list and check names without opening a device.
#include "input_bindings.hpp"

#include <SDL_gamecontroller.h>
#include <SDL_keyboard.h>

namespace sdk {
  namespace {
    // ActionInput::pad holds one bit per controller button.
    constexpr int gamepad_code_limit = SDL_CONTROLLER_BUTTON_MAX < 32 ? SDL_CONTROLLER_BUTTON_MAX : 32;

    int code_limit(InputDevice device) {
      return device == InputDevice::Keyboard ? SDL_NUM_SCANCODES : gamepad_code_limit;
    }
  }

  bool physical_code(InputDevice device, std::string_view name, uint16_t &code) {
    // SDL looks names up as C strings; every SDL key and button name is far shorter than this.
    char text[64];
    if(name.empty() || name.size() >= sizeof(text) || name.find('\0') != name.npos) return false;
    name.copy(text, name.size());
    text[name.size()] = '\0';
    const int value = device == InputDevice::Keyboard ? static_cast<int>(SDL_GetScancodeFromName(text))
                                                      : static_cast<int>(SDL_GameControllerGetButtonFromString(text));
    if(value <= (device == InputDevice::Keyboard ? SDL_SCANCODE_UNKNOWN : SDL_CONTROLLER_BUTTON_INVALID) ||
       value >= code_limit(device)) return false;
    code = static_cast<uint16_t>(value);
    return true;
  }

  const char *physical_name(InputDevice device, uint16_t code) {
    if(code >= code_limit(device)) return nullptr;
    const char *name = device == InputDevice::Keyboard ? SDL_GetScancodeName(static_cast<SDL_Scancode>(code))
                                                       : SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(code));
    // Only names that resolve back to the same code: SDL has scancodes without a name.
    uint16_t parsed = 0;
    return name && *name && physical_code(device, name, parsed) && parsed == code ? name : nullptr;
  }

  std::vector<const char *> physical_names(InputDevice device) {
    std::vector<const char *> names;
    for(int code = 0; code < code_limit(device); ++code) {
      if(const char *name = physical_name(device, static_cast<uint16_t>(code))) names.push_back(name);
    }
    return names;
  }
}
