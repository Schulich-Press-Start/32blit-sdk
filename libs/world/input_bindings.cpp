#include "input_bindings.hpp"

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
  }

  BindingLine parse_binding_line(std::string_view line) {
    BindingLine result;
    trim_left(line);
    if(line.empty() || line.front() == '#') return result;
    result.kind = BindingLineKind::BadSyntax;
    if(line.find('\0') != line.npos) {
      result.error = "Unexpected NUL in input binding.";
      return result;
    }
    const auto action = take_word(line);
    const auto kind = take_word(line);
    if(kind.empty() || line.empty()) {
      result.error = "Expected: action keyboard|gamepad control, or action fallback BUTTON|none.";
      return result;
    }
    const bool fallback = kind == binding_fallback_word;
    if(kind == input_device_name(InputDevice::Gamepad)) result.device = InputDevice::Gamepad;
    else if(!fallback && kind != input_device_name(InputDevice::Keyboard)) {
      result.error = "Expected 'keyboard', 'gamepad' or 'fallback' after the action name.";
      return result;
    }
    result.action = action;
    result.physical = line.substr(0, line.find_last_not_of(whitespace) + 1);
    if(fallback) {
      if(result.physical == binding_fallback_none || button_from_name(result.physical, result.fallback)) {
        result.kind = BindingLineKind::Fallback;
      } else {
        result.kind = BindingLineKind::UnknownButton;
        result.error = "Unknown fallback button name.";
      }
    } else if(physical_code(result.device, result.physical, result.code)) {
      result.kind = BindingLineKind::Binding;
    } else {
      result.kind = BindingLineKind::UnknownName;
      result.error = result.device == InputDevice::Keyboard ? "Unknown key name." : "Unknown controller button name.";
    }
    return result;
  }
}
