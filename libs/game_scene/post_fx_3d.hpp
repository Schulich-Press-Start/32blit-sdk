#pragma once

#include "three_d.hpp"
#include "three_d_components.hpp"
#include <vector>

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
  // One workspace per prepared view. Presentation does not wait on the renderer worker.
  class PostFx3DPass {
  public:
    void prepare(int width, int height);
    // With a renderer, its second core draws the lower half of the picture. Pass one only while nothing
    // else can use it. The result is the same either way.
    bool apply(blit::Surface &surface, const PostFx3D &fx, Renderer3D *lanes = nullptr) noexcept;

  private:
    struct Light { uint8_t r, g, b; };
    // One call's settings, worked out before any row is drawn.
    struct Job;
    // Averages the bright pixels of some rows of 4x4 blocks and blurs them sideways.
    void find_glow(const Job &job, int from, int to) noexcept;
    // Blurs the glow of some block rows downwards, then grades the pixels they cover. Needs the glow of
    // one more block row on both sides. `glow` holds one row of scaled glow.
    void grade(const Job &job, int from, int to, uint8_t *glow) noexcept;
    static void half(void *context, int lane) noexcept;
    int max_width_ = 0, max_height_ = 0;
    int vignette_width_ = 0, vignette_height_ = 0;
    std::vector<Light> bright_, blur_;
    std::vector<uint16_t> vignette_x_, vignette_y_;
    // One row of scaled glow for each half of the picture: red, green, then blue.
    std::vector<uint8_t> glow_;
  };
BLIT3D_VARIANT_END
}
