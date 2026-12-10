#pragma once

#include "input_bindings.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace sdk {
  /// @brief Named game actions read on the game thread, on every port.
  ///
  /// Each action can fall back to a 32blit button. On the desktop SDL port a binding file can map actions to
  /// keyboard keys and gamepad buttons instead; an action the file does not bind keeps reading its fallback.
  /// Other ports have no physical bindings, so actions always read their fallback buttons.
  class InputActions {
  public:
    /// @brief Kind of physical control a binding names.
    using Device = InputDevice;

    /// @brief Stable reference to a registered action. A default handle names no action and is never down.
    class Handle {
    public:
      Handle() = default;
      friend bool operator==(Handle a, Handle b) { return a.index_ == b.index_; }
      friend bool operator!=(Handle a, Handle b) { return !(a == b); }

    private:
      friend class InputActions;
      explicit Handle(std::size_t index) : index_(index) {}
      std::size_t index_ = static_cast<std::size_t>(-1);
    };

    /// @brief Find or register an action that has no fallback button.
    /// @param name Case-sensitive action name, as written in binding files.
    /// @return The action's handle. Keep it for frame-time reads.
    Handle action(std::string_view name);
    /// @brief Find or register an action that reads `fallback` while no binding file binds it.
    /// @param name Case-sensitive action name, as written in binding files.
    /// @param fallback 32blit button read while the action has no physical bindings.
    /// @return The action's handle. Keep it for frame-time reads.
    Handle action(std::string_view name, blit::Button fallback);
    /// @brief Find or register a declared action with its declared fallback button.
    /// @param declared An entry of a table registered with SDK_INPUT_ACTIONS.
    /// @return The action's handle. Keep it for frame-time reads.
    Handle action(const InputActionInfo &declared) { return action(declared.name, declared.fallback); }
    /// @brief Add a physical binding by name: an SDL scancode name ("Space") or controller button ("a").
    /// @param action Handle returned by action().
    /// @param device Whether `physical` names a keyboard key or a gamepad button.
    /// @param physical SDL name of the key or button.
    /// @return False for an invalid handle or unknown name (see physical_code()), and always on ports without
    /// physical bindings.
    bool bind(Handle action, Device device, const char *physical);
    /// @brief Replace all physical bindings from a binding file, keeping every handle valid.
    ///
    /// Each line is read with parse_binding_line(): rows are `action keyboard Key Name` or `action gamepad button`;
    /// blank and # comment lines are ignored.
    /// A missing, unreadable, or invalid file logs one error and leaves the current bindings unchanged.
    /// @param path UTF-8 path of the binding file.
    /// @return True if the whole file was read and applied. Always false on ports without physical bindings.
    bool load(const std::string &path);

    /// @brief Read the controls. Call once at the start of each game update.
    ///
    /// An action with physical bindings is down while any of them is held; otherwise it follows its fallback button.
    void update();
    /// @brief Whether the action is held.
    /// @param action Handle returned by action().
    /// @return True while held, as of the last update().
    bool down(Handle action) const { return (state(action) & Down) != 0; }
    /// @brief Whether the action went down in the last update().
    /// @param action Handle returned by action().
    /// @return True for the one update in which it was pressed.
    bool pressed(Handle action) const { return (state(action) & Pressed) != 0; }
    /// @brief Whether the action went up in the last update().
    /// @param action Handle returned by action().
    /// @return True for the one update in which it was released.
    bool released(Handle action) const { return (state(action) & Released) != 0; }

  private:
    enum State : uint8_t { Down = 1, Pressed = 2, Released = 4 };
    struct Binding { uint16_t physical; Device device; };
    struct Entry {
      std::string name;
      std::vector<Binding> bindings;
      uint32_t fallback = 0;
      uint8_t state = 0;
    };

    Handle find(std::string_view name) const;
    uint8_t state(Handle action) const {
      return action.index_ < entries_.size() ? entries_[action.index_].state : 0;
    }
    // Adds a resolved binding once; repeating an existing one is a no-op.
    static void add_binding(Entry &entry, Binding binding);
    // Parses binding-file text; `path` only labels errors. Shared by every port's load().
    bool load_text(std::string_view text, const std::string &path);

    // Provided by the port (32blit-sdl/InputBindings.cpp, or input_bindings_none.cpp elsewhere).
    static bool physical_down(Binding binding);

    std::vector<Entry> entries_;
  };
}
