#include "input_actions.hpp"

#include "engine/api.hpp"
#include "engine/engine.hpp"

#include <utility>

namespace sdk {
  namespace {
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
        case BindingLineKind::Binding: break;
        case BindingLineKind::BadSyntax: return fail(path, line_number, line.error);
        case BindingLineKind::UnknownName:
          blit::log(blit::LogLevel::Error, "%s:%u: Unknown %s name '%.*s'.", path.c_str(), line_number,
                    line.device == Device::Keyboard ? "key" : "controller button",
                    static_cast<int>(line.physical.size()), line.physical.data());
          return false;
      }
      add_binding(staged.entries_[staged.action(line.action).index_], {line.code, line.device});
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
