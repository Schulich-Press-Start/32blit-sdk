#include "world_ui_panel.hpp"

#include "project_assets.hpp"

#include <algorithm>
#include <exception>
#include <vector>

namespace sdk {

  struct WorldUiPanel::State {
    UiScreen screen;
    std::vector<uint8_t> rgba;
    blit::Surface surface;
    TexturePixels3D texture;

    explicit State(UiScreen &&prepared)
      : screen(std::move(prepared)),
        rgba(size_t(screen.canvas_width()) * screen.canvas_height() * 4, 0),
        surface(rgba.data(), blit::PixelFormat::RGBA,
                blit::Size(screen.canvas_width(), screen.canvas_height())) {
      rasterize();
    }

    void rasterize() {
      std::fill(rgba.begin(), rgba.end(), uint8_t{0});
      screen.draw(surface);
      prepare_texture_pixels3d(surface, texture);
    }
  };

  WorldUiPanel::WorldUiPanel() = default;
  WorldUiPanel::~WorldUiPanel() = default;
  WorldUiPanel::WorldUiPanel(WorldUiPanel &&) noexcept = default;
  WorldUiPanel &WorldUiPanel::operator=(WorldUiPanel &&) noexcept = default;

  bool WorldUiPanel::load(ProjectAssets &assets, std::string_view descriptor) {
    try {
      const auto document = assets.json(descriptor);
      UiScreen screen;
      if(!screen.load(*document, assets.root())) {
        last_error_ = screen.last_error();
        return false;
      }
      // Match texture preparation's source limit before allocating the canvas.
      if(screen.canvas_width() > 2048 || screen.canvas_height() > 2048) {
        last_error_ = "World UI canvas dimensions must not exceed 2048 pixels.";
        return false;
      }
      state_ = std::make_unique<State>(std::move(screen));
      last_error_.clear();
      return true;
    } catch(const std::exception &exception) {
      last_error_ = exception.what();
      return false;
    }
  }

  const TexturePixels3D &WorldUiPanel::texture() const {
    static const TexturePixels3D empty;
    return state_ ? state_->texture : empty;
  }

  uint16_t WorldUiPanel::width() const { return state_ ? state_->screen.canvas_width() : 0; }
  uint16_t WorldUiPanel::height() const { return state_ ? state_->screen.canvas_height() : 0; }

  UiPointerResult WorldUiPanel::pointer(int x, int y, bool down) {
    if(!state_) return {};
    const auto result = state_->screen.pointer(x, y, down);
    if(result.changed) state_->rasterize();
    return result;
  }

  UiPointerResult WorldUiPanel::navigate(int dx, int dy, bool accept) {
    if(!state_) return {};
    const auto result = state_->screen.navigate(dx, dy, accept);
    if(result.changed) state_->rasterize();
    return result;
  }
}
