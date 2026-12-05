#pragma once

#include "scene_3d_assets.hpp"
#include "ui_screen.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace sdk {
  class ProjectAssets;

  /// A prepared layout and its reusable CPU texture. No renderer handles or game actions.
  class WorldUiPanel {
  public:
    WorldUiPanel();
    ~WorldUiPanel();
    WorldUiPanel(WorldUiPanel &&) noexcept;
    WorldUiPanel &operator=(WorldUiPanel &&) noexcept;

    /// Bounded, project-confined loading. Failure leaves the previous panel unchanged.
    bool load(ProjectAssets &assets, std::string_view descriptor, std::string *error = nullptr);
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
  };
}
