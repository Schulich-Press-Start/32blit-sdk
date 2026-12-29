#pragma once
/// @file bindings_document.hpp
/// @brief The editor's model of an `assets/input.bindings` file: its lines, the actions they declare and bind, the
/// actions a game declares in code (registry.json), and the problems the Input panel reports.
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
  /// @brief An action the game declares in code with SDK_INPUT_ACTIONS, as registry.json lists it.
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
      /// @brief Device of a keyboard or gamepad row.
      sdk::InputDevice device = sdk::InputDevice::Keyboard;
      /// @brief Port code of a Binding row.
      uint16_t code = 0;
      /// @brief Action of a row; the control or fallback button name as written.
      std::string action, physical;
      /// @brief Parser message for BadSyntax, UnknownName and UnknownButton rows; nullptr otherwise.
      const char *error = nullptr;
      /// @brief Reports whether the line binds a keyboard or gamepad control, known or not.
      /// @return True for Binding and UnknownName rows.
      bool binding() const { return kind == sdk::BindingLineKind::Binding || kind == sdk::BindingLineKind::UnknownName; }
      /// @brief Reports whether the line is an `action fallback BUTTON` row, known button or not.
      /// @return True for Fallback and UnknownButton rows.
      bool fallback() const { return kind == sdk::BindingLineKind::Fallback || kind == sdk::BindingLineKind::UnknownButton; }
      /// @brief Reports whether the line names an action: a binding or a fallback row.
      /// @return True for binding() and fallback() lines.
      bool row() const { return binding() || fallback(); }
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

    /// @brief Rewrites a row with another control on the same device, or a fallback row with another button.
    /// @param line Index of a row() line.
    /// @param physical New key or controller button name; for a fallback row a blit::button_names name or "none".
    void set_physical(std::size_t line, std::string_view physical);
    /// @brief Adds a binding row after the action's last row, or at the end of the file for an action without rows.
    /// @param action Action name.
    /// @param device Keyboard or gamepad.
    /// @param physical Key or controller button name.
    /// @return Index of the new line.
    std::size_t add(std::string_view action, sdk::InputDevice device, std::string_view physical);
    /// @brief Sets an action's fallback row, adding the action when the file has no rows for it.
    ///
    /// An existing fallback row is rewritten in place; otherwise the new row goes before the action's first row, or
    /// at the end of the file.
    /// @param action Action name.
    /// @param button blit::button_names name, or sdk::binding_fallback_none.
    /// @return Index of the fallback row.
    std::size_t set_fallback(std::string_view action, std::string_view button);
    /// @brief Renames every row of an action, keeping the rest of each line byte for byte.
    /// @param from Current action name.
    /// @param to New action name; check it with action_name_problem() first.
    void rename_action(std::string_view from, std::string_view to);
    /// @brief Deletes every row of an action: bindings and fallback.
    /// @param action Action name.
    void remove_action(std::string_view action);
    /// @brief Deletes one line.
    /// @param line Index of the line.
    void remove(std::size_t line);

  private:
    static Line parse(std::string text);
    // Before the final empty line, which is the file's trailing line feed; the end of a file without one.
    std::size_t end_of_rows() const;
    std::size_t insert(std::size_t at, std::string text);
    std::vector<Line> lines_;
  };

  /// @brief One action as the Input panel shows it.
  struct ActionRow {
    /// @brief Action name.
    std::string name;
    /// @brief True when registry.json declares the action in code.
    bool declared = false;
    /// @brief Fallback button name declared in code; empty when none or undeclared.
    std::string code_fallback;
    /// @brief The action's first fallback row, which wins over the code fallback; nothing without one.
    std::optional<std::size_t> fallback_line;
    /// @brief Line indices of the action's binding rows, by sdk::InputDevice (keyboard, then gamepad), in file order.
    std::vector<std::size_t> bindings[2];
  };

  /// @brief Lists the actions to show: actions declared in code first, in declaration order, then actions only the
  /// file names, in order of first appearance.
  /// @param document The parsed file.
  /// @param declared Declared actions; nothing when the registry lists none.
  /// @return One row per action name.
  std::vector<ActionRow> action_rows(const BindingsDocument &document,
                                     const std::optional<std::vector<DeclaredAction>> &declared);

  /// @brief Checks a name for a new or renamed action.
  ///
  /// Names use ASCII letters, digits, `_`, `-` and `.`, so they stay one word in the file and readable in code.
  /// @param name Proposed name.
  /// @param rows Actions shown now; the name must differ from each of them.
  /// @param current Name being renamed, which `name` may keep; empty when adding.
  /// @return Why the name cannot be used, or an empty string.
  std::string action_name_problem(std::string_view name, const std::vector<ActionRow> &rows, std::string_view current = {});

  /// @brief A problem or note the Input panel reports.
  struct BindingIssue {
    /// @brief How much the issue matters.
    enum class Level : uint8_t {
      /// The game cannot load the file.
      Error,
      /// The file loads but may not do what was meant.
      Warning,
      /// Worth knowing; nothing is wrong.
      Info
    };
    /// @brief Line the issue is on, or BindingIssue::no_line.
    std::size_t line;
    /// @brief How much the issue matters.
    Level level;
    /// @brief Text shown to the user.
    std::string message;
    /// @brief `line` of an issue that is not on one line.
    static constexpr std::size_t no_line = static_cast<std::size_t>(-1);
  };

  /// @brief Checks a binding file.
  ///
  /// Errors: lines that are not rows, unknown control and fallback button names, and a second fallback row for one
  /// action (the game rejects the whole file). Warnings: a row repeating another row, a control bound to two
  /// actions, and, when the registry declares actions, actions neither the code nor a fallback row declares. Info:
  /// a fallback row that replaces a different fallback declared in code.
  /// @param document The parsed file.
  /// @param declared Declared actions; nothing skips the checks against code.
  /// @return Issues in line order.
  std::vector<BindingIssue> validate_bindings(const BindingsDocument &document,
                                              const std::optional<std::vector<DeclaredAction>> &declared);
}
