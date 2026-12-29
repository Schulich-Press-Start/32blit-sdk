#pragma once

#include <cstdint>

#include "surface.hpp"
#include "../types/map.hpp"

namespace blit {

  /// @brief Draw a map layer as a perspective floor (the "mode 7" effect), one scanline at a time.
  /// @param dest Surface to draw on.
  /// @param tiles Tile sheet for the layer.
  /// @param layer Map layer to draw.
  /// @param fov Horizontal field of view in radians.
  /// @param angle Camera rotation in radians.
  /// @param pos Camera position in world pixels.
  /// @param near Distance to the nearest visible point.
  /// @param far Distance to the furthest visible point.
  /// @param viewport Screen rectangle to fill.
  void mode7(Surface *dest, Surface *tiles, MapLayer *layer, float fov, float angle, Vec2 pos, float near, float far, Rect viewport);
  /// @brief Project a world position onto the screen for a mode7 view, for placing sprites on the floor.
  /// Takes the same camera parameters as mode7().
  /// @param w World position in pixels.
  /// @param fov Horizontal field of view in radians.
  /// @param angle Camera rotation in radians.
  /// @param pos Camera position in world pixels.
  /// @param near Distance to the nearest visible point.
  /// @param far Distance to the furthest visible point.
  /// @param viewport Screen rectangle of the view.
  /// @return Screen position.
  Vec2 world_to_screen(Vec2 w, float fov, float angle, Vec2 pos, float near, float far, Rect viewport);
  /// @brief The drawing scale at a world position for a mode7 view: how many screen pixels one world
  /// pixel covers there. Multiply a sprite's size by it to draw the sprite on the floor at that point.
  /// Takes the same camera parameters as mode7().
  /// @param w World position in pixels.
  /// @param fov Horizontal field of view in radians.
  /// @param angle Camera rotation in radians.
  /// @param pos Camera position in world pixels.
  /// @param near Distance to the nearest visible point (not used by the scale).
  /// @param far Distance to the furthest visible point (not used by the scale).
  /// @param viewport Screen rectangle of the view.
  /// @return Screen pixels per world pixel, or 0 when `w` is not in front of the camera.
  float world_to_scale(Vec2 w, float fov, float angle, Vec2 pos, float near, float far, Rect viewport);

}