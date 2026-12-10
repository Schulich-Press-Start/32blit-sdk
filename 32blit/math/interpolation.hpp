#pragma once

#include "../types/vec2.hpp"
namespace blit {
  /// @brief Map a value in [start, end] to the matching point in [min, max].
  /// @param value Input, clamped to [start, end].
  /// @param start Input that maps to min.
  /// @param end Input that maps to max; must differ from start.
  /// @param min Output at start.
  /// @param max Output at end.
  /// @return min + (value - start) / (end - start) * (max - min).
  float lerp(float value, float start, float end, float min, float max);
  /// @brief Find where a value lies between start and end.
  /// @param value Input, not clamped.
  /// @param start Input that gives 0.
  /// @param end Input that gives 1; must differ from start.
  /// @return (value - start) / (end - start).
  float lerp(float value, float start, float end);
  /// @brief Map a value in [start, end] to the matching point between two vectors.
  /// @param value Input, clamped to [start, end].
  /// @param start Input that maps to min.
  /// @param end Input that maps to max; must differ from start.
  /// @param min Output at start.
  /// @param max Output at end.
  /// @return min + (max - min) * (value - start) / (end - start).
  Vec2 lerp(float value, float start, float end, Vec2 min, Vec2 max);
  /// @brief Interpolate between two vectors.
  /// @param value 0 gives start, 1 gives end; not clamped.
  /// @param start Output at 0.
  /// @param end Output at 1.
  /// @return start + (end - start) * value.
  Vec2 lerp(float value, Vec2 start, Vec2 end);
}
