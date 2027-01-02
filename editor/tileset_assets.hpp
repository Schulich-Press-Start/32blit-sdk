#pragma once

#include "asset_path_ui.hpp"
#include "preview_image.hpp"
#include "safety_copy.hpp"
#include "tile_tools.hpp"
#include "split_pane.hpp"
#include "tileset_descriptor.hpp"
#include "frame_timing_controls.hpp"
#include "tileset_history.hpp"
#include "numeric_field.hpp"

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
  /// @brief The Tilesets panel: one tab per open .tileset.json, editing tiles, properties, animations and terrains.
  class TilesetAssets {
  public:
    /// @brief Links to the map paint tools, so picking in a tileset sets the brush of a map that uses it.
    struct MapBrush {
      /// Local reference in the selected native tileset, or -1.
      int64_t brush = -1;
      /// Sets the map's stamp brush from an atlas selection.
      std::function<void(const TileStamp &)> select_stamp;
      /// Sets the map's terrain brush to one colour of a terrain set.
      std::function<void(const sdk::TerrainSet &, uint8_t)> select_terrain;
      /// Passes edited tags to an active terrain brush.
      std::function<void(const sdk::TerrainSet &)> refresh_terrain;
    };

    /// @param renderer Renderer for atlas textures.
    /// @param root Project root.
    TilesetAssets(SDL_Renderer *renderer, const std::filesystem::path &root);
    /// @brief Opens a tileset in a tab and selects it, or selects its existing tab. Errors show in the panel.
    /// @param path Project-relative .tileset.json, or a PNG whose descriptor sits beside it.
    void open(const std::string &path);
    /// @brief Paths of every open tab, for the saved layout.
    /// @return Project-relative paths, sorted.
    std::vector<std::string> open_paths() const {
      std::vector<std::string> paths;
      for(const auto &entry : tabs_) paths.push_back(entry.first);
      return paths;
    }
    /// @brief Draws the panel.
    /// @param map_tileset Tileset of the map open in the viewport; its tab drives `map`. Empty when none.
    /// @param map Links to the map paint tools.
    /// @param refresh_files Called after the panel creates project files, so the file list rescans.
    /// @param list_pngs Lists project PNGs for the import dialog.
    void draw(const std::string &map_tileset, const MapBrush &map,
              const std::function<void()> &refresh_files, const std::function<std::vector<std::string>()> &list_pngs);
    /// @brief Path of the selected tab.
    /// @return Project-relative path; empty when no tab is open.
    const std::string &active_path() const { return active_tab_; }
    /// @brief Reloads a tab from disk, dropping its unsaved edits.
    /// @param path Project-relative path of an open tab; unknown paths are ignored.
    void revert(const std::string &path);
    /// @brief Reports whether the selected tab has unsaved edits.
    /// @return True when Save would write the active tab.
    bool active_dirty() const;
    /// @brief Saves edited tabs, including committed-but-unsaved frame durations. Errors show in each tab.
    /// @param all True for every tab, false for the selected tab only.
    void save(bool all);
    /// @brief Reports whether any tab has unsaved edits.
    /// @return True when Save All would write something.
    bool dirty() const;
    /// @brief Visits every tab with unsaved edits.
    /// @param visit Called with the project-relative path and the tab's last error.
    void each_unsaved(const std::function<void(const std::string &, const std::string &)> &visit) const {
      for(const auto &[path, tab] : tabs_) if(tab.dirty || tab.timing_pending()) visit(path, tab.error);
    }
    /// @brief Reports whether the selected tab can undo or redo.
    /// @param redo True to ask about Redo.
    /// @return True when history() would change something.
    bool can_history(bool redo) const;
    /// @brief Undoes or redoes one step in the selected tab.
    /// @param redo True for Redo.
    void history(bool redo);
    /// @brief Reports whether an open tab is, or draws its atlas from, a file, so the file is not deleted under it.
    /// @param matches Tests one project-relative path.
    /// @return True when any descriptor or atlas image matches.
    bool uses_file(const std::function<bool(std::string_view)> &matches) const;
#ifndef __EMSCRIPTEN__
    /// @brief Lists every tab with unsaved edits, for the safety copies. A typed frame duration is only noted.
    /// @param kind UnsavedFile::kind of the entries.
    /// @param files Receives one entry per tab.
    void unsaved_files(const std::string &kind, std::vector<UnsavedFile> &files) const;
    /// @brief Opens a tileset with a safety copy as one Undo step.
    /// @param path Project-relative .tileset.json.
    /// @param bytes The copied descriptor.
    /// @throws std::exception When the tileset cannot be opened or the copy does not fit it.
    void restore_copy(const std::string &path, const std::string &bytes);
#endif

  private:
    friend struct EditorTestAccess;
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
      /// Atlas zoom step; 0 fits the panel.
      int palette_zoom = 0;
      SplitState split{.60f,.55f};
      /// Atlas cell where a rectangle drag began.
      std::optional<std::pair<int, int>> drag_anchor;
      /// Last selected atlas rectangle, in cells.
      int selection[4] = {0, 0, 0, 0};
      bool tag_terrain = false, coverage_empty = false;
      /// The set's tags before the last detection.
      std::optional<std::vector<sdk::TerrainTile>> detect_undo;
      int detect_undo_set = -1;
      std::string detect_status;
      TilesetHistory history;
      /// True once the current atlas tag stroke, or the focused terrain name box, recorded its Undo step.
      bool terrain_stroke = false, terrain_typing = false;
      /// Set by Undo/Redo of a terrain step, so the map brush picks up the restored set on the next draw.
      bool terrain_restored = false;
      ImGuiID duration_id = 0;
      bool timing_pending() const {return numeric_pending(duration_id);}
      bool loaded=false,dirty=false,native_fields=false;
      /// Changes with every edit of any tab, for the safety copies.
      uint64_t edits = 0;
    };

    void load(const std::string &path, Tab &tab);
    void save(const std::string &path, Tab &tab);
    static void edited(Tab &tab);
    void draw_tiles(Tab &tab, bool matches_map, const MapBrush &map);
    void draw_properties(Tab &tab);
    void draw_animation(Tab &tab);
    void draw_terrains(Tab &tab, bool matches_map, const MapBrush &map);
    bool tag_terrain_at(Tab &tab, int tile, float fx, float fy, uint8_t color);
    static void record_terrain(Tab &tab);
    bool detect_terrain(Tab &tab);
    void draw_import();
    void choose_png(std::string path);
    void import_png(const std::filesystem::path &output, const std::string &relative);

    SDL_Renderer *renderer_;
    std::filesystem::path root_;
    std::map<std::string, Tab> tabs_;
    std::string active_tab_, pending_tab_, closing_tab_, map_tileset_, map_tab_, error_;
    bool refresh_pending_ = false;
    std::vector<std::string> project_pngs_;
    std::string import_source_, import_image_;
    NewFileDialog import_dialog_{"Import Tileset PNG", "assets/tileset", "tileset", ".tileset.json", "Import"};
    int import_tile_size_ = blit::default_tile_size;
  };
}
