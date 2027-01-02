#pragma once

#include "scene_preview.hpp"
#include "map_edit.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Shared by the source files of ScenePreview; not part of the editor's interface.
namespace editor {
  namespace fs = std::filesystem;

  /// @brief A native map and its solidity sidecar as one document: tiles, paint settings, the current stroke and
  /// map Undo. Every scene view of the map shares it through MapDocuments.
  struct MapDocument {
    /// @param path Project-relative .map path.
    explicit MapDocument(fs::path path):path(std::move(path)),display_path(this->path.generic_u8string()) {}

    // For an appended layer, layer is the previous paint target and added_layer is its name.
    // Order and solidity edits each carry the previous value instead of tile art.
    struct CellEdit {
      /// @brief The cell, packed by cell_key().
      uint64_t cell;
      /// @brief Tile before the edit.
      blit::TileRef tile = 0;
      /// @brief Tile transform before the edit.
      uint8_t transform = 0;
      /// @brief Solidity override before the edit.
      sdk::SolidOverride solidity = sdk::SolidOverride::Inherit;
      /// @brief Whether a chunk stored the cell before the edit.
      bool stored=true;
    };
    /// @brief The whole map and its solidity before a safety copy was restored.
    struct Restored {
      /// @brief The map; null when only the solidity was restored.
      std::unique_ptr<blit::Map> map;
      /// @brief Solidity overrides.
      TilePreview::SolidOverrides solid;
      /// @brief Revision of the sidecar, when the step changes both files.
      std::optional<uint64_t> sidecar_revision;
    };
    /// @brief One map Undo step.
    struct TileEdit {
      size_t layer;uint64_t cell;
      blit::TileRef tile;uint8_t transform;
      /// @brief Map revision before the edit.
      uint64_t revision = 0;
      /// @brief Name of the appended layer, for a layer addition.
      std::string added_layer{};
      /// @brief Previous layer order, for an order edit.
      std::optional<int32_t> order{};
      /// @brief Previous solidity, for a solidity edit; such edits change the sidecar.
      std::optional<sdk::SolidOverride> solidity{};
      /// @brief Revision of the edited file before the edit.
      uint64_t file_revision = 0;
      // One original snapshot per changed cell in a stroke.
      std::vector<CellEdit> cells{};
      /// @brief Previous layer properties, for a property edit.
      std::optional<LayerProperties> properties{};
      /// @brief Previous map, for a restored safety copy.
      std::optional<Restored> restored{};
    };

    /// @brief Saved and current revisions of one file of the document.
    struct FileRevision {
      /// @brief Revision of the content now, and of the content on disk.
      uint64_t current = 0, saved = 0;
      /// @brief Reports unsaved edits.
      /// @return True when the file needs saving.
      bool dirty() const { return current != saved; }
    } native, sidecar;

    /// @brief The file an edit changes.
    /// @param edit An Undo step.
    /// @return The sidecar for solidity edits, otherwise the native map.
    FileRevision &edit_file(const TileEdit &edit) { return edit.solidity ? sidecar : native; }

    /// @brief The solidity sidecar beside the map.
    /// @return Project-relative .map.json path.
    fs::path sidecar_path() const { auto file = path; file += ".json"; return file; }

    /// @brief Ends the current paint stroke, so the next dab starts a new Undo step.
    void finish_stroke() {
      stroke_owner = nullptr;
      stroke_last.reset();
      stroke_origin.reset();
      stroke_seen.clear();
      stroke_recorded = false;
    }

    /// @brief Records a finished edit as one Undo step and clears Redo.
    /// @param edit The previous state.
    void record_edit(TileEdit edit) {
      finish_stroke();
      edit.revision = revision;
      auto &file = edit_file(edit);
      edit.file_revision = file.current;
      push_history(undo, std::move(edit));
      redo.clear();
      revision = ++next_revision;
      file.current = revision;
    }
    // A stroke is one undo step, but every cell it changes is a new revision: the viewport composite and the route
    // check are cached on the revision, so a cell painted without one would stay hidden until the next edit.
    void record_paint(CellEdit cell) {
      if(!stroke_seen.insert(cell.cell).second) return;
      if(!stroke_recorded) {
        TileEdit edit{layer, 0, 0, 0};
        edit.solidity = solid_brush;
        edit.revision = revision;
        edit.file_revision = edit_file(edit).current;
        push_history(undo, std::move(edit));
        redo.clear();
        stroke_recorded = true;
      }
      revision = ++next_revision;
      edit_file(undo.back()).current = revision;
      undo.back().cells.push_back(cell);
      save_error.clear();
    }

