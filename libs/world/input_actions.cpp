#include "input_actions.hpp"

#include "engine/api.hpp"
#include "engine/engine.hpp"

#include <utility>

namespace sdk {
  namespace {
    constexpr std::string_view whitespace = " \t\r\v\f";

    void trim_left(std::string_view &text) {
      const auto first = text.find_first_not_of(whitespace);
      text.remove_prefix(first == text.npos ? text.size() : first);
    }

    std::string_view take_word(std::string_view &text) {
      const auto end = text.find_first_of(whitespace);
      const auto word = text.substr(0, end);
      text.remove_prefix(word.size());
      trim_left(text);
      return word;
    }

    bool fail(const std::string &path, unsigned line_number, const char *reason) {
      const char *name = path.empty() ? "<empty input bindings path>" : path.c_str();
      if(line_number) blit::log(blit::LogLevel::Error, "%s:%u: %s", name, line_number, reason);
      else blit::log(blit::LogLevel::Error, "%s: %s", name, reason);
      return false;
    }
  }

  InputActions::Handle InputActions::find(std::string_view name) const {
    for(std::size_t i = 0; i < entries_.size(); ++i) {
      if(std::string_view(entries_[i].name) == name) return Handle(i);
    }
    return {};
  }

  InputActions::Handle InputActions::action(std::string_view name) {
    const auto handle = find(name);
    if(handle != Handle{}) return handle;
    entries_.push_back({std::string(name), {}});
    return Handle(entries_.size() - 1);
  }

  InputActions::Handle InputActions::action(std::string_view name, blit::Button fallback) {
    const auto handle = action(name);
    entries_[handle.index_].fallback = fallback;
    return handle;
  }

  bool InputActions::bind(Handle action, Device device, const char *physical) {
    if(action.index_ >= entries_.size() || !physical || !*physical) return false;
    uint16_t code = 0;
    if(!parse_physical(device, physical, code)) return false;
    auto &bindings = entries_[action.index_].bindings;
    for(const auto &binding : bindings) {
      if(binding.device == device && binding.physical == code) return true;
    }
    bindings.push_back({code, device});
    return true;
  }

  bool InputActions::load_text(std::string_view text, const std::string &path) {
    // Parsed into a scratch map so a bad row leaves the current bindings untouched.
    InputActions staged;
    std::string physical;
    unsigned line_number = 0;
    while(!text.empty()) {
      ++line_number;
      const auto end = text.find('\n');
      std::string_view row = text.substr(0, end);
      text.remove_prefix(end == text.npos ? text.size() : end + 1);
      if(line_number == 1 && row.substr(0, 3) == "\xef\xbb\xbf") row.remove_prefix(3);
      trim_left(row);
      if(row.empty() || row.front() == '#') continue;
      if(row.find('\0') != row.npos) return fail(path, line_number, "Unexpected NUL in input binding.");
      const auto name = take_word(row);
      const auto device = take_word(row);
      if(device.empty() || row.empty()) return fail(path, line_number, "Expected: action keyboard|gamepad physical name.");
      Device type = Device::Keyboard;
      if(device == "gamepad") type = Device::Gamepad;
      else if(device != "keyboard") return fail(path, line_number, "Expected device 'keyboard' or 'gamepad'.");
      physical.assign(row.substr(0, row.find_last_not_of(whitespace) + 1));
      if(!staged.bind(staged.action(name), type, physical.c_str())) {
        blit::log(blit::LogLevel::Error, "%s:%u: Unknown %s name '%s'.", path.c_str(), line_number,
                  type == Device::Keyboard ? "key" : "controller button", physical.c_str());
        return false;
      }
    }

    for(auto &entry : entries_) entry.bindings.clear();
    for(auto &entry : staged.entries_) {
      const auto handle = find(entry.name);
      if(handle == Handle{}) entries_.push_back(std::move(entry));
      else entries_[handle.index_].bindings = std::move(entry.bindings);
    }
    return true;
  }

  void InputActions::update() {
    const uint32_t held_buttons = blit::buttons.state;
    for(auto &entry : entries_) {
      bool active = false;
      if(entry.bindings.empty()) {
        active = (held_buttons & entry.fallback) != 0;
      } else {
        for(const auto &binding : entry.bindings) {
          if(physical_down(binding)) {
            active = true;
            break;
          }
        }
      }
      const bool was_active = (entry.state & Down) != 0;
      uint8_t next = 0;
      if(active && was_active) next = Down;
      else if(active) next = Down | Pressed;
      else if(was_active) next = Released;
      entry.state = next;
    }
  }
}
