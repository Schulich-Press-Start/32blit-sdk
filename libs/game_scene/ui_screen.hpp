#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <nlohmann/json_fwd.hpp>

namespace blit { struct Surface; }

namespace sdk {
  struct UiPointerResult {
    std::string_view activated{};
    bool changed = false;
    bool captured = false;
  };

  /// A screen-space layout. The game owns screen activation and action mapping.
  class UiScreen {
  public:
    UiScreen();
    ~UiScreen();
    UiScreen(UiScreen &&) noexcept;
    UiScreen &operator=(UiScreen &&) noexcept;

    /// Load a .ui.json file and reset focus. A failed load leaves this screen unchanged.
    /// Supply the project directory if the layout names a project-relative font.
    bool load(const std::string &path, const std::filesystem::path &project_root = std::filesystem::path());
    /// Prepare an already decoded layout with the same validation and font preparation.
    bool load(const nlohmann::json &json, const std::filesystem::path &project_root,
              std::string *error = nullptr);
    uint16_t canvas_width() const;
    uint16_t canvas_height() const;
    void reset_focus();
    std::string_view focused_id() const;

    /// Pointer coordinates are layout pixels, not centered destination coordinates.
    /// A captured press activates only on its first release over the same button.
    /// Leaving the button while held cancels activation, even after re-entering.
    UiPointerResult pointer(int x, int y, bool down);
    /// @brief Move focus and accept with pressed edges.
    /// The sign of dx/dy selects a direction; horizontal wins if both are set.
    /// Takes at most one step before accepting.
    /// @param dx Horizontal step direction, or 0.
    /// @param dy Vertical step direction, or 0.
    /// @param accept true to activate the focused button after any step.
    /// @return The activated button ID (valid until the next successful load or destruction)
    ///   and whether focus changed.
    UiPointerResult navigate(int dx, int dy, bool accept);

    /// Draw the centered, unscaled layout inside the destination's bounds and clip.
    void draw(blit::Surface &surface) const;

  private:
    struct State;
    std::unique_ptr<State> state_;
  };
}
