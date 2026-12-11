#pragma once

#include <set>
#include "../../32blit/types/tile_geometry.hpp"

namespace sdk {
  /// @brief A sparse set of tile references, such as the tiles that have one tileset property.
  /// Large image collections never allocate holes.
  class TileAssignments {
  public:
    /// @brief Test whether a tile is in the set.
    /// @param ref One-based tile reference.
    /// @return true when the tile is in the set.
    bool test(blit::TileRef ref) const { return refs_.find(ref) != refs_.end(); }
    /// @brief Same as test().
    /// @param ref One-based tile reference.
    /// @return true when the tile is in the set.
    bool operator[](blit::TileRef ref) const { return test(ref); }
    /// @brief Add or remove a tile.
    /// @param ref One-based tile reference.
    /// @param value true to add, false to remove.
    /// @return This set.
    TileAssignments &set(blit::TileRef ref, bool value = true) {
      if(value) refs_.insert(ref); else refs_.erase(ref);
      return *this;
    }
    /// @brief Remove a tile.
    /// @param ref One-based tile reference.
    /// @return This set.
    TileAssignments &reset(blit::TileRef ref) { refs_.erase(ref); return *this; }
    /// @brief Remove every tile.
    /// @return This set.
    TileAssignments &reset() { refs_.clear(); return *this; }
    /// @brief Test whether the set has any tile.
    /// @return true when not empty.
    bool any() const { return !refs_.empty(); }
    /// @brief Test whether the set is empty.
    /// @return true when empty.
    bool none() const { return refs_.empty(); }
    /// @brief Count the tiles in the set.
    /// @return The number of tiles.
    size_t count() const { return refs_.size(); }
    /// @brief Iterate the tiles in ascending order.
    /// @return An iterator to the first tile.
    auto begin() const { return refs_.begin(); }
    /// @brief End of the iteration.
    /// @return The end iterator.
    auto end() const { return refs_.end(); }
    /// @brief Compare two sets.
    /// @param other The other set.
    /// @return true when both hold the same tiles.
    bool operator==(const TileAssignments &other) const { return refs_ == other.refs_; }
    /// @brief Compare two sets.
    /// @param other The other set.
    /// @return true when the sets differ.
    bool operator!=(const TileAssignments &other) const { return !(*this == other); }
  private:
    std::set<blit::TileRef> refs_;
  };
}
