#pragma once
/// @file input_panel.hpp
/// @brief The Input panel's editor for one `.bindings` file: a row per action with its fallback button (from the
/// file or the game's code), keyboard and gamepad bindings chosen from the SDK's name lists or captured from the next
/// key or controller button, actions added, renamed and deleted in the file, and the file's problems.

#include "bindings_document.hpp"
#include "split_pane.hpp"

#include <SDL.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor {
  /// @brief Edits one binding file's text in place, one row at a time, with Undo and Redo.
  class InputBindingsEditor {
  public:
    InputBindingsEditor();
    InputBindingsEditor(InputBindingsEditor &&) noexcept;
    InputBindingsEditor &operator=(InputBindingsEditor &&) noexcept;
    ~InputBindingsEditor();

    /// @brief Draws the bindings and applies edits to `source`.
    /// @param source File text (`\n` line feeds, no BOM), changed in place.
    /// @param registry Absolute path of the project's registry.json, for actions and fallbacks declared in code.
    /// @return True on a frame that changed `source`.
    bool draw(std::string &source, const std::filesystem::path &registry);
    /// @brief Rereads the source and the registry on the next draw, after the text was edited elsewhere.
    void invalidate() { needs_parse_ = true; }
    /// @brief Reports whether history() would change the source.
    /// @param redo True to ask about Redo.
    /// @return True when there is a step to apply.
    bool can_history(bool redo) const { return !capture_ && !(redo ? redo_ : undo_).empty(); }
    /// @brief Undoes or redoes one edit.
    /// @param source File text, replaced by the step's text.
    /// @param redo True for Redo.
    /// @return True when `source` changed.
    bool history(std::string &source, bool redo);
    /// @brief Replaces the file text as one Undo step.
    /// @param source File text.
    /// @param text New text.
    void replace(std::string &source, std::string text);
    /// @brief Offers an SDL event to a running capture.
    /// @param event Event from the editor's event loop, before ImGui sees it.
    /// @return True when the capture used the event and ImGui must not see it.
    bool capture_event(const SDL_Event &event);
    /// @brief Ends a running capture without changing anything, as when the tab closes.
    void cancel_capture();

  private:
    struct Capture {
      std::string action;
      sdk::InputDevice device;
      // Row to replace, or BindingIssue::no_line to add a row.
      std::size_t line;
    };
    // The Add action and Rename action dialog.
    struct NameDialog {
      // Action being renamed; empty when adding.
      std::string from;
      std::string name;
      // Fallback button word of a new action.
      std::string fallback;
      bool focus = true;
    };
    void parse(const std::string &source, const std::filesystem::path &registry);
    void edit(std::string &source);
    void start_capture(Capture capture);
    void draw_table(std::string &source, bool &changed);
    void draw_issues();
    void draw_capture();
    void draw_name_dialog(std::string &source, bool &changed);

    BindingsDocument document_;
    std::optional<std::vector<DeclaredAction>> declared_;
    std::vector<ActionRow> rows_;
    std::vector<BindingIssue> issues_;
    std::string registry_note_, filter_;
    // True when registry_note_ reports a registry that could not be read.
    bool registry_error_ = false;
    std::vector<std::string> undo_, redo_;
    std::optional<Capture> capture_;
    std::optional<std::string> captured_;
    std::string capture_error_;
    std::optional<NameDialog> name_dialog_;
    // Open while a gamepad capture runs.
    struct Controllers;
    std::unique_ptr<Controllers> controllers_;
    bool needs_parse_ = true;
    SplitState split_{0.75f, 0.7f};
  };
}
