#pragma once

#include <cmath>

#include "../../32blit/engine/input.hpp"
#include "../../32blit/types/point.hpp"
#include "../../32blit/types/size.hpp"
#include "../../32blit/types/rect.hpp"
#include "registry.hpp"

namespace sdk {
  /// @brief Per-actor stepping state.
  /// Call grid_place() after open(), travel(), or any other change that may leave the
  /// actor off-grid or the state pointing at a stale cell.
  struct GridStepState {
    /// @brief The cell the actor occupies, or is leaving while it moves.
    blit::Point cell{};
    /// @brief The cell being entered while the actor moves.
    blit::Point destination{};
    /// @brief The direction the actor's sprite should face.
    blit::Direction facing = blit::Direction::none;
    /// @brief The direction of the running step, or blit::Direction::none while idle.
    blit::Direction moving = blit::Direction::none;
    /// @brief Milliseconds spent in the running step.
    int elapsed_ms = 0;
  };

  /// @brief What one grid_step() call did.
  struct GridStepResult {
    /// @brief A step began during this call.
    bool started = false;
    /// @brief A step landed during this call.
    bool finished = false;
    /// @brief A requested step was refused by the map edge or an unwalkable cell.
    bool blocked = false;
  };

  /// @brief Find the cell next to another one.
  /// @param cell The starting cell.
  /// @param direction Which way to look.
  /// @return The cell one step from `cell` in `direction`, or `cell` itself for none.
  inline blit::Point grid_neighbour(blit::Point cell, blit::Direction direction) {
    switch(direction) {
      case blit::Direction::left:  return {cell.x - 1, cell.y};
      case blit::Direction::right: return {cell.x + 1, cell.y};
      case blit::Direction::up:    return {cell.x, cell.y - 1};
      case blit::Direction::down:  return {cell.x, cell.y + 1};
      default:                     return cell;
    }
  }

  /// @brief Find the middle of a grid cell in world pixels.
  /// @param cell The cell.
  /// @param cell_size Size of one cell in pixels.
  /// @return The pixel at the cell's centre, rounded towards the cell's top-left.
  inline blit::Point grid_cell_center(blit::Point cell, blit::Size cell_size) {
    return {cell.x * cell_size.w + cell_size.w / 2, cell.y * cell_size.h + cell_size.h / 2};
  }

  /// @brief Find the middle of a square grid cell in world pixels.
  /// @param cell The cell.
  /// @param cell_size Width and height of one cell in pixels.
  /// @return The pixel at the cell's centre, rounded towards the cell's top-left.
  inline blit::Point grid_cell_center(blit::Point cell, int cell_size) {
    return grid_cell_center(cell, blit::Size(cell_size, cell_size));
  }

  /// @brief Transform origin that centres the collider inside `cell`, accounting for its offset.
  /// @param cell The cell.
  /// @param cell_size Size of one cell in pixels.
  /// @param shape The actor's collider.
  /// @return The Transform2D position that centres the box in the cell.
  inline blit::Vec2 grid_box_origin(blit::Point cell, blit::Size cell_size, const BoxCollider2D &shape) {
    const float slack_x = (float(cell_size.w) - shape.width) * 0.5f;
    const float slack_y = (float(cell_size.h) - shape.height) * 0.5f;
    return blit::Vec2(float(cell.x) * float(cell_size.w) + slack_x - shape.offset_x,
                      float(cell.y) * float(cell_size.h) + slack_y - shape.offset_y);
  }

  /// @brief Square-cell form of grid_box_origin.
  /// @param cell The cell.
  /// @param tile_size Width and height of one cell in pixels.
  /// @param shape The actor's collider.
  /// @return The Transform2D position that centres the box in the cell.
  inline blit::Vec2 grid_box_origin(blit::Point cell, int tile_size, const BoxCollider2D &shape) {
    return grid_box_origin(cell, blit::Size(tile_size, tile_size), shape);
  }

