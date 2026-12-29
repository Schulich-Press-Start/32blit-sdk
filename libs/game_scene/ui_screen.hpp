#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <nlohmann/json_fwd.hpp>

namespace blit { struct Surface; }

namespace sdk {
  class GameScene;

  /// @brief What a UiScreen did with pointer or navigation input.
  struct UiPointerResult {
    /// @brief Activated button ID, or empty; valid until the next successful load or destruction.
    std::string_view activated{};
    /// @brief Focus or the pressed state changed, so the layout should be redrawn.
    bool changed = false;
    /// @brief A press on a button is in progress; the game should ignore the pointer.
    bool captured = false;
  };

  /// @brief A screen-space layout. The game owns screen activation and action mapping.
  class UiScreen {
  public:
    /// @brief Create an empty screen; it draws nothing until a successful load.
    UiScreen();
    /// @brief Release the layout and its font.
    ~UiScreen();
    /// @brief Take over another screen's layout and focus.
    UiScreen(UiScreen &&) noexcept;
    /// @brief Take over another screen's layout and focus, releasing this one's.
    UiScreen &operator=(UiScreen &&) noexcept;

    /// @brief Load a project-relative .ui.json layout and reset focus. Call after GameScene::open().
    ///
    /// A failed load leaves this screen unchanged, logs one error and keeps the reason in last_error().
    /// @param project_relative Path of the layout inside the project, using '/'.
    /// @param game Open scene whose project supplies the layout and its font.
    /// @return True if the layout loaded.
    bool load(std::string_view project_relative, const GameScene &game);
    /// @brief Prepare an already decoded layout, for layouts adapted in code. Does not log.
    ///
    /// A failed load leaves this screen unchanged and keeps the reason in last_error().
    /// @param json Decoded .ui.json document.
    /// @param project_root Project directory for a project-relative font; empty if the layout names none.
    /// @return True if the layout is valid and its font loaded.
    bool load(const nlohmann::json &json, const std::filesystem::path &project_root);
    /// @brief A path with a project root is the removed API: use load(project_relative, game).
    ///
    /// Without these, a path string would convert to a JSON string and load as a broken layout.
    bool load(const std::string &path, const std::filesystem::path &project_root) = delete;
    /// @brief A path with a project root is the removed API: use load(project_relative, game).
    bool load(const char *path, const std::filesystem::path &project_root) = delete;
    /// @brief A path with a project root is the removed API: use load(project_relative, game).
    bool load(std::string_view path, const std::filesystem::path &project_root) = delete;
    /// @brief Reason for the most recent failed load.
    /// @return The message; empty after a successful load.
    const std::string &last_error() const { return last_error_; }
    /// @brief The layout's width.
    /// @return Pixels, or 0 before a successful load.
    uint16_t canvas_width() const;
    /// @brief The layout's height.
    /// @return Pixels, or 0 before a successful load.
    uint16_t canvas_height() const;
    /// @brief Return focus to the layout's initial button and cancel any press in progress.
    void reset_focus();
    /// @brief The focused button.
    /// @return Its ID, or empty when nothing is focused; valid until the next successful load.
    std::string_view focused_id() const;

    /// @brief Pointer coordinates are layout pixels, not centered destination coordinates.
    /// A captured press activates only on its first release over the same button.
    /// Leaving the button while held cancels activation, even after re-entering.
    /// @param x Pointer x in layout pixels.
    /// @param y Pointer y in layout pixels.
    /// @param down true while the button is held.
    /// @return The activated ID, if any, and whether focus or capture changed.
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

    /// @brief Draw the centered, unscaled layout inside the destination's bounds and clip.
    /// @param surface The surface to draw on.
    void draw(blit::Surface &surface) const;

  private:
    struct State;
    std::unique_ptr<State> state_;
    std::string last_error_;
  };
}
