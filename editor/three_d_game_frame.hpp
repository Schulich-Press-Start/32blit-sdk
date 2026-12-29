#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"

namespace editor {
  /// @brief The centred game-aspect rectangle inside the view image, inset by one pixel.
  /// @param frame View whose image bounds are used.
  /// @param game_width Game screen width in pixels.
  /// @param game_height Game screen height in pixels.
  /// @param start Receives the rectangle's top-left screen corner.
  /// @param end Receives the rectangle's bottom-right screen corner.
  /// @return False, leaving the outputs unchanged, for unusable image bounds or game dimensions.
  bool game_frame_rect3d(const view3d::Frame &frame, int game_width, int game_height, ImVec2 &start, ImVec2 &end);

  /// @brief Draws the centred game-aspect composition guide over the whole authoring image.
  ///
  /// The guide uses the authoring camera, not the separately saved game camera's frustum. Draw it after the image and
  /// grid; it adds no fill, changes no scene state and allocates nothing. Unusable bounds or dimensions draw nothing.
  /// @param draw Target draw list.
  /// @param frame View whose image bounds are used.
  /// @param enabled Whether the guide is switched on.
  /// @param game_width Game screen width in pixels.
  /// @param game_height Game screen height in pixels.
  void draw_game_frame3d(ImDrawList *draw, const view3d::Frame &frame, bool enabled,
                         int game_width, int game_height);
}
#endif
