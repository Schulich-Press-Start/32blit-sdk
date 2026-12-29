/*! \file interpolation.cpp
*/
#include "interpolation.hpp"

namespace blit {
  /* Documented in interpolation.hpp.
   * Map a value in one range to the matching point in another range.
   *
   * @param value Input, clamped to [start, end].
   * @param start Input that maps to min.
   * @param end Input that maps to max; must differ from start.
   * @param min Output at start.
   * @param max Output at end.
   * @return The output proportional to where value lies between start and end.
   */
  float lerp(float value, float start, float end, float min, float max) {
    value = value < start ? start : (value > end ? end : value);
    return (((value - start) / (end - start)) * (max - min)) + min;
  }

  /* Documented in interpolation.hpp.
   * Find where a value lies between two others.
   *
   * @param value Input, not clamped.
   * @param start Input that gives 0.
   * @param end Input that gives 1; must differ from start.
   * @return 0 at start, 1 at end, proportionally between and beyond.
   */
  float lerp(float value, float start, float end) {
    return (value - start) / (end - start);
  }

  /* Documented in interpolation.hpp.
   * Map a value in one range to the matching point between two vectors.
   *
   * @param value Input, clamped to [start, end].
   * @param start Input that maps to min.
   * @param end Input that maps to max; must differ from start.
   * @param min Output at start.
   * @param max Output at end.
   * @return The vector proportional to where value lies between start and end.
   */
  Vec2 lerp(float value, float start, float end, Vec2 min, Vec2 max) {
    value = value < start ? start : (value > end ? end : value);
    return ((max - min) * ((value - start) / (end - start))) + min;
  }

  /* Documented in interpolation.hpp.
   * Interpolate between two vectors.
   *
   * @param value 0 gives start, 1 gives end; not clamped.
   * @param start Output at 0.
   * @param end Output at 1.
   * @return The vector at fraction value of the way from start to end.
   */
  Vec2 lerp(float value, Vec2 start, Vec2 end) {
    return ((end - start) * value) + start;
  }
}
