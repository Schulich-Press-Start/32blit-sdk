/// @file input_bindings.hpp
/// @brief The names behind named input actions: button names, binding-file rows, physical key and controller
/// names, and actions declared in code with their fallback buttons.
///
/// Everything that reads or writes `assets/input.bindings` or names a button goes through this header:
/// sdk::InputActions::load() on every port, the registry exporter and the editor's Input panel. A new
/// blit::Button needs only a new blit::button_names entry; a key or controller button SDL knows is listed by
/// physical_names() without changes here.
#pragma once

#include "engine/input.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace sdk {
  /// @brief Kind of physical control a binding names.
  enum class InputDevice : uint8_t { Keyboard, Gamepad };

  /// @brief Both devices, in binding-file column order.
  inline constexpr InputDevice input_devices[] = {InputDevice::Keyboard, InputDevice::Gamepad};

  /// @brief The device word written in binding files.
  /// @param device Device to name.
  /// @return "keyboard" or "gamepad".
  constexpr const char *input_device_name(InputDevice device) {
    return device == InputDevice::Keyboard ? "keyboard" : "gamepad";
  }

  /// @brief Name of one button, from blit::button_names.
  /// @param button A single Button.
  /// @return Its name, or nullptr for 0, a combination of buttons, or a value without a name.
  inline const char *button_name(blit::Button button) {
    for(const auto &entry : blit::button_names) {
      if(entry.button == button) return entry.name;
    }
    return nullptr;
  }

  /// @brief Button with a name from blit::button_names.
  /// @param name Case-sensitive name, such as "DPAD_LEFT".
  /// @param button Receives the button when the name is known.
  /// @return False, leaving `button` unchanged, for an unknown name.
  inline bool button_from_name(std::string_view name, blit::Button &button) {
    for(const auto &entry : blit::button_names) {
      if(name == entry.name) {
        button = entry.button;
        return true;
      }
    }
    return false;
  }

  /// @brief The second word of a fallback row: `action fallback BUTTON`.
  inline constexpr std::string_view binding_fallback_word = "fallback";
  /// @brief The button word of a fallback row that gives an action no fallback button: `action fallback none`.
  inline constexpr std::string_view binding_fallback_none = "none";

  /// @brief What parse_binding_line() found on one line.
  enum class BindingLineKind : uint8_t {
    /// Blank, whitespace-only or a full-line `#` comment.
    Ignored,
    /// A valid `action keyboard|gamepad physical` row.
    Binding,
    /// Not a row: missing words, an unknown second word or a NUL byte. Only `error` is set.
    BadSyntax,
    /// A well-formed keyboard or gamepad row whose physical name this port does not know. All fields but `code`
    /// and `fallback` are set.
    UnknownName,
    /// A valid `action fallback BUTTON|none` row: `fallback` holds the button, or 0 for `none`.
    Fallback,
    /// A fallback row whose button blit::button_names does not list (on every port). All fields but `code` and
    /// `fallback` are set.
    UnknownButton
  };

  /// @brief One parsed line of a binding file. The views point into the parsed line.
  struct BindingLine {
    /// @brief What the line holds.
    BindingLineKind kind = BindingLineKind::Ignored;
    /// @brief Case-sensitive action name: the row's first word.
    std::string_view action;
    /// @brief Device named by the second word of a Binding or UnknownName row.
    InputDevice device = InputDevice::Keyboard;
    /// @brief The rest of the row without surrounding whitespace: the control, such as "Left Shift", or the
    /// fallback button word, such as "DPAD_LEFT" or "none".
    std::string_view physical;
    /// @brief Port code of `physical` (SDL scancode or controller button) for a Binding.
    uint16_t code = 0;
    /// @brief Button of a Fallback row; 0 for `none`.
    blit::Button fallback{};
    /// @brief Why the line was rejected; nullptr for Ignored, Binding and Fallback.
    const char *error = nullptr;
  };

  /// @brief Parses one binding-file line.
  ///
  /// The single parser for binding rows, used by InputActions::load() and the editor. A row is one of
  /// - `action keyboard Key Name`: a key, by SDL scancode name;
  /// - `action gamepad button`: a controller button, by SDL name;
  /// - `action fallback BUTTON`: the 32blit button (a blit::button_names name, case-sensitive) the action reads on
  ///   every port while no keyboard or gamepad row binds it; `action fallback none` declares the action with none.
  ///
  /// Leading and trailing whitespace (including a CR) is ignored and the physical name may contain spaces. The
  /// physical name is resolved with physical_code(), so on ports without physical bindings every keyboard and
  /// gamepad row is UnknownName; fallback rows resolve on every port.
  /// @param line One line without its line feed. Strip a UTF-8 BOM from the first line first.
  /// @return The line's kind and fields.
  BindingLine parse_binding_line(std::string_view line);

  /// @brief Resolves a physical key or controller button name, case-insensitively.
  ///
  /// Provided by the port: SDL scancode names ("Space", "Left Shift") and controller button names ("a",
  /// "dpleft") on the desktop SDL port and in the editor; nothing elsewhere.
  /// @param device Keyboard or gamepad.
  /// @param name Name to resolve.
  /// @param code Receives the port code when the name is known.
  /// @return False for an unknown name, and always on ports without physical bindings.
  bool physical_code(InputDevice device, std::string_view name, uint16_t &code);

  /// @brief Canonical name of a port code, as physical_names() lists it.
  /// @param device Keyboard or gamepad.
  /// @param code SDL scancode or controller button.
  /// @return The name, or nullptr for a code without one and on ports without physical bindings.
  const char *physical_name(InputDevice device, uint16_t code);

  /// @brief Lists every name physical_code() accepts for a device, once each in canonical spelling.
  ///
  /// The single listing for the editor's dropdowns and validation; keys come in scancode order.
  /// @param device Keyboard or gamepad.
  /// @return Names with static storage; empty on ports without physical bindings.
  std::vector<const char *> physical_names(InputDevice device);

  /// @brief A named action and the 32blit button it reads until a binding file binds it.
  ///
  /// Optional: fallback rows in a binding file declare actions and their fallbacks without code. A game that also
  /// wants fallbacks in code can declare its actions in a table at namespace scope and register it with
  /// SDK_INPUT_ACTIONS, in a source file compiled into both the game and its registry exporter
  /// (`blit_component_metadata`). The exporter writes every declared action and its fallback into registry.json,
  /// so the editor shows them without running the game. A fallback row in the loaded binding file still wins.
  struct InputActionInfo {
    /// @brief Case-sensitive action name, as written in binding files.
    const char *name;
    /// @brief Button read while the action has no physical bindings and the binding file gives it no fallback;
    /// omit (0) for none.
    blit::Button fallback;
  };

  /// @brief Largest number of SDK_INPUT_ACTIONS tables one program may register; later tables are ignored.
  constexpr std::size_t max_input_action_tables = 16;

  /// @cond INTERNAL
  namespace detail {
    struct InputActionTables {
      const InputActionInfo *table[max_input_action_tables];
      std::size_t size[max_input_action_tables];
      std::size_t count;
    };
    // Zero-initialised before any registrar runs, so registration order between files does not matter.
    inline InputActionTables &input_action_tables() {
      static InputActionTables tables;
      return tables;
    }
    struct InputActionRegistrar {
      template<std::size_t N> explicit InputActionRegistrar(const InputActionInfo (&actions)[N]) {
        auto &tables = input_action_tables();
        if(tables.count == max_input_action_tables) return;
        tables.table[tables.count] = actions;
        tables.size[tables.count++] = N;
      }
    };
  }
  /// @endcond

  /// @brief Number of actions declared with SDK_INPUT_ACTIONS, in every table.
  /// @return Count of declarations; a name declared twice counts twice.
  inline std::size_t declared_input_action_count() {
    const auto &tables = detail::input_action_tables();
    std::size_t count = 0;
    for(std::size_t i = 0; i < tables.count; ++i) count += tables.size[i];
    return count;
  }

  /// @brief One declared action, in registration order and then table order.
  /// @param index From 0 to declared_input_action_count() - 1.
  /// @return The declaration, or nullptr for an index out of range.
  inline const InputActionInfo *declared_input_action(std::size_t index) {
    const auto &tables = detail::input_action_tables();
    for(std::size_t i = 0; i < tables.count; ++i) {
      if(index < tables.size[i]) return &tables.table[i][index];
      index -= tables.size[i];
    }
    return nullptr;
  }
}

/// @brief Register a table of sdk::InputActionInfo for registry.json.
///
/// Write it once, at namespace scope, after the table:
/// ```cpp
/// const sdk::InputActionInfo game_actions[] = {{"jump", blit::Button::A}, {"pause", blit::Button::MENU}};
/// SDK_INPUT_ACTIONS(game_actions);
/// ```
#define SDK_INPUT_ACTIONS(table) \
  static const ::sdk::detail::InputActionRegistrar sdk_input_actions_##table{table}
