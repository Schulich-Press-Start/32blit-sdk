#pragma once

#include <cstddef>
#include <cstdint>

#include "render_variant.hpp"

namespace sdk {
  /// @brief How a build with an output scale of 2 enlarges the 3D picture to the screen.
  enum class UpscaleFilter3D : uint8_t {
    /// Every pixel becomes an exact 2x2 block.
    Nearest,
    /// As Nearest, but the stair steps along strong edges are softened. Flat areas, gradients,
    /// single pixels and thin lines stay exact.
    Edges
  };

  /// @brief The filter's lower-case name, for logs and option menus.
  /// @param filter A filter.
  /// @return "nearest" or "edges".
  inline const char *upscale_filter_name(UpscaleFilter3D filter) noexcept {
    return filter == UpscaleFilter3D::Edges ? "edges" : "nearest";
  }

  BLIT3D_VARIANT_BEGIN
  /// @brief Enlarge an RGB565 picture to twice its width and height. Scene3D and Reprojection3D call it
  /// for you; use it after Renderer3D::render() in a game without a scene. Edges uses NEON where the
  /// build has it, with the same result. Never allocates, and never reads outside the source.
  /// @param source First source pixel.
  /// @param source_stride Pixels from one source row to the next, at least `width`.
  /// @param width Source width in pixels.
  /// @param height Source height in pixels.
  /// @param target First target pixel; the target must not overlap the source.
  /// @param target_stride Pixels from one target row to the next, at least 2 * `width`.
  /// @param filter How to enlarge.
  void upscale3d(const uint16_t *source, size_t source_stride, int width, int height, uint16_t *target,
                 size_t target_stride, UpscaleFilter3D filter) noexcept;
  BLIT3D_VARIANT_END
}
