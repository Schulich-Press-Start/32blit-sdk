#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"

namespace editor {
  /// @brief Settings for the 3D view's ground grid.
  struct Grid3D {
    /// Whether the grid is drawn.
    bool enabled=true;
    /// Requested cell size, and height of the grid plane, in metres.
    float spacing=1, plane_y=0;
    /// Lines drawn on each side of the centre line; capped at 128 when drawn.
    unsigned half_lines=10;
  };

  /// @brief The cell size actually drawn: the requested spacing, raised in 1/2/5 steps when the camera is distant.
  /// @param frame Current view.
  /// @param grid Grid settings; never changed.
  /// @return Cell size in metres, or zero for an invalid frame or settings.
  float grid3d_spacing(const view3d::Frame &frame, const Grid3D &grid) noexcept;

  /// @brief Draws the grid as an overlay, not depth-tested geometry, so draw it after the real image.
  ///
  /// Clips to the image and the camera planes, and caps half_lines at 128 (514 segments). One legend reports the
  /// actual spacing, the plane height and that the grid is not depth-tested.
  /// @param draw Target draw list.
  /// @param frame Current view.
  /// @param grid Grid settings.
  void draw_grid3d(ImDrawList *draw, const view3d::Frame &frame, const Grid3D &grid);
}
#endif