  /// @brief Cell containing the centre of the actor's box. Works for any positive box size.
  /// @param position The actor's transform.
  /// @param shape The actor's collider.
  /// @param cell_size Size of one cell in pixels.
  /// @return The cell, or (0, 0) for an empty cell size or an out-of-range position.
  inline blit::Point grid_cell(const Transform2D &position, const BoxCollider2D &shape, blit::Size cell_size) {
    if(cell_size.w <= 0 || cell_size.h <= 0) return {};
    const double centre_x = double(position.x) + shape.offset_x + double(shape.width) * 0.5;
    const double centre_y = double(position.y) + shape.offset_y + double(shape.height) * 0.5;
    const double x = std::floor(centre_x / cell_size.w), y = std::floor(centre_y / cell_size.h);
    if(!(x >= INT32_MIN && x <= INT32_MAX && y >= INT32_MIN && y <= INT32_MAX)) return {};
    return {int32_t(x), int32_t(y)};
  }

  /// @brief Square-cell form of grid_cell.
  /// @param position The actor's transform.
  /// @param shape The actor's collider.
  /// @param tile_size Width and height of one cell in pixels.
  /// @return The cell containing the box centre.
  inline blit::Point grid_cell(const Transform2D &position, const BoxCollider2D &shape, int tile_size) {
    return grid_cell(position, shape, blit::Size(tile_size, tile_size));
  }

  /// @brief Snap an actor onto the cell containing its box centre and centre it there.
  /// Facing is preserved so the sprite keeps its last direction; movement is cleared.
  /// @param state The actor's stepping state.
  /// @param position The actor's transform; moved to the cell centre.
  /// @param shape The actor's collider.
  /// @param cell_size Size of one cell in pixels.
  inline void grid_place(GridStepState &state, Transform2D &position, const BoxCollider2D &shape,
                         blit::Size cell_size) {
    state.cell = grid_cell(position, shape, cell_size);
    state.destination = state.cell;
    state.moving = blit::Direction::none;
    state.elapsed_ms = 0;
    if(cell_size.w <= 0 || cell_size.h <= 0 || !(shape.width > 0) || !(shape.height > 0)) return;
    const auto origin = grid_box_origin(state.cell, cell_size, shape);
    position.x = origin.x;
    position.y = origin.y;
  }

  /// @brief Square-cell form of grid_place.
  /// @param state The actor's stepping state.
  /// @param position The actor's transform.
  /// @param shape The actor's collider.
  /// @param tile_size Width and height of one cell in pixels.
  inline void grid_place(GridStepState &state, Transform2D &position, const BoxCollider2D &shape, int tile_size) {
    grid_place(state, position, shape, blit::Size(tile_size, tile_size));
  }

