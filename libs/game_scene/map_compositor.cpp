#include "map_compositor.hpp"
#include "map_layer_state.hpp"

#include <algorithm>
#include <cmath>

namespace sdk {
  namespace {
    using Blend = MapBlendMode;
    float channel(Blend mode, float b, float s) {
      switch(mode) {
        case Blend::Normal: return s;
        case Blend::Add: return std::min(1.0f, b + s);
        case Blend::Multiply: return b * s;
        case Blend::Screen: return b + s - b * s;
        case Blend::Overlay: return b <= .5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s);
        case Blend::Darken: return std::min(b, s);
        case Blend::Lighten: return std::max(b, s);
        case Blend::Dodge: return b == 0 ? 0 : s == 1 ? 1 : std::min(1.0f, b / (1 - s));
        case Blend::Burn: return b == 1 ? 1 : s == 0 ? 0 : 1 - std::min(1.0f, (1 - b) / s);
        case Blend::HardLight: return s <= .5f ? 2 * b * s : 1 - 2 * (1 - b) * (1 - s);
        case Blend::SoftLight: {
          const float d = b <= .25f ? ((16 * b - 12) * b + 4) * b : std::sqrt(b);
          return s <= .5f ? b - (1 - 2 * s) * b * (1 - b) : b + (2 * s - 1) * (d - b);
        }
        case Blend::Difference: return std::fabs(b - s);
        case Blend::Exclusion: return b + s - 2 * b * s;
      }
      return s;
    }
    uint8_t multiply(uint8_t a, uint8_t b) { return uint8_t((unsigned(a) * b + 127) / 255); }
    bool neutral_tint(const blit::Pen &tint) { return tint.r == 255 && tint.g == 255 && tint.b == 255 && tint.a == 255; }
    struct PixelStyle { const MapLayerState *layer; uint8_t opacity; };
    void paint_pixel(void *context, blit::Surface &target, blit::Point point, blit::Pen source) {
      const auto &style = *static_cast<const PixelStyle *>(context);
      const auto &tint = style.layer->tint;
      if(!source.a || !style.opacity) return;
      if(!neutral_tint(tint)) {
        // Independent source-over Multiply followed by destination-in with the
        // original image and tint alpha. Translucent image RGB is alpha-aware.
        const unsigned alpha = source.a;
        const auto tinted = [alpha](unsigned color, unsigned tint) {
          return uint8_t((tint * (65025u - alpha * 255u + color * alpha) + 32512u) / 65025u);
        };
        source.r = tinted(source.r, tint.r); source.g = tinted(source.g, tint.g); source.b = tinted(source.b, tint.b);
        source.a = multiply(source.a, tint.a);
        if(!source.a) return;
      }
      if(style.layer->blend == Blend::Add) {
        const auto back = target.get_pixel(point);
        const unsigned alpha = source.a;
        if(unsigned(back.a) + alpha >= 255) {
          const auto plus = [&](unsigned b, unsigned s) { return std::min(255u, (b * back.a + s * alpha + 127u) / 255u); };
          source = blit::Pen(int(plus(back.r,source.r)), int(plus(back.g,source.g)), int(plus(back.b,source.b)), style.opacity);
        } else {
          // Encode saturated premultiplied Plus as an equivalent source-over
          // source, then let Surface apply coverage/masks and its native format.
          const unsigned remaining = 255u - back.a;
          const auto plus = [&](unsigned b, unsigned s) { return (b * back.a + s * remaining + 127u) / 255u; };
          source = blit::Pen(int(plus(back.r,source.r)), int(plus(back.g,source.g)), int(plus(back.b,source.b)),
            multiply(uint8_t((alpha * 255u + remaining / 2) / remaining), style.opacity));
        }
      } else {
        if(style.layer->blend != Blend::Normal) {
          const auto back = target.get_pixel(point);
          const auto blend = [&](uint8_t b, uint8_t s) {
            const float backdrop = back.a ? float(multiply(b, back.a)) / back.a : 0;
            const float foreground = float(multiply(s, source.a)) / source.a;
            const float result = (1 - back.a / 255.0f) * s + back.a * channel(style.layer->blend, backdrop, foreground);
            return int(std::lround(std::clamp(result, 0.0f, 255.0f)));
          };
          source = blit::Pen(blend(back.r, source.r), blend(back.g, source.g), blend(back.b, source.b), source.a);
        }
        source.a = multiply(source.a, style.opacity);
      }
      target.pen = source;
      target.pixel(point);
    }
  }

  struct MapCompositor::State {
    using Layer = MapLayerState;
    std::vector<Layer> layers;
    std::vector<size_t> order;
  };

  MapCompositor::MapCompositor() = default;
  MapCompositor::~MapCompositor() = default;
  MapCompositor::MapCompositor(MapCompositor &&) noexcept = default;
  MapCompositor &MapCompositor::operator=(MapCompositor &&) noexcept = default;

  void MapCompositor::prepare(std::shared_ptr<const NativeMapAsset> asset) {
    auto state = std::make_unique<State>();
    if(asset) {
      state->layers = prepare_map_layers(*asset->map);
      state->order.reserve(state->layers.size());
      for(size_t i = 0; i < state->layers.size(); ++i) state->order.push_back(i);
      std::stable_sort(state->order.begin(), state->order.end(), [&](size_t a, size_t b) { return state->layers[a].source->layer > state->layers[b].source->layer; });
    }
    asset_ = std::move(asset);
    state_ = std::move(state);
  }

  size_t MapCompositor::layer_count() const { return state_ ? state_->layers.size() : 0; }
  const blit::MapLayer &MapCompositor::layer(size_t index) const { return *state_->layers.at(index).source; }
  size_t MapCompositor::memory_size() const {
    return sizeof(*this) + (state_ ? sizeof(State) + state_->layers.capacity() * sizeof(State::Layer) + state_->order.capacity() * sizeof(size_t) : 0);
  }

  void MapCompositor::draw_layer(size_t index, blit::Surface &target, blit::MapProjectionRect viewport, blit::Point destination, uint32_t time, float scale) const {
    if(!state_ || !asset_ || !std::isfinite(scale) || scale <= 0 || viewport.empty()) return;
    const auto &value = state_->layers.at(index);
    if(value.source->kind == blit::MapLayerKind::Group || !value.visible || value.opacity <= 0 || !value.tint.a) return;
    const auto local = value.viewport(viewport, asset_->parallax_origin);
    if(local.empty()) return;
    const auto old_clip = target.clip;
    const int left = std::max({0, old_clip.x, destination.x}), top = std::max({0, old_clip.y, destination.y});
    const double right = std::min({double(target.bounds.w), double(old_clip.x) + old_clip.w, double(destination.x) + viewport.w * scale});
    const double bottom = std::min({double(target.bounds.h), double(old_clip.y) + old_clip.h, double(destination.y) + viewport.h * scale});
    if(!(right > left && bottom > top)) return;
    const blit::Rect area(left, top, int(std::ceil(right)) - left, int(std::ceil(bottom)) - top);
    target.clip = area;
    const auto old_pen = target.pen;
    const auto frames = tile_animation_frames(asset_->animations, time);
    const bool plain = value.blend == Blend::Normal && value.opacity == 1 && neutral_tint(value.tint);
    const blit::MapProjectionRect visible(local.x + double(area.x - destination.x) / scale, local.y + double(area.y - destination.y) / scale,
      double(area.w) / scale, double(area.h) / scale);
    PixelStyle style{&value, 255};
    const auto render_art = [&](const blit::MapTileArt &art, blit::MapProjectionPoint anchor, blit::MapProjectionPoint pivot,
                                blit::MapProjectionPoint size, uint8_t transform, double rotation, double object_opacity = 1) {
      const auto alpha = target.alpha;
      if(plain) target.alpha = multiply(alpha, uint8_t(std::lround(object_opacity * 255)));
      style.opacity = uint8_t(std::lround(double(value.opacity) * object_opacity * 255));
      blit::draw_map_art(target, art, anchor, pivot, size, transform, asset_->map->projection.kind == blit::MapProjectionKind::Hexagonal,
        rotation, scale, plain ? nullptr : paint_pixel, &style);
      target.alpha = alpha;
    };
    const auto draw_art = [&](const blit::MapTileArt &art, blit::MapProjectionPoint anchor, blit::MapProjectionPoint pivot,
                              blit::MapProjectionPoint size, uint8_t transform, double rotation, double object_opacity = 1) {
      anchor.x = destination.x + (anchor.x - local.x) * scale;
      anchor.y = destination.y + (anchor.y - local.y) * scale;
      render_art(art, anchor, pivot, size, transform, rotation, object_opacity);
    };
    const auto tile_art = [&](blit::TileRef ref) -> const blit::MapTileArt * {
      const auto found = std::lower_bound(asset_->prepared_tiles.begin(), asset_->prepared_tiles.end(), ref,
        [](const blit::MapTileArt &art, blit::TileRef id) { return art.ref < id; });
      return found == asset_->prepared_tiles.end() || found->ref != ref ? nullptr : &*found;
    };
    if(value.source->kind == blit::MapLayerKind::Tile) {
      if(plain && scale == 1) value.source->draw(target, asset_->prepared_tiles, visible, {area.x, area.y}, &frames);
      else value.source->for_each_visible_tile(visible, asset_->map->art_overhang, [&](blit::Point cell, blit::TileRef ref, uint8_t transform, blit::Rect) {
        const auto *art = tile_art(frames[ref]);
        // Known nonvisual native definition, validated during preparation.
        if(!art) return;
        const auto size = art->draw_size.x > 0 && art->draw_size.y > 0 ? art->draw_size : blit::MapProjectionPoint(art->source.size());
        draw_art(*art, blit::map_tile_position(asset_->map->projection, cell, size, art->offset, art->box_size), {}, size, transform, 0);
      });
    } else if(value.source->kind == blit::MapLayerKind::Image && index < asset_->image_layers.size()) {
      const auto &image = asset_->image_layers[index];
      if(image.page != UINT32_MAX) {
        auto &sheet = *asset_->prepared_pages[image.page];
        style.opacity = uint8_t(std::lround(value.opacity * 255));
        blit::draw_map_texture(target, sheet, image.position, local, destination, scale, image.repeat_x, image.repeat_y,
          plain ? nullptr : paint_pixel, &style);
      }
    } else if(value.source->kind == blit::MapLayerKind::Object && index < asset_->object_layers.size()) {
      for(const auto &object : asset_->object_layers[index]) {
        if(!object.visible || object.opacity <= 0 || object.size.x <= 0 || object.size.y <= 0) continue;
        blit::MapTileArt image_art;
        const blit::MapTileArt *art;
        const NativeMapData::TileArt *data = nullptr;
        if(object.page != UINT32_MAX) {
          auto *page = asset_->prepared_pages[object.page];
          image_art = {page, {0, 0, page->bounds.w, page->bounds.h}, {}, {}}; art = &image_art;
        } else {
          art = tile_art(frames[object.tile]);
          if(art) data = &asset_->tiles.at(art->ref);
        }
        if(!art) continue;
        auto size = object.size;
        if(data && data->preserve_aspect) {
          const double factor = std::min(size.x / art->source.w, size.y / art->source.h);
          size = {art->source.w * factor, art->source.h * factor};
        }
        const blit::MapProjectionPoint offset = data ? blit::MapProjectionPoint(data->native_offset.x * size.x / art->source.w,
          data->native_offset.y * size.y / art->source.h) : blit::MapProjectionPoint();
        const auto pivot = blit::map_art_pivot(object.size, size, object.pivot, offset);
        draw_art(*art, asset_->map->logical_to_world_precise(object.position), pivot, size, object.transform, object.rotation, object.opacity);
      }
    }
    target.pen = old_pen;
    target.clip = old_clip;
  }

  void MapCompositor::draw(blit::Surface &target, blit::MapProjectionRect viewport, blit::Point destination, uint32_t time, float scale) const {
    if(state_) for(const auto index : state_->order) draw_layer(index, target, viewport, destination, time, scale);
  }
}
