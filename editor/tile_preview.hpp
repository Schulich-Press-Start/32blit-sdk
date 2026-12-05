#pragma once

#include "../32blit/types/map.hpp"
#include "map_solidity.hpp"
#include "tileset_descriptor.hpp"
#include "preview_image.hpp"
#include <algorithm>
#include <filesystem>
#include <imgui.h>
#include <SDL.h>

namespace editor {
  class TilePreview {
  public:
    void load(SDL_Renderer *renderer, const std::filesystem::path &map, const std::filesystem::path &atlas,
              std::string_view transparent, int tile_size = blit::default_tile_size,
              std::vector<sdk::TileAnimation> animations = {});
    void draw_layer(ImDrawList &draw, const blit::MapLayer &layer, ImVec2 top, ImVec2 bottom,
                    double x, double y, double zoom, const blit::TileFrameMap *frame_ids) const;
    void draw_property(ImDrawList &draw, const sdk::TilesetDescriptor::Assignments *property, bool solid,
                       ImVec2 top, ImVec2 bottom, double x, double y, double zoom) const;
    // One untransformed atlas tile (one-based) in a screen rectangle; ignores 0 and out-of-range IDs.
    void draw_tile(ImDrawList &draw, uint8_t tile, ImVec2 min, ImVec2 max, ImU32 tint = IM_COL32_WHITE) const;
    const auto &animations() const { return animations_; }
    sdk::MapSolidity &solid_overrides() { return solid_overrides_; }
    const sdk::MapSolidity &solid_overrides() const { return solid_overrides_; }
    void draw_layers(size_t &selected);
    void append_layer(const std::string &name);
    void pop_layer(); // Undo of an append, after all edits to that layer have been undone.
    const std::string &error() const { return error_; }
    blit::Map *map() const { return map_.get(); }
    bool visible(size_t layer) const { return layer < visible_.size() && visible_[layer]; }
    int tile_count() const { return map_ && atlas_.texture ? blit::atlas_tile_count(atlas_.width, atlas_.height, map_->tile_size()) : 0; }
    bool unchanged(const std::filesystem::path &path) const;
    bool save(const std::filesystem::path &path, std::string &error);
    PreviewImage release_atlas() { return std::move(atlas_); }

  private:
    void draw(ImDrawList &draw, ImVec2 top, ImVec2 bottom, double x, double y, double zoom,
              const blit::MapLayer *layer, const blit::TileFrameMap *frame_ids,
              const sdk::TilesetDescriptor::Assignments *property, bool solid) const;
    std::unique_ptr<blit::Map> map_;
    PreviewImage atlas_;
    std::vector<sdk::TileAnimation> animations_;
    sdk::MapSolidity solid_overrides_;
    std::vector<uint8_t> visible_;
    std::vector<uint8_t> original_;
    std::string error_;
  };
}
