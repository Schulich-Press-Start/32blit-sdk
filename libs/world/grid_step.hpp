#pragma once

#include <cmath>

#include "../../32blit/types/point.hpp"
#include "../../32blit/types/size.hpp"
#include "../../32blit/types/rect.hpp"
#include "registry.hpp"

namespace sdk {
  enum class StepDirection : unsigned char {
    none, left, right, up, down
  };

  // Per-actor stepping state. Call grid_place() after open(), travel(), or any other
  // change that may leave the actor off-grid or the state pointing at a stale cell.
  struct GridStepState {
    blit::Point cell{};         // cell the actor occupies, or is leaving while moving
    blit::Point destination{};  // cell being entered while moving
    StepDirection facing = StepDirection::none;   // direction the walk clip should show
    StepDirection moving = StepDirection::none;   // StepDirection::none while idle
    int elapsed_ms = 0;
  };

  struct GridStepResult {
    bool started = false;   // a step began during this call
    bool finished = false;  // a step landed during this call
    bool blocked = false;   // a requested step was refused (edge or unwalkable cell)
  };

  namespace step_detail {
    inline blit::Point neighbour(blit::Point cell, StepDirection direction) {
      switch(direction) {
        case StepDirection::left:  return {cell.x - 1, cell.y};
        case StepDirection::right: return {cell.x + 1, cell.y};
        case StepDirection::up:    return {cell.x, cell.y - 1};
        case StepDirection::down:  return {cell.x, cell.y + 1};
        default:                   return cell;
      }
    }
  }

  /// Transform origin that centres the collider inside `cell`, accounting for its offset.
  inline blit::Vec2 grid_box_origin(blit::Point cell, blit::Size cell_size, const BoxCollider2D &shape) {
    const float slack_x = (float(cell_size.w) - shape.width) * 0.5f;
    const float slack_y = (float(cell_size.h) - shape.height) * 0.5f;
    return blit::Vec2(float(cell.x) * float(cell_size.w) + slack_x - shape.offset_x,
                      float(cell.y) * float(cell_size.h) + slack_y - shape.offset_y);
  }

  inline blit::Vec2 grid_box_origin(blit::Point cell, int tile_size, const BoxCollider2D &shape) {
    return grid_box_origin(cell, blit::Size(tile_size, tile_size), shape);
  }

  /// Cell containing the centre of the actor's box. Works for any positive box size.
  inline blit::Point grid_cell(const Transform2D &position, const BoxCollider2D &shape, blit::Size cell_size) {
    if(cell_size.w <= 0 || cell_size.h <= 0) return {};
    const double centre_x = double(position.x) + shape.offset_x + double(shape.width) * 0.5;
    const double centre_y = double(position.y) + shape.offset_y + double(shape.height) * 0.5;
    const double x = std::floor(centre_x / cell_size.w), y = std::floor(centre_y / cell_size.h);
    if(!(x >= INT32_MIN && x <= INT32_MAX && y >= INT32_MIN && y <= INT32_MAX)) return {};
    return {int32_t(x), int32_t(y)};
  }

  inline blit::Point grid_cell(const Transform2D &position, const BoxCollider2D &shape, int tile_size) {
    return grid_cell(position, shape, blit::Size(tile_size, tile_size));
  }

  /// Snap an actor onto the cell containing its box centre and centre it there.
  /// Facing is preserved so the sprite keeps its last direction; movement is cleared.
  inline void grid_place(GridStepState &state, Transform2D &position, const BoxCollider2D &shape,
                         blit::Size cell_size) {
    state.cell = grid_cell(position, shape, cell_size);
    state.destination = state.cell;
    state.moving = StepDirection::none;
    state.elapsed_ms = 0;
    if(cell_size.w <= 0 || cell_size.h <= 0 || !(shape.width > 0) || !(shape.height > 0)) return;
    const auto origin = grid_box_origin(state.cell, cell_size, shape);
    position.x = origin.x;
    position.y = origin.y;
  }

