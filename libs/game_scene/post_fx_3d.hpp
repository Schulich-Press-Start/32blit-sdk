#pragma once

#include "three_d_components.hpp"
#include <vector>

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
  // One workspace per prepared view. Presentation does not wait on the renderer worker.
  class PostFx3DPass {
  public:
    void prepare(int width, int height);
    bool apply(blit::Surface &surface, const PostFx3D &fx) noexcept;

  private:
    struct Light { uint8_t r, g, b; };
    int max_width_ = 0, max_height_ = 0;
    int vignette_width_ = 0, vignette_height_ = 0;
    std::vector<Light> bright_, blur_;
    std::vector<uint16_t> vignette_x_, vignette_y_;
    // One row of scaled glow: red, green, then blue.
    std::vector<uint8_t> glow_;
  };
BLIT3D_VARIANT_END
}
