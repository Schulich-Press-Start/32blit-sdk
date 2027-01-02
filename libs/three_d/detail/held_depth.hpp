#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

// How a renderer keeps the world from covering what is held in front of the camera. Held models are drawn
// first, into the empty depth of a band. While the world is drawn, their pixels then hold a depth nothing
// can beat; whatever works out a place from the depth, such as fog and spot lights, gets their own back.
namespace sdk::held_detail {

// Nearer than anything a renderer stores (at most 32766), and never passed by its "greater than" test.
inline constexpr uint16_t covered = 0x7fff;
// Marks a held pixel in a captured depth buffer.
inline constexpr uint16_t held_bit = 0x8000;

// Rows of one band that held models were drawn in. Does nothing while it has no rows.
class HeldPixels {
public:
  HeldPixels() = default;
  // `depth` is the band's and holds only held models yet; `own` is as large and receives their depth.
  HeldPixels(uint16_t *depth, uint16_t *own, size_t first, size_t end) noexcept : depth_(depth), own_(own), first_(first), end_(end) {
    std::copy(depth + first, depth + end, own + first);
    swap<true>();
  }
  explicit operator bool() const noexcept { return first_ != end_; }
  // From here on nothing can be drawn over a held pixel.
  void cover() noexcept { if(*this && !covering_) swap<true>(); }
  // From here on held pixels have their own depth.
  void uncover() noexcept { if(*this && covering_) swap<false>(); }
  // Writes the band's held pixels into a copy of its depth.
  void capture(uint16_t *copy) const noexcept {
    for(size_t i = first_; i < end_; ++i) copy[i] = own_[i] ? uint16_t(own_[i] | held_bit) : copy[i];
  }
  // Leaves only held pixels in [first, end) of the band's depth.
  void isolate(size_t first, size_t end) const noexcept {
    const size_t from = std::clamp(first_, first, end), to = std::clamp(end_, from, end);
    std::fill(depth_ + first, depth_ + from, uint16_t(0));
    std::copy(own_ + from, own_ + to, depth_ + from);
    std::fill(depth_ + to, depth_ + end, uint16_t(0));
  }

private:
  template<bool Cover> void swap() noexcept {
    uint16_t *depth = depth_;
    const uint16_t *own = own_;
    for(size_t i = first_; i < end_; ++i) depth[i] = own[i] ? (Cover ? covered : own[i]) : depth[i];
    covering_ = Cover;
  }

  uint16_t *depth_ = nullptr, *own_ = nullptr;
  size_t first_ = 0, end_ = 0;
  bool covering_ = false;
};

}
