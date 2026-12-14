#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>
#include "../../32blit/types/tile_geometry.hpp"

namespace sdk {
  /// @brief Which parts of a tile a terrain set matches, as in Tiled: corners, edges, or both.
  enum class TerrainKind { Corner, Edge, Mixed };

  /// @brief One terrain of a set, such as grass or water.
  struct TerrainColor {
    std::string name, color;
    /// @brief Optional representative tile for the editor; 0 means none.
    blit::TileRef cell = 0;
  };
  /** @var TerrainColor::name
      @brief Name shown in the editor. */
  /** @var TerrainColor::color
      @brief Display colour for the editor, as stored in the tileset descriptor. */


  /// @brief A tile's terrain signature.
  struct TerrainTile {
    /// @brief One-based tile reference.
    blit::TileRef cell;
    /// @brief Terrain color per slot (0 for none), in Tiled Wang order: top edge, top-right, right edge,
    /// bottom-right, bottom edge, bottom-left, left edge, top-left. Color IDs are one-based.
    std::array<uint8_t, 8> colors;
  };

  /// @brief A terrain set of a tileset: its kind, terrains and tile signatures.
  struct TerrainSet {
    /// @brief Name shown in the editor's paint mode list.
    std::string name;
    /// @brief Corner, edge or mixed matching.
    TerrainKind kind = TerrainKind::Corner;
    /// @brief The terrains; color IDs in tile signatures are one-based indices into this list.
    std::vector<TerrainColor> colors;
    /// @brief The tiles that take part, with their signatures.
    std::vector<TerrainTile> tiles;
  };

  /// @brief The name of a terrain kind as written in tileset descriptors.
  /// @param kind The kind.
  /// @return "corner", "edge" or "mixed".
  constexpr const char *terrain_kind_name(TerrainKind kind) {
    switch(kind) {
      case TerrainKind::Corner: return "corner";
      case TerrainKind::Edge: return "edge";
      case TerrainKind::Mixed: return "mixed";
    }
    return nullptr;
  }

  /// @brief Test whether a signature slot counts for a terrain kind (corners are odd slots, edges even).
  /// @param kind The kind.
  /// @param slot Slot index from 0 to 7, in Wang order.
  /// @return true when the slot is matched.
  constexpr bool terrain_slot_active(TerrainKind kind, unsigned slot) {
    return kind == TerrainKind::Mixed ||
           (kind == TerrainKind::Corner && slot % 2 == 1) ||
           (kind == TerrainKind::Edge && slot % 2 == 0);
  }

  /// @brief Test whether every tile a terrain set names exists in the tileset image.
  /// @param sets The terrain sets.
  /// @param tile_count Number of tiles in the tileset.
  /// @return false when a set names a tile beyond tile_count.
  inline bool terrain_tiles_fit_atlas(const std::vector<TerrainSet> &sets, int tile_count) {
    for(const auto &set : sets) {
      for(const auto &color : set.colors)
        if(color.cell && color.cell > tile_count) return false;
      for(const auto &tile : set.tiles)
        if(tile.cell > tile_count) return false;
    }
    return true;
  }

  /// @brief One tile change proposed by plan_terrain_paint.
  struct TerrainPaintChange {
    /// @brief Index of the cell in the tiles array passed to plan_terrain_paint.
    size_t cell;
    /// @brief The new one-based tile reference.
    blit::TileRef tile;
    /// @brief The tile's flip and rotation bits.
    uint8_t transform;
  };

  /// @brief The cell and signature that plan_terrain_paint could not match with any tile.
  struct TerrainPaintIssue {
    /// @brief Index of the cell in the tiles array passed to plan_terrain_paint.
    size_t cell = 0;
    /// @brief The terrain signature that no tile has, in Wang order.
    std::array<uint8_t, 8> colors{};
  };

