#pragma once

#include "edit_history.hpp"
#include "frame_timing_controls.hpp"
#include "terrain_tiles.hpp"
#include "tileset_descriptor.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace editor {
  /// @brief The Tilesets tab's Undo and Redo: frame duration edits and terrain edits, in the order they were made.
  class TilesetHistory {
  public:
    /// @brief One Undo step for a terrain edit: every terrain set, and the set and tag color selected, before it.
    struct TerrainChange {
      /// The tileset's terrain sets.
      std::vector<sdk::TerrainSet> terrains;
      /// Selected terrain set index, or -1.
      int set = -1;
      /// Selected tag color ID; 0 is no terrain.
      int color = 0;
    };
    /// @brief One Undo step for a restored safety copy: everything in the tab that Save writes, before it.
    struct RestoreChange {
      /// The tileset.
      sdk::TilesetDescriptor descriptor;
      /// Edited tile size in pixels.
      int tile_size = 0;
      /// Edited transparent colour.
      std::array<char, 7> transparent{};
      /// Text of a tileset that is edited as text.
      std::string native_source;
      /// The saved file this state equals; nothing when it had unsaved edits.
      std::optional<std::string> saved;
    };
    /// @brief One Undo step.
    using Entry = std::variant<FrameDurationChange, TerrainChange, RestoreChange>;

    /// @brief Records the state before a new edit and clears Redo.
    /// @param entry The step that undoes the edit.
    void record(Entry entry) {
      push_history(undo_, std::move(entry));
      redo_.clear();
    }

    /// @brief Reports whether Undo or Redo has a step.
    /// @param redo True to ask about Redo.
    /// @return True when apply() would change something.
    bool can(bool redo) const { return !(redo ? redo_ : undo_).empty(); }

    /// @brief Drops the frame duration steps, whose frame positions an added, moved or removed frame makes stale.
    void drop_durations() {
      const auto duration = [](const Entry &entry) { return std::holds_alternative<FrameDurationChange>(entry); };
      undo_.erase(std::remove_if(undo_.begin(), undo_.end(), duration), undo_.end());
      redo_.erase(std::remove_if(redo_.begin(), redo_.end(), duration), redo_.end());
    }

    /// @brief Undoes or redoes one step and selects what it changed.
    /// @tparam Tab Has `descriptor`, `selected_tile`, `animation_frame`, `terrain_set`, `terrain_color`,
    ///   `tile_size_draft`, `transparent`, `native_source`, `original` (the saved file) and `dirty`, which is set unless a
    ///   restored copy's step goes back to the saved file.
    /// @param redo True for Redo.
    /// @param tab The tileset being edited.
    /// @return True when the step changed the terrains.
    template<class Tab> bool apply(bool redo, Tab &tab) {
      auto &from = redo ? redo_ : undo_;
      auto &to = redo ? undo_ : redo_;
      auto entry = std::move(from.back());
      from.pop_back();
      bool terrain = false;
      tab.dirty = true;
      if(auto *restored = std::get_if<RestoreChange>(&entry)) {
        tab.dirty = restored->saved != tab.original;
        restored->saved.reset();
        std::swap(tab.descriptor, restored->descriptor);
        std::swap(tab.tile_size_draft, restored->tile_size);
        std::swap(tab.transparent, restored->transparent);
        std::swap(tab.native_source, restored->native_source);
        tab.terrain_set = -1;
        tab.terrain_color = 0;
        tab.animation_frame = 0;
        terrain = true;
      } else if(auto *duration = std::get_if<FrameDurationChange>(&entry)) {
        auto &animations = tab.descriptor.animations;
        const auto clip = std::find_if(animations.begin(), animations.end(), [&](const auto &clip) { return clip.name == duration->animation; });
        duration->exchange(clip->frames.at(duration->frame).duration_ms);
        tab.selected_tile = int(duration->cell);
        tab.animation_frame = duration->frame;
      } else {
        auto &change = std::get<TerrainChange>(entry);
        std::swap(tab.descriptor.terrains, change.terrains);
        std::swap(tab.terrain_set, change.set);
        std::swap(tab.terrain_color, change.color);
        terrain = true;
      }
      to.push_back(std::move(entry));
      return terrain;
    }

  private:
    std::vector<Entry> undo_, redo_;
  };
}