  /// @brief Advance one tile-locked actor by `elapsed_ms`.
  ///
  /// While idle, a requested direction starts a step into the neighbouring cell when that
  /// cell is in bounds and is_walkable() accepts it, and the step advances by `elapsed_ms`
  /// in the same call, so a held direction never loses a frame. `facing` updates as soon as
  /// a direction is requested, including when the step is refused, which lets games turn the
  /// sprite on the spot. While a step is running, `requested` is ignored until the step
  /// lands, so a reversal cannot cut a step short and a held direction resumes on the next
  /// call. At most one step starts and one step lands per call.
  ///
  /// A completed step leaves the transform exactly centred in its cell; while stepping, the
  /// transform is interpolated. The stepper therefore owns the actor's position: move the
  /// actor some other way with grid_place().
  ///
  /// is_walkable() receives in-bounds cells only. Invalid grid, box, or timing input leaves
  /// the state and transform untouched and reports nothing.
  /// @param state The actor's stepping state.
  /// @param position The actor's transform.
  /// @param shape The actor's collider.
  /// @param requested Direction to step in, or blit::Direction::none.
  /// @param cell_size Size of one cell in pixels.
  /// @param step_ms Milliseconds one step takes; positive.
  /// @param bounds Cells the actor may enter.
  /// @param is_walkable Called as is_walkable(blit::Point) for the target cell.
  /// @param elapsed_ms Time since the last call, in milliseconds.
  /// @return Whether a step started, landed or was refused.
  template<class IsWalkable>
  GridStepResult grid_step(GridStepState &state, Transform2D &position, const BoxCollider2D &shape,
                           blit::Direction requested, blit::Size cell_size, int step_ms, blit::Rect bounds,
                           IsWalkable is_walkable, int elapsed_ms) {
    GridStepResult result;
    if(cell_size.w <= 0 || cell_size.h <= 0 || step_ms <= 0 || bounds.w <= 0 || bounds.h <= 0 || elapsed_ms < 0 ||
       !(shape.width > 0 && shape.height > 0) || !std::isfinite(shape.width) || !std::isfinite(shape.height) ||
       !std::isfinite(shape.offset_x) || !std::isfinite(shape.offset_y)) return result;

    if(state.moving == blit::Direction::none && requested != blit::Direction::none) {
      state.facing = requested;
      const auto target = grid_neighbour(state.cell, requested);
      if(target.x >= bounds.x && target.y >= bounds.y && int64_t(target.x) < int64_t(bounds.x) + bounds.w &&
         int64_t(target.y) < int64_t(bounds.y) + bounds.h && is_walkable(target)) {
        state.destination = target;
        state.moving = requested;
        state.elapsed_ms = 0;
        result.started = true;
      } else result.blocked = true;
    }

    if(state.moving == blit::Direction::none) return result;

    if(elapsed_ms >= step_ms - state.elapsed_ms) {
      state.cell = state.destination;
      state.moving = blit::Direction::none;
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

  /// @brief grid_step over cells (0, 0) to (columns - 1, rows - 1).
  /// @param state The actor's stepping state.
  /// @param position The actor's transform.
  /// @param shape The actor's collider.
  /// @param requested Direction to step in, or blit::Direction::none.
  /// @param cell_size Size of one cell in pixels.
  /// @param step_ms Milliseconds one step takes; positive.
  /// @param columns Grid width in cells.
  /// @param rows Grid height in cells.
  /// @param is_walkable Called as is_walkable(blit::Point) for the target cell.
  /// @param elapsed_ms Time since the last call, in milliseconds.
  /// @return As the bounds form.
  template<class IsWalkable>
  GridStepResult grid_step(GridStepState &state, Transform2D &position, const BoxCollider2D &shape,
                           blit::Direction requested, blit::Size cell_size, int step_ms, int columns, int rows,
                           IsWalkable is_walkable, int elapsed_ms) {
    return grid_step(state, position, shape, requested, cell_size, step_ms, blit::Rect(0, 0, columns, rows), is_walkable, elapsed_ms);
  }

  /// @brief grid_step with square cells over (0, 0) to (columns - 1, rows - 1).
  /// @param state The actor's stepping state.
  /// @param position The actor's transform.
  /// @param shape The actor's collider.
  /// @param requested Direction to step in, or blit::Direction::none.
  /// @param tile_size Width and height of one cell in pixels.
  /// @param step_ms Milliseconds one step takes; positive.
  /// @param columns Grid width in cells.
  /// @param rows Grid height in cells.
  /// @param is_walkable Called as is_walkable(blit::Point) for the target cell.
  /// @param elapsed_ms Time since the last call, in milliseconds.
  /// @return As the bounds form.
  template<class IsWalkable>
  GridStepResult grid_step(GridStepState &state, Transform2D &position, const BoxCollider2D &shape,
                           blit::Direction requested, int tile_size, int step_ms, int columns, int rows,
                           IsWalkable is_walkable, int elapsed_ms) {
    return grid_step(state, position, shape, requested, blit::Size(tile_size, tile_size), step_ms, columns, rows, is_walkable, elapsed_ms);
  }

  /// @brief Show a walking actor's direction through its sprite clip.
  ///
  /// The clip becomes "left", "right", "up" or "down" while a step runs, and the same name
  /// with "_idle" added while the actor stands still. An actor that has never faced a
  /// direction keeps its clip. Author those clips in the sprite.
  /// @param sprite The actor's sprite.
  /// @param state The actor's stepping state.
  inline void set_walk_clip(Sprite &sprite, const GridStepState &state) {
    static constexpr const char *walking[]{"", "left", "right", "up", "down"};
    static constexpr const char *standing[]{"", "left_idle", "right_idle", "up_idle", "down_idle"};
    if(state.facing == blit::Direction::none) return;
    const auto index = size_t(state.facing);
    set_text(sprite.clip, state.moving == blit::Direction::none ? standing[index] : walking[index]);
  }
}
