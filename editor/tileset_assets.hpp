#pragma once

#include "preview_image.hpp"
#include "tile_tools.hpp"
#include "split_pane.hpp"
#include "tileset_descriptor.hpp"
#include "frame_timing_controls.hpp"

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {
  class TilesetAssets {
  public:
    struct MapBrush {
      int64_t brush = -1; // Local reference in the selected native tileset, or -1.
      std::function<void(const TileStamp &)> select_stamp;
      std::function<void(const sdk::TerrainSet &, uint8_t)> select_terrain;
      std::function<void(const sdk::TerrainSet &)> refresh_terrain; // Edited tags reach an active terrain brush.
    };

    TilesetAssets(SDL_Renderer *renderer, const std::filesystem::path &root);
    void open(const std::string &path);
    std::vector<std::string> open_paths() const {
      std::vector<std::string> paths;
      for(const auto &entry : tabs_) paths.push_back(entry.first);
      return paths;
    }
    void draw(const std::string &map_tileset, const MapBrush &map,
              const std::function<void()> &refresh_files, const std::function<std::vector<std::string>()> &list_pngs);
    const std::string &active_path() const { return active_tab_; }
    void revert(const std::string &path);
    bool active_dirty() const;
    void save(bool all);
    bool dirty() const;
    bool can_history(bool redo) const;
    void history(bool redo);
    bool uses_file(const std::function<bool(std::string_view)> &matches) const;

  private:
    struct Tab {
      sdk::TilesetDescriptor descriptor;
      std::string original,error,delete_property,native_source;
      std::array<char, 7> transparent{};
      std::array<char, 128> property_name{};
      std::array<char, 128> animation_name{};
      PreviewImage preview;
      int selected_tile = 1;
      size_t animation_frame = 0;
      int tile_size_draft = blit::default_tile_size;
      int terrain_set = -1, terrain_color = 0;
      std::array<char, 128> terrain_name{};
      std::array<char, 128> terrain_color_name{};
      int palette_zoom = 0; // 0 fits the panel.
      SplitState split{.60f,.55f};
      std::optional<std::pair<int, int>> drag_anchor; // Atlas cell where a rectangle drag began.
      int selection[4] = {0, 0, 0, 0};                // Last selected atlas rectangle, in cells.
      bool tag_terrain = false, coverage_empty = false;
      std::optional<std::vector<sdk::TerrainTile>> detect_undo; // The set's tags before the last detection.
      int detect_undo_set = -1;
      std::string detect_status;
      std::map<std::tuple<std::string,size_t,uint32_t>,FrameDurationDraft> duration_drafts;
      std::vector<FrameDurationChange> duration_undo,duration_redo;
      bool timing_pending() const {return pending_frame_durations(duration_drafts);}
      bool loaded=false,dirty=false,native_fields=false;
    };

    void load(const std::string &path, Tab &tab);
    void save(const std::string &path, Tab &tab);
    void draw_tiles(Tab &tab, bool matches_map, const MapBrush &map);
    void draw_properties(Tab &tab);
    void draw_animation(Tab &tab);
    void draw_terrains(Tab &tab, bool matches_map, const MapBrush &map);
    bool tag_terrain_at(Tab &tab, int tile, float fx, float fy, uint8_t color);
    bool detect_terrain(Tab &tab);
    void draw_import();
    void choose_png(std::string path);
    void import_png();

    SDL_Renderer *renderer_;
    std::filesystem::path root_;
    std::map<std::string, Tab> tabs_;
    std::string active_tab_, pending_tab_, map_tileset_, map_tab_, error_, import_error_;
    bool refresh_pending_ = false;
    std::vector<std::string> project_pngs_;
    std::string import_source_, import_descriptor_, import_image_;
    int import_tile_size_ = blit::default_tile_size;
  };
}
