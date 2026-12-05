#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"

namespace editor {
  struct Grid3D {
    bool enabled=true;
    float spacing=1, plane_y=0;
    unsigned half_lines=10;
  };

  // Actual cell size in metres, raised in 1/2/5 steps when the camera is distant.
  // Returns zero for an invalid frame/configuration; never changes the settings.
  float grid3d_spacing(const view3d::Frame &, const Grid3D &) noexcept;

  // Native authoring overlay, not depth-tested geometry. Draw after the real image.
  // Clips to the image and camera planes; caps half_lines at 128 (514 segments).
  // The single legend reports actual spacing, plane height and the depth limitation.
  void draw_grid3d(ImDrawList *, const view3d::Frame &, const Grid3D &);
}
#endif
