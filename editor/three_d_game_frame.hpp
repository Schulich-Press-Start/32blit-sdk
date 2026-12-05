#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"

namespace editor {
  // The centered game-aspect rectangle inside the image, inset by one pixel.
  // Returns false without changing the outputs for unusable bounds or dimensions.
  bool game_frame_rect3d(const view3d::Frame &, int game_width, int game_height, ImVec2 &start, ImVec2 &end);

  // Centered game-aspect composition guide over the full authoring image.
  // Uses the authoring camera, not the independently saved game camera's frustum.
  // Draw after the real image/grid; no fill, scene mutations or temporary allocation.
  // Invalid/unusable image bounds or game dimensions produce no overlay.
  void draw_game_frame3d(ImDrawList *, const view3d::Frame &, bool enabled,
                         int game_width, int game_height);
}
#endif
