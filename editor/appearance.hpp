#pragma once

#ifndef __EMSCRIPTEN__
#include <filesystem>
#endif

namespace editor {
  /// @brief The editor's ImGui style: sizes scaled per monitor, and a light or dark theme the user picks.
  ///
  /// The theme choice is kept in the SDL preference folder (`theme.txt`), so it is shared by every project.
  class Appearance {
  public:
    /// @brief Loads the saved theme choice; a missing or unreadable file means the light theme.
    Appearance();
    /// @brief Resets the ImGui style to the editor's logical sizes times `scale`, then applies the theme colours.
    /// @param scale Display scale of the monitor the window is on (1 for 96 DPI). Needs a current ImGui context.
    void apply_scale(float scale) const;
    /// @brief Draws the Dark Mode menu item; toggling it recolours at once and saves the choice.
    void draw_menu_item();

  private:
    void apply_colors() const;
    bool dark_ = false;
#ifndef __EMSCRIPTEN__
    std::filesystem::path theme_file_;
#endif
  };
}
