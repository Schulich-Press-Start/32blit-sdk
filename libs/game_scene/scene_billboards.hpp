#pragma once

#include "project_assets.hpp"
#include "world_ui_panel.hpp"
#include "three_d_components.hpp"
#include <cstring>
#include <memory>

namespace sdk::detail {
  // Per-placement playback/UI state; immutable sprite data and timing tables are shared.
  struct SceneBillboard3D {
    size_t object = 0;
    Billboard3D handle{};
    Texture3D texture{};
    std::shared_ptr<const SpriteAsset3D> sprite;
    std::unique_ptr<WorldUiPanel> panel;
    const SpriteClip *clip = nullptr;
    const PreparedFrameTimes *timing = nullptr;
    char requested_clip[string_field_size] = {};
    uint64_t elapsed = 0;
    unsigned cell = 0;
    bool texture_dirty = false;
  };

  inline bool select_sprite_clip(SceneBillboard3D &draw, std::string_view requested) {
    if(!draw.sprite || requested.size() >= sizeof(draw.requested_clip)) return false;
    const auto &clips = draw.sprite->sprite->clips.clips;
    const auto selected = requested.empty() ? clips.begin() : clips.find(requested);
    if(!requested.empty() && selected == clips.end()) return false;
    draw.clip = selected == clips.end() ? nullptr : &selected->second;
    draw.timing = selected == clips.end() ? nullptr : &draw.sprite->timings.find(selected->first)->second;
    if(!requested.empty()) std::memcpy(draw.requested_clip, requested.data(), requested.size());
    draw.requested_clip[requested.size()] = 0;
    draw.elapsed = 0;
    draw.cell = draw.clip ? sprite_clip_cell_at(*draw.clip, 0, draw.timing) : 0;
    return true;
  }

  template<class T> Billboard3DValue billboard_style(const T &source) noexcept {
    Billboard3DValue value;
    value.mode = static_cast<BillboardMode3D>(source.billboard);
    value.width = source.width; value.height = source.height;
    value.pivot_x = source.pivot_x; value.pivot_y = source.pivot_y;
    value.opacity = static_cast<uint8_t>(source.opacity);
    value.alpha_cutoff = static_cast<uint8_t>(source.alpha_cutoff);
    value.blend = static_cast<BillboardBlend3D>(source.blend);
    value.visible = source.visible; value.lit = source.lit;
    return value;
  }

  inline Billboard3DValue sprite_billboard(const Sprite3D &source, const SceneBillboard3D &draw) noexcept {
    auto value = billboard_style(source);
    value.flip_x = source.flip_x;
    value.clip_bottom = source.clip_bottom;
    value.filter = static_cast<TextureFilter3D>(source.filter);
    value.color = {uint8_t(source.r), uint8_t(source.g), uint8_t(source.b)};
    const auto &asset = *draw.sprite->sprite;
    const auto &grid = asset.clips;
    const auto columns = unsigned(asset.image->surface.bounds.w) / grid.frame_width;
    value.source_x = uint16_t((draw.cell % columns) * grid.frame_width);
    value.source_y = uint16_t((draw.cell / columns) * grid.frame_height);
    value.source_width = uint16_t(grid.frame_width); value.source_height = uint16_t(grid.frame_height);
    return value;
  }

  inline Billboard3DValue ui_billboard(const Ui3D &source, const SceneBillboard3D &draw) noexcept {
    auto value = billboard_style(source);
    value.source_width = draw.panel->width(); value.source_height = draw.panel->height();
    return value;
  }
}
