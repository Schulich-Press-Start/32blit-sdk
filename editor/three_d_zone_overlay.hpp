#pragma once

#ifndef __EMSCRIPTEN__
#include "three_d_view_math.hpp"

#include <cstddef>

namespace sdk { struct ZoneDebug3D; }

namespace editor {
  /// @brief Draws world-space lines over the image, cut off at the edges of the view.
  ///
  /// Like the other overlays it is not depth-tested. An unusable camera draws nothing.
  /// @param draw Target draw list.
  /// @param frame Camera and screen rectangle the image was drawn with.
  /// @param points Two points for each line.
  /// @param count Number of points.
  /// @param ink Line colour.
  /// @param thickness Line width in pixels.
  void draw_lines3d(ImDrawList *draw, const view3d::Frame &frame, const view3d::Vec *points, size_t count, ImU32 ink,
                    float thickness);
  /// @brief Draws the cone of a spot light as a wireframe over the image: its outer edge up to the light's range, and
  /// a fainter ring around the part that gets the full light.
  ///
  /// Like the rooms overlay it is not depth-tested and changes nothing in the scene. A light with unusable values, or
  /// one that is out of view, draws nothing.
  /// @param draw Target draw list.
  /// @param frame Camera and screen rectangle the image was drawn with.
  /// @param light The light in world space.
  void draw_spot_cone3d(ImDrawList *draw, const view3d::Frame &frame, const sdk::SpotLight3DValue &light);
  /// @brief Draws the scene's Zone3D rooms and Portal3D openings as wireframe boxes over the image.
  ///
  /// The entries come from PreviewScene3D::zone_debug, so a box is exactly the box the visibility pass tested and
  /// `active` is the pass's own answer: an author can see which room the current view declines and which door seals
  /// it. Colour separates submitted from declined rooms and open from sealed openings; the selected entity's box is
  /// drawn brighter. Like the grid, this is an overlay: it is not depth-tested and changes no scene state, so it
  /// never occludes the render it is checking (a doorway's face gets one light fill, because a box one unit deep is
  /// otherwise hard to see edge on). Unusable bounds draw nothing.
  /// @param draw Target draw list.
  /// @param frame Camera and screen rectangle the image was drawn with.
  /// @param entries Boxes from zone_debug().
  /// @param count Entries to draw.
  /// @param selected Document index of the selected entity, or scene_end; its box is emphasised.
  void draw_zone_overlay3d(ImDrawList *draw, const view3d::Frame &frame, const sdk::ZoneDebug3D *entries,
                           size_t count, uint32_t selected);
}
#endif
