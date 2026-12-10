#pragma once

#include <cstddef>
#include <utility>
#include <vector>

namespace editor {
  /// @brief Most Undo steps kept by any editor history.
  constexpr size_t history_limit = 20;

  /// @brief Appends an Undo step, dropping the oldest once history_limit is reached.
  /// @tparam T Undo entry type.
  /// @param stack Undo stack, oldest first.
  /// @param entry Step to append.
  template<class T> void push_history(std::vector<T> &stack, T entry) {
    if(stack.size() == history_limit) stack.erase(stack.begin());
    stack.push_back(std::move(entry));
  }
}
