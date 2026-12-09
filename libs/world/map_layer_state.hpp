#pragma once

#include "types/map.hpp"
#include <array>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace sdk {
  enum class MapBlendMode { Normal, Add, Multiply, Screen, Overlay, Darken, Lighten, Dodge, Burn, HardLight, SoftLight, Difference, Exclusion };

  inline MapBlendMode map_blend_mode(std::string_view name) {
    constexpr std::array<std::string_view, 13> names{{"normal", "add", "multiply", "screen", "overlay", "darken", "lighten", "color-dodge", "color-burn", "hard-light", "soft-light", "difference", "exclusion"}};
    for(size_t i = 0; i < names.size(); ++i) if(name == names[i]) return static_cast<MapBlendMode>(i);
    throw std::invalid_argument("Unsupported native map blend mode: " + std::string(name));
  }

  struct MapLayerState {
    const blit::MapLayer *source = nullptr;
    blit::MapProjectionPoint offset{}, parallax{1, 1};
    blit::Pen tint{255, 255, 255, 255};
    float opacity = 1;
    MapBlendMode blend = MapBlendMode::Normal;
    bool visible = true;

    // Camera/viewport is projected; render offsets and parallax never alter cells.
    blit::MapProjectionRect viewport(blit::MapProjectionRect view, blit::MapProjectionPoint parallax_origin = {}) const {
      const double x = (view.x - parallax_origin.x) * parallax.x + parallax_origin.x - offset.x;
      const double y = (view.y - parallax_origin.y) * parallax.y + parallax_origin.y - offset.y;
      return {x, y, view.w, view.h};
    }
  };

  // Call once after structural/attribute edits, not once per visible tile/frame.
  // The returned source pointers borrow the native map.
  inline std::vector<MapLayerState> prepare_map_layers(const blit::Map &map) {
    std::vector<MapLayerState> result;
    result.reserve(map.layer_order.size());
    const auto multiply = [](uint8_t a, uint8_t b) { return uint8_t((unsigned(a) * b + 127) / 255); };
    for(const auto &key : map.layer_order) {
      const auto &source = map.layers.at(key);
      MapLayerState value;
      value.source = &source;
      value.offset = source.offset;
      value.parallax = source.parallax;
      value.opacity = source.opacity;
      value.tint = blit::Pen(int(source.tint >> 24), int((source.tint >> 16) & 255), int((source.tint >> 8) & 255), int(source.tint & 255));
      value.visible = source.visible;
      value.blend = map_blend_mode(source.blend_mode);
      if(source.parent >= 0) {
        const auto &parent = result.at(size_t(source.parent));
        value.offset.x += parent.offset.x; value.offset.y += parent.offset.y;
        value.parallax.x *= parent.parallax.x; value.parallax.y *= parent.parallax.y;
        value.opacity *= parent.opacity;
        value.visible = value.visible && parent.visible;
        value.tint = blit::Pen(multiply(value.tint.r, parent.tint.r), multiply(value.tint.g, parent.tint.g), multiply(value.tint.b, parent.tint.b), multiply(value.tint.a, parent.tint.a));
      }
      if(!std::isfinite(value.offset.x) || !std::isfinite(value.offset.y) || !std::isfinite(value.parallax.x) || !std::isfinite(value.parallax.y))
        throw std::invalid_argument("Inherited native map layer attributes exceed finite coordinates.");
      result.push_back(value);
    }
    return result;
  }
}
