// SDL side of sdk::InputActions: SDL key and controller names, the live key and pad
// state, and reading binding files from the desktop filesystem.
#include "input_actions.hpp"
#include "ActionInput.hpp"

#include "engine/engine.hpp"

#include <SDL_gamecontroller.h>
#include <SDL_keyboard.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace sdk {
  bool InputActions::parse_physical(Device device, const char *physical, uint16_t &code) {
    switch(device) {
      case Device::Keyboard: {
        const int scancode = SDL_GetScancodeFromName(physical);
        if(scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_NUM_SCANCODES) return false;
        code = static_cast<uint16_t>(scancode);
        return true;
      }
      case Device::Gamepad: {
        const int button = SDL_GameControllerGetButtonFromString(physical);
        // ActionInput::pad holds one bit per button.
        if(button < 0 || button >= SDL_CONTROLLER_BUTTON_MAX || button >= 32) return false;
        code = static_cast<uint16_t>(button);
        return true;
      }
    }
    return false;
  }

  bool InputActions::physical_down(Binding binding) {
    const auto &input = blit::action_input();
    if(binding.device == Device::Keyboard) return input.keys[binding.physical];
    return (input.pad & (uint32_t{1} << binding.physical)) != 0;
  }

  bool InputActions::load(const std::string &path) {
    const char *name = path.empty() ? "<empty input bindings path>" : path.c_str();
    std::ifstream input;
    try {
      input.open(std::filesystem::u8path(path), std::ios::binary);
    } catch(const std::filesystem::filesystem_error &e) {
      blit::log(blit::LogLevel::Error, "%s: %s", name, e.what());
      return false;
    }
    if(!input) {
      blit::log(blit::LogLevel::Error, "%s: Cannot open input bindings file (missing or unreadable).", name);
      return false;
    }
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if(input.bad()) {
      blit::log(blit::LogLevel::Error, "%s: Cannot read input bindings file.", name);
      return false;
    }
    return load_text(text, path);
  }
}
