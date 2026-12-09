#pragma once

#include <set>
#include "../../32blit/types/tile_geometry.hpp"

namespace sdk {
  // Sparse reference membership; large image collections never allocate holes.
  class TileAssignments {
  public:
    bool test(blit::TileRef ref) const { return refs_.find(ref) != refs_.end(); }
    bool operator[](blit::TileRef ref) const { return test(ref); }
    TileAssignments &set(blit::TileRef ref, bool value = true) {
      if(value) refs_.insert(ref); else refs_.erase(ref);
      return *this;
    }
    TileAssignments &reset(blit::TileRef ref) { refs_.erase(ref); return *this; }
    TileAssignments &reset() { refs_.clear(); return *this; }
    bool any() const { return !refs_.empty(); }
    bool none() const { return refs_.empty(); }
    size_t count() const { return refs_.size(); }
    auto begin() const { return refs_.begin(); }
    auto end() const { return refs_.end(); }
    bool operator==(const TileAssignments &other) const { return refs_ == other.refs_; }
    bool operator!=(const TileAssignments &other) const { return !(*this == other); }
  private:
    std::set<blit::TileRef> refs_;
  };
}