    /// @brief The loaded map and its tile art.
    TilePreview tiles;
    /// @brief Project-relative .map path.
    fs::path path;
    /// @brief path() as UTF-8 with / separators.
    std::string display_path;
    /// @brief The tileset shown and painted, and the last metadata and save problems.
    std::string tileset, metadata_error, save_error;
    /// @brief The sidecar text as loaded or last saved; empty when the map has none.
    std::optional<std::string> sidecar_original;
    /// @brief Tile properties of the map's tilesets.
    sdk::TilesetDescriptor::Properties tile_properties;
    /// @brief Terrain sets of the tileset, in map references.
    std::vector<sdk::TerrainSet> terrains;
    /// @brief The terrain brush, in map references.
    std::optional<sdk::TerrainSet> terrain_brush;
    /// @brief Terrain colour the brush paints; 0 erases transitions.
    uint8_t terrain_color = 0;
    /// @brief The last paint problem.
    std::string terrain_error;
    /// @brief New layer name draft, and its problem.
    std::string new_layer, layer_error;
    /// @brief The layer that the Layers panel's numeric boxes edit.
    size_t number_owner = SIZE_MAX;
    /// @brief Tileset the user chose in View options; kept across reloads.
    std::string preferred_tileset;
    /// @brief Map Undo and Redo stacks.
    std::vector<TileEdit> undo, redo;
    /// @brief Content revision, and the last revision handed out.
    uint64_t revision = 0, next_revision = 0;
    /// @brief Counts loads from disk.
    uint64_t load_revision = 0;
    /// @brief Paint target layer index.
    size_t layer = 0;
    // Stable native ref, with a separate negative no-brush sentinel.
    int64_t brush = -1;
    /// @brief Tile brush.
    TileStamp stamp;
    enum class Tool { Pencil, Rectangle, Fill } tool = Tool::Pencil;
    // First dab, even when it did not change a cell.
    std::optional<blit::Point> stroke_origin;
    // Rectangle and right-drag pick corners, in cells.
    std::optional<std::pair<int, int>> drag_start, pick_start;
    /// @brief Scratch cells of the last fill.
    std::vector<std::pair<blit::Point,blit::TileRef>> flood_region;
    /// @brief Solidity brush; empty while painting tiles.
    std::optional<sdk::SolidOverride> solid_brush;
    /// @brief The view painting the current stroke, or null.
    ScenePreview *stroke_owner = nullptr;
    /// @brief Cells the current stroke already recorded.
    std::set<uint64_t> stroke_seen;
    /// @brief The last cell the stroke painted, for connecting drags.
    std::optional<blit::Point> stroke_last;
    /// @brief ImGui frame the stroke last painted.
    int stroke_frame = -1;
    /// @brief Whether the stroke has its Undo step.
    bool stroke_recorded = false;
    /// @brief Whether the sidecar is an authored project file.
    bool sidecar_writable = false;
    /// @brief Load state, paint mode, whether paint mode was set once, and whether the map is an authored project file.
    bool loaded = false, paint = false, paint_initialized = false, writable = false;
  };

  /// @brief Largest scene file the editor reads or writes, in bytes.
  constexpr int scene_file_limit = 1024 * 1024;
  /// @brief Largest map sidecar or tileset descriptor the scene view reads, in bytes.
  constexpr int map_sidecar_limit = 16 * 1024 * 1024;

  /// @brief Resolves a project-relative file inside the project.
  /// @param root Project root.
  /// @param path Project-relative path.
  /// @return Canonical path, links followed; empty when the file is missing, not a regular file or outside the project.
  inline fs::path scene_path(const fs::path &root, std::string_view path) {
    return resolve_project_file(root, fs::u8path(path), true);
  }

  /// @brief Reads a whole text file within a size limit.
  /// @param path File to read.
  /// @param text Receives the contents.
  /// @param limit Largest size accepted, in bytes.
  /// @return False when the file is missing, unreadable or too large.
  inline bool read_text(const fs::path &path, std::string &text, size_t limit = scene_file_limit) {
    return read_file_limited(path, limit, text);
  }

  /// @brief Formats a scene parse error as file:line: message.
  /// @param error The error.
  /// @return The message.
  inline std::string scene_diagnostic(const sdk::SceneError &error) {
    return std::string(error.file) + ':' + std::to_string(error.line) + ": " + error.message;
  }
}
