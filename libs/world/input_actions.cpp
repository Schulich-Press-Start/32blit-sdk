#include "input_actions.hpp"

#include "engine/api.hpp"
#include "engine/engine.hpp"

#include <utility>

namespace sdk {
  namespace {
    const char *label(const std::string &path) { return path.empty() ? "<empty input bindings path>" : path.c_str(); }

    bool fail(const std::string &path, unsigned line_number, const char *reason) {
      blit::log(blit::LogLevel::Error, "%s:%u: %s", label(path), line_number, reason);
      return false;
    }

    bool fail_name(const std::string &path, unsigned line_number, const char *what, std::string_view name) {
      blit::log(blit::LogLevel::Error, "%s:%u: %s '%.*s'.", label(path), line_number, what,
                static_cast<int>(name.size()), name.data());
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
    entries_[handle.index_].code_fallback = fallback;
    return handle;
  }

  void InputActions::add_binding(Entry &entry, Binding binding) {
    for(const auto &existing : entry.bindings) {
      if(existing.device == binding.device && existing.physical == binding.physical) return;
    }
    entry.bindings.push_back(binding);
  }

  bool InputActions::bind(Handle action, Device device, const char *physical) {
    if(action.index_ >= entries_.size() || !physical) return false;
    uint16_t code = 0;
    if(!physical_code(device, physical, code)) return false;
    add_binding(entries_[action.index_], {code, device});
    return true;
  }

  bool InputActions::load_text(std::string_view text, const std::string &path) {
    // Parsed into a scratch map so a bad row leaves the current bindings untouched.
    InputActions staged;
    const bool physical = has_physical_bindings();
    unsigned line_number = 0;
    while(!text.empty()) {
      ++line_number;
      const auto end = text.find('\n');
      std::string_view row = text.substr(0, end);
      text.remove_prefix(end == text.npos ? text.size() : end + 1);
      if(line_number == 1 && row.substr(0, 3) == "\xef\xbb\xbf") row.remove_prefix(3);
      const auto line = parse_binding_line(row);
      switch(line.kind) {
        case BindingLineKind::Ignored: continue;
        case BindingLineKind::Binding:
        case BindingLineKind::Fallback: break;
        case BindingLineKind::BadSyntax: return fail(path, line_number, line.error);
        case BindingLineKind::UnknownButton: return fail_name(path, line_number, "Unknown fallback button", line.physical);
        case BindingLineKind::UnknownName:
          // Without physical bindings the port cannot check key names, and the row would not apply anyway.
          if(!physical) break;
          return fail_name(path, line_number, line.device == Device::Keyboard ? "Unknown key name" : "Unknown controller button name",
                           line.physical);
      }
      auto &entry = staged.entries_[staged.action(line.action).index_];
      if(line.kind == BindingLineKind::Binding) {
        add_binding(entry, {line.code, line.device});
      } else if(line.kind == BindingLineKind::Fallback) {
        if(entry.has_file_fallback) return fail_name(path, line_number, "Second fallback row for action", line.action);
        entry.has_file_fallback = true;
        entry.file_fallback = line.fallback;
      }
    }

    for(auto &entry : entries_) {
      entry.bindings.clear();
      entry.has_file_fallback = false;
      entry.file_fallback = 0;
    }
    for(auto &entry : staged.entries_) {
      const auto handle = find(entry.name);
      if(handle == Handle{}) {
        entries_.push_back(std::move(entry));
        continue;
      }
      auto &current = entries_[handle.index_];
      current.bindings = std::move(entry.bindings);
      current.has_file_fallback = entry.has_file_fallback;
      current.file_fallback = entry.file_fallback;
    }
    return true;
  }

  void InputActions::update() {
    const uint32_t held_buttons = blit::buttons.state;
    for(auto &entry : entries_) {
      bool active = false;
      if(entry.bindings.empty()) {
        active = (held_buttons & (entry.has_file_fallback ? entry.file_fallback : entry.code_fallback)) != 0;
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
