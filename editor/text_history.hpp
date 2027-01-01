#pragma once

#include "edit_history.hpp"

#include <string>
#include <utility>
#include <vector>

namespace editor {
  /// @brief Undo for a document kept as text, where each visual edit rewrites the text.
  ///
  /// The owner changes the text freely during a gesture, such as a drag or typing in one box, and calls settle() when
  /// the gesture ends, so the whole gesture is one step.
  class TextHistory {
  public:
    /// @brief Starts a new history, after the document was opened or reloaded.
    /// @param text Current document text.
    void reset(const std::string &text) {
      settled_ = text;
      undo_.clear();
      redo_.clear();
    }
    /// @brief Records the edits since the last call as one Undo step. Does nothing when there are none.
    /// @param text Current document text.
    void settle(const std::string &text) {
      if(text == settled_) return;
      push_history(undo_, std::exchange(settled_, text));
      redo_.clear();
    }
    /// @brief Reports whether apply() would change the text.
    /// @param redo True to ask about Redo.
    /// @param text Current document text, whose unsettled edits also count as a step to undo.
    /// @return True when there is a step.
    bool can(bool redo, const std::string &text) const {
      const bool unsettled = text != settled_;
      return redo ? !unsettled && !redo_.empty() : unsettled || !undo_.empty();
    }
    /// @brief Undoes or redoes one step.
    /// @param redo True for Redo.
    /// @param text Document text, replaced by the step's.
    /// @return False when there is no such step; the text is then unchanged.
    bool apply(bool redo, std::string &text) {
      settle(text);
      auto &from = redo ? redo_ : undo_;
      if(from.empty()) return false;
      push_history(redo ? undo_ : redo_, std::move(settled_));
      settled_ = std::move(from.back());
      from.pop_back();
      text = settled_;
      return true;
    }

  private:
    std::string settled_;
    std::vector<std::string> undo_, redo_;
  };
}
