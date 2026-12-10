#pragma once

#include "scene_3d_assets.hpp"
#include "ui_screen.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace sdk {
  class GameScene;
  class ProjectAssets;

  /// A prepared layout and its reusable CPU texture. No renderer handles or game actions.
  class WorldUiPanel {
  public:
    WorldUiPanel();
    ~WorldUiPanel();
    WorldUiPanel(WorldUiPanel &&) noexcept;
    WorldUiPanel &operator=(WorldUiPanel &&) noexcept;

    /// @brief Load a project-relative .ui.json layout and draw it into the panel texture.
    ///
    /// A failed load leaves the previous panel unchanged, logs one error and keeps the reason in last_error().
    /// @param project_relative Path of the layout inside the project, using '/'.
    /// @param game Open scene whose project supplies the layout and its font.
    /// @return True if the panel loaded.
    bool load(std::string_view project_relative, const GameScene &game);
    /// @brief Bounded, project-confined loading from transactional scene assets. Does not log.
    /// @param assets Project assets being prepared.
    /// @param descriptor Project-relative .ui.json path.
    /// @return True if the panel loaded; otherwise last_error() holds the reason.
    bool load(ProjectAssets &assets, std::string_view descriptor);
    /// @brief Reason for the most recent failed load.
    /// @return The message; empty after a successful load.
    const std::string &last_error() const { return last_error_; }
    const TexturePixels3D &texture() const;
    uint16_t width() const;
    uint16_t height() const;

    /// Coordinates are top-origin layout pixels. Texture padding is not interactive.
    UiPointerResult pointer(int x, int y, bool down);
    /// Navigation and accept are pressed edges, as for UiScreen::update.
    UiPointerResult navigate(int dx, int dy, bool accept);

  private:
    struct State;
    std::unique_ptr<State> state_;
    std::string last_error_;
  };
}
