#pragma once

#include "project_assets.hpp"
#include "world_ui_panel.hpp"
#include "three_d_components.hpp"
#include "../three_d/detail/light_beam.hpp"
#include <cstring>
#include <memory>

namespace sdk::detail {
  // Per-placement playback/UI state; immutable sprite data and timing tables are shared.
  struct SceneBillboard3D {
    size_t object = 0;
    Billboard3D handle{};
    Texture3D texture{};
    std::shared_ptr<const SpriteAsset3D> sprite;
    std::shared_ptr<const DecalAsset3D> decal;
    std::unique_ptr<WorldUiPanel> panel;
    // The LightBeam3D of this draw in the scene's list, or no_beam.
    static constexpr uint32_t no_beam = UINT32_MAX;
    uint32_t beam = no_beam;
    // The effects::beam_taper() the texture was built for.
    float beam_taper = 0;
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

  // The fields every surface component shares. Split from the mode so a component that is
  // always placed (Decal3D) can reuse it without carrying a billboard field it would ignore.
  template<class T> Billboard3DValue billboard_shape(const T &source) noexcept {
    Billboard3DValue value;
    value.width = source.width; value.height = source.height;
    value.pivot_x = source.pivot_x; value.pivot_y = source.pivot_y;
    value.opacity = static_cast<uint8_t>(source.opacity);
    value.alpha_cutoff = static_cast<uint8_t>(source.alpha_cutoff);
    value.blend = source.blend;
    value.visible = source.visible; value.lit = source.lit;
    return value;
  }

  template<class T> Billboard3DValue billboard_style(const T &source) noexcept {
    auto value = billboard_shape(source);
    value.mode = source.billboard;
    return value;
  }

  inline Billboard3DValue sprite_billboard(const Sprite3D &source, const SceneBillboard3D &draw) noexcept {
    auto value = billboard_style(source);
    value.flip_x = source.flip_x;
    value.clip_bottom = source.clip_bottom;
    value.filter = source.filter;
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

  // A decal is placed, never turned: the entity's own pose carries the quad's orientation, which is
  // how one component does floors, walls and ceilings. depth_bias slides it along the pose's front
  // so it cannot z-fight with the surface it was stuck to; the offset is folded into the pose at
  // submission rather than stored, so moving the entity can never lose it.
  inline Billboard3DValue decal_billboard(const Decal3D &source, const SceneBillboard3D &draw) noexcept {
    auto value = billboard_shape(source);
    value.mode = BillboardMode3D::Fixed;
    value.flip_x = false; value.clip_bottom = 0;
    value.filter = source.filter;
    value.color = {uint8_t(source.r), uint8_t(source.g), uint8_t(source.b)};
    // The image is padded to power-of-two sides for the renderer, with the padding transparent.
    // Naming the source rectangle keeps that padding off the quad and keeps picking's UVs honest.
    value.source_width = draw.decal->texture.source_width;
    value.source_height = draw.decal->texture.source_height;
    return value;
  }

  // `opacity` is what the eye's place leaves of the beam.
  inline Billboard3DValue beam_billboard(const LightBeam3D &source, float opacity) noexcept {
    Billboard3DValue value;
    value.mode = BillboardMode3D::Fixed;
    value.width = std::max(source.start_width, source.end_width);
    value.height = source.length;
    value.pivot_y = 1;
    value.color = {uint8_t(source.r), uint8_t(source.g), uint8_t(source.b)};
    value.opacity = uint8_t(source.strength * opacity * 255.0f + 0.5f);
    value.blend = BillboardBlend3D::Alpha;
    value.visible = source.visible;
    value.source_width = effects::beam_image_width;
    value.source_height = effects::beam_image_height;
    return value;
  }

  /// @brief The billboard a draw other than a beam describes, whichever surface component placed it.
  template<class Object>
  inline Billboard3DValue billboard_value(const Object &object, const SceneBillboard3D &draw) noexcept {
    if(draw.sprite) return sprite_billboard(object.sprite, draw);
    if(draw.decal) return decal_billboard(object.decal, draw);
    return ui_billboard(object.ui, draw);
  }

  /// @brief The packed pixels behind a billboard's GPU texture, for update_texture and picking.
  inline const TexturePixels3D &billboard_pixels(const SceneBillboard3D &draw) noexcept {
    return draw.sprite ? draw.sprite->texture : draw.decal ? draw.decal->texture : draw.panel->texture();
  }

  /// @brief The pose a decal's quad is drawn through: the entity's pose slid forward by depth_bias.
  inline Affine3D decal_pose(const Affine3D &pose, float depth_bias) noexcept {
    if(!(depth_bias > 0)) return pose;
    Affine3D offset = pose;
    // Column 3 of the 3x4 row-major affine is the translation; the pose's local +Z is its front.
    offset.m[3] += pose.m[2] * depth_bias;
    offset.m[7] += pose.m[6] * depth_bias;
    offset.m[11] += pose.m[10] * depth_bias;
    return offset;
  }
}