  /// Propose a whole dab without mutating the map or allocating memory. The set
  /// must have passed descriptor validation. Null transforms mean identity.
  /// Empty cell 0 has the all-zero signature. Nonempty unassigned or transformed
  /// art is refused rather than guessing its terrain. On failure count is zero;
  /// changes are only replaced on success, so callers can commit atomically.
  /// Optional issue identifies the missing signature when matching fails.
  inline bool plan_terrain_paint(const TerrainSet &set, const blit::TileRef *tiles,
                                const uint8_t *transforms, int width, int height,
                                int x, int y, uint8_t color,
                                std::array<TerrainPaintChange, 9> &changes,
                                size_t &count, const char *&error,
                                TerrainPaintIssue *issue = nullptr) {
    count = 0;
    error = nullptr;
    if(issue) *issue = {};
    if(!tiles || width <= 0 || height <= 0 || x < 0 || y < 0 || x >= width || y >= height ||
       static_cast<size_t>(height) > std::numeric_limits<size_t>::max() / static_cast<size_t>(width)) {
      error = "Terrain painting needs a valid map cell.";
      return false;
    }
    if(!terrain_kind_name(set.kind) || set.colors.size() > 255 || color > set.colors.size()) {
      error = "Select a color defined in this terrain set (or 0 to erase).";
      return false;
    }

    std::array<TerrainPaintChange, 9> proposed{};
    size_t proposed_count = 0;
    // Coordinates in half-cell units. Shared vertices/edges have the same
    // coordinate in every adjacent cell, including all four corner neighbors.
    constexpr int slot_x[8] = {1, 2, 2, 2, 1, 0, 0, 0};
    constexpr int slot_y[8] = {0, 0, 1, 2, 2, 2, 1, 0};
    for(int dy = -1; dy <= 1; ++dy) {
      if((dy < 0 && y == 0) || (dy > 0 && y == height - 1)) continue;
      for(int dx = -1; dx <= 1; ++dx) {
        if((dx < 0 && x == 0) || (dx > 0 && x == width - 1)) continue;
        uint8_t affected = 0;
        for(unsigned slot = 0; slot < 8; ++slot) {
          if(!terrain_slot_active(set.kind, slot)) continue;
          const int shared_x = 2 * dx + slot_x[slot], shared_y = 2 * dy + slot_y[slot];
          if(shared_x >= 0 && shared_x <= 2 && shared_y >= 0 && shared_y <= 2)
            affected |= static_cast<uint8_t>(1u << slot);
        }
        if(!affected) continue;

        const size_t cell = static_cast<size_t>(y + dy) * static_cast<size_t>(width) + x + dx;
        const blit::TileRef current = tiles[cell];
        const uint8_t transform = transforms ? transforms[cell] : 0;
        const TerrainTile *assignment = nullptr;
        if(current) for(const auto &tile : set.tiles) if(tile.cell == current) { assignment = &tile; break; }
        if(transform) {
          error = "Terrain painting cannot edit transformed cells. Clear their flips/rotation first.";
          return false;
        }
        if(current && !assignment) {
          error = "Assign the affected nonempty tiles to this terrain set before painting.";
          return false;
        }
        const std::array<uint8_t, 8> original = assignment ? assignment->colors : std::array<uint8_t, 8>{};
        auto signature = original;
        for(unsigned slot = 0; slot < 8; ++slot)
          if(affected & (1u << slot)) signature[slot] = color;
        // Retain the current art variant.
        if(signature == original) continue;

        blit::TileRef selected = 0;
        const std::array<uint8_t, 8> empty{};
        bool found = signature == empty;
        if(!found) {
          for(const auto &candidate : set.tiles) {
            if(candidate.colors == signature && (!found || candidate.cell < selected)) {
              selected = candidate.cell;
              found = true;
            }
          }
        }
        if(!found) {
          error = "No tile matches a required terrain transition. Assign tiles for the missing edge/corner combinations.";
          if(issue) *issue = {cell, signature};
          return false;
        }
        proposed[proposed_count++] = {cell, selected, 0};
      }
    }
    for(size_t index = 0; index < proposed_count; ++index) changes[index] = proposed[index];
    count = proposed_count;
    return true;
  }
}