  inline void grid_place(GridStepState &state, Transform2D &position, const BoxCollider2D &shape, int tile_size) {
    grid_place(state, position, shape, blit::Size(tile_size, tile_size));
  }

  /**
   * Advance one tile-locked actor by `elapsed_ms`.
   *
   * While idle, a requested direction starts a step into the neighbouring cell when that
   * cell is in bounds and is_walkable() accepts it, and the step advances by `elapsed_ms`
   * in the same call, so a held direction never loses a frame. `facing` updates as soon as
   * a direction is requested, including when the step is refused, which lets games turn the
   * sprite on the spot. While a step is running, `requested` is ignored until the step
   * lands, so a reversal cannot cut a step short and a held direction resumes on the next
   * call. At most one step starts and one step lands per call.
   *
   * A completed step leaves the transform exactly centred in its cell; while stepping, the
   * transform is interpolated. The stepper therefore owns the actor's position: move the
   * actor some other way with grid_place().
   *
   * is_walkable() receives in-bounds cells only. Invalid grid, box, or timing input leaves
   * the state and transform untouched and reports nothing.
   */
  template<class IsWalkable>
  GridStepResult grid_step(GridStepState &state, Transform2D &position, const BoxCollider2D &shape,
                           StepDirection requested, blit::Size cell_size, int step_ms, blit::Rect bounds,
                           IsWalkable is_walkable, int elapsed_ms) {
    GridStepResult result;
    if(cell_size.w <= 0 || cell_size.h <= 0 || step_ms <= 0 || bounds.w <= 0 || bounds.h <= 0 || elapsed_ms < 0 ||
       !(shape.width > 0 && shape.height > 0) || !std::isfinite(shape.width) || !std::isfinite(shape.height) ||
       !std::isfinite(shape.offset_x) || !std::isfinite(shape.offset_y)) return result;

    if(state.moving == StepDirection::none && requested != StepDirection::none) {
      state.facing = requested;
      const auto target = step_detail::neighbour(state.cell, requested);
      if(target.x >= bounds.x && target.y >= bounds.y && int64_t(target.x) < int64_t(bounds.x) + bounds.w &&
         int64_t(target.y) < int64_t(bounds.y) + bounds.h && is_walkable(target)) {
        state.destination = target;
        state.moving = requested;
        state.elapsed_ms = 0;
        result.started = true;
      } else result.blocked = true;
    }

    if(state.moving == StepDirection::none) return result;

    if(elapsed_ms >= step_ms - state.elapsed_ms) {
      state.cell = state.destination;
      state.moving = StepDirection::none;
      state.elapsed_ms = 0;
      const auto origin = grid_box_origin(state.cell, cell_size, shape);
      position.x = origin.x;
      position.y = origin.y;
      result.finished = true;
      return result;
    }
    state.elapsed_ms += elapsed_ms;

    const auto from = grid_box_origin(state.cell, cell_size, shape);
    const auto to = grid_box_origin(state.destination, cell_size, shape);
    const float progress = float(state.elapsed_ms) / float(step_ms);
    position.x = from.x + (to.x - from.x) * progress;
    position.y = from.y + (to.y - from.y) * progress;
    return result;
  }

  template<class IsWalkable>
  GridStepResult grid_step(GridStepState &state, Transform2D &position, const BoxCollider2D &shape,
                           StepDirection requested, blit::Size cell_size, int step_ms, int columns, int rows,
                           IsWalkable is_walkable, int elapsed_ms) {
    return grid_step(state, position, shape, requested, cell_size, step_ms, blit::Rect(0, 0, columns, rows), is_walkable, elapsed_ms);
  }

  template<class IsWalkable>
  GridStepResult grid_step(GridStepState &state, Transform2D &position, const BoxCollider2D &shape,
                           StepDirection requested, int tile_size, int step_ms, int columns, int rows,
                           IsWalkable is_walkable, int elapsed_ms) {
    return grid_step(state, position, shape, requested, blit::Size(tile_size, tile_size), step_ms, columns, rows, is_walkable, elapsed_ms);
  }
}
