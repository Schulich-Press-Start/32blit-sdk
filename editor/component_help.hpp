#pragma once

#include <cstddef>
#include <string_view>

namespace editor {
  /// @brief Says what an SDK component is for, in the words the inspector shows a game author.
  /// @param component Component name.
  /// @return One or two sentences, or null for the game's own components.
  const char *component_help(std::string_view component);

  /// @brief Position of an SDK component in the order the editor lists them: transforms first, then related ones.
  /// @param component Component name.
  /// @return The position; the same last position for every component of the game's own.
  std::size_t component_rank(std::string_view component);

  /// @brief Says what one field of an SDK component does, with its unit and range.
  /// @param component Component name.
  /// @param field Field name.
  /// @return One or two sentences, or null for the game's own components and unknown fields.
  const char *field_help(std::string_view component, std::string_view field);
}
