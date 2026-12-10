#pragma once
/// @file bindings_document.hpp
/// @brief The editor's model of an `assets/input.bindings` file: its lines, the actions they bind, the actions a
/// game declares in registry.json, and the problems the Input panel reports.
///
/// Every line is parsed with sdk::parse_binding_line(), the parser InputActions::load() uses, so the panel accepts
/// exactly what the game loads. Lines the panel does not edit (comments, blank lines, rows it cannot parse) keep
/// their exact text.

#include "../libs/world/input_bindings.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief An action the game declares with SDK_INPUT_ACTIONS, as registry.json lists it.
  struct DeclaredAction {
    /// @brief Action name, as written in binding files.
    std::string name;
    /// @brief Fallback button name from blit::button_names; empty for an action without one.
    std::string fallback;
  };

  /// @brief Reads the declared actions from a registry.json object.
  /// @param registry Parsed registry.json.
  /// @return The actions in declaration order, or nothing when the registry declares none or predates declarations.
  /// @throws std::runtime_error When `actions` is malformed or names a button blit::button_names does not list.
  std::optional<std::vector<DeclaredAction>> read_declared_actions(const nlohmann::json &registry);

  /// @brief A binding file as lines, edited one row at a time.
  class BindingsDocument {
  public:
    /// @brief One line of the file and what sdk::parse_binding_line() found on it.
    struct Line {
      /// @brief Exact text, without the line feed.
      std::string text;
      /// @brief What the line holds.
      sdk::BindingLineKind kind = sdk::BindingLineKind::Ignored;
      /// @brief Device of a Binding or UnknownName row.
      sdk::InputDevice device = sdk::InputDevice::Keyboard;
      /// @brief Port code of a Binding row.
      uint16_t code = 0;
      /// @brief Action and physical name of a Binding or UnknownName row.
      std::string action, physical;
      /// @brief Parser message for BadSyntax and UnknownName rows; nullptr otherwise.
      const char *error = nullptr;
      /// @brief Reports whether the row names an action and a control, known or not.
      /// @return True for Binding and UnknownName rows.
      bool row() const { return kind == sdk::BindingLineKind::Binding || kind == sdk::BindingLineKind::UnknownName; }
    };

    /// @brief Splits text into lines and parses each one.
    /// @param text File text with `\n` line feeds and no BOM, as the editor's text tabs hold it.
    explicit BindingsDocument(std::string_view text = {});

    /// @brief The file text: every line joined with `\n`, so unchanged lines round-trip byte for byte.
    /// @return The text to save.
    std::string text() const;
    /// @brief The lines in file order.
    /// @return Every line, including blank and comment lines.
    const std::vector<Line> &lines() const { return lines_; }

    /// @brief Rewrites a row with another control on the same device.
    /// @param line Index of a row() line.
    /// @param physical New key or controller button name.
    void set_physical(std::size_t line, std::string_view physical);
    /// @brief Adds a row after the action's last row, or at the end of the file for an action without rows.
    /// @param action Action name.
    /// @param device Keyboard or gamepad.
    /// @param physical Key or controller button name.
    /// @return Index of the new line.
    std::size_t add(std::string_view action, sdk::InputDevice device, std::string_view physical);
    /// @brief Deletes one line.
    /// @param line Index of the line.
    void remove(std::size_t line);

  private:
    static Line parse(std::string text);
    std::vector<Line> lines_;
  };

  /// @brief One action as the Input panel shows it.
  struct ActionRow {
    /// @brief Action name.
    std::string name;
    /// @brief True when registry.json declares the action.
    bool declared = false;
    /// @brief Declared fallback button name; empty when none or undeclared.
    std::string fallback;
    /// @brief Line indices of the action's rows, by sdk::InputDevice (keyboard, then gamepad), in file order.
    std::vector<std::size_t> bindings[2];
  };

  /// @brief Lists the actions to show: declared actions first, in declaration order, then actions only the file
  /// names, in order of first appearance.
  /// @param document The parsed file.
  /// @param declared Declared actions; nothing when the registry lists none.
  /// @return One row per action name.
  std::vector<ActionRow> action_rows(const BindingsDocument &document,
                                     const std::optional<std::vector<DeclaredAction>> &declared);

  /// @brief A problem the Input panel reports.
  struct BindingIssue {
    /// @brief Line the problem is on, or BindingIssue::no_line.
    std::size_t line;
    /// @brief False for a line the game cannot load; true for a file that loads but may not do what was meant.
    bool warning;
    /// @brief Text shown to the user.
    std::string message;
    /// @brief `line` of a problem that is not on one line.
    static constexpr std::size_t no_line = static_cast<std::size_t>(-1);
  };

  /// @brief Checks a binding file.
  ///
  /// Errors: lines that are not rows and unknown control names (the game rejects the whole file). Warnings: a row
  /// repeating another row, a control bound to two actions, and, when the registry declares actions, actions the
  /// game does not declare.
  /// @param document The parsed file.
  /// @param declared Declared actions; nothing skips the undeclared-action check.
  /// @return Problems in line order.
  std::vector<BindingIssue> validate_bindings(const BindingsDocument &document,
                                              const std::optional<std::vector<DeclaredAction>> &declared);
}
