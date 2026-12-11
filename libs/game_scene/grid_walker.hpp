#pragma once

#include "game_scene.hpp"

#include <cmath>
#include <string_view>

namespace sdk {
  /// @brief Moves one named actor a whole cell at a time over a GameScene map, like an overworld.
  ///
  /// Each update the actor takes at most one step, blocked by tiles with a property such as
  /// "solid". Stepping off the map edge walks into a connected map when the scene has one.
  /// Walk cells may be larger than the map's cells: a 16 px cell over 8 px tiles is blocked
  /// when any of its four tiles is. On non-square map cells each axis steps by its own size.
  /// Keep one GridWalker per actor beside the GameScene.
  class GridWalker {
  public:
    /// @brief The actor's cell, facing and running step; read it to choose the sprite.
    GridStepState state;
    /// @brief Walk cell width in pixels, a whole multiple of the map cell width; 0 uses one map
    /// cell. The height follows the map cells' shape, see GameScene::walk_cell_size().
    int cell_size = 0;
    /// @brief Milliseconds one step takes.
    int step_ms = 200;
    /// @brief Walk off the map edge into connected maps.
    bool cross_maps = true;
    /// @brief After place(), ignore a held direction until it is released, so an actor that
    /// arrives beside a door does not walk straight back through it.
    bool hold_until_released = false;

    /// @brief Snap the actor onto the cell under its collider. Call from on_loaded.
    /// @param game The scene the actor lives in.
    /// @param actor Name of the actor, such as "player".
    /// @return false when the actor has no Transform2D or BoxCollider2D, or the scene has no map.
    bool place(GameScene &game, std::string_view actor) {
      auto *position = game.position(actor);
      const auto *shape = game.collider(actor);
      const auto size = game.walk_cell_size(cell_size);
      if(!position || !shape || size.w <= 0) return false;
      grid_place(state, *position, *shape, size);
      holding_ = hold_until_released;
      return true;
    }

    /// @brief Advance the actor by one update.
    ///
    /// A step that lands outside the map moves the actor into the connected scene, which
    /// reloads the world and calls on_loaded. If that map refuses the actor, it returns to
    /// the cell it left. While such a step runs, each update reports the time left to
    /// GameScene::seam_ahead(), so a Reprojection3D attached through GameScene3D prepares for the load.
    /// @param game The scene the actor lives in.
    /// @param actor Name of the actor, such as "player".
    /// @param requested The direction to walk, for example blit::held_direction().
    /// @param blocked_property Tile property that blocks a cell.
    /// @return What the step did this update.
    GridStepResult update(GameScene &game, std::string_view actor, blit::Direction requested,
                          std::string_view blocked_property = "solid") {
      auto *position = game.position(actor);
      const auto *shape = game.collider(actor);
      const auto size = game.walk_cell_size(cell_size);
      if(!position || !shape || size.w <= 0) return {};
      if(holding_ && requested == blit::Direction::none) holding_ = false;
      if(holding_) requested = blit::Direction::none;

      const blit::Rect cells = game.walk_cells(cell_size);
      const auto previous = state.cell;
      // grid_step refuses cells outside the map, so start a seam step here when the neighbour accepts the actor.
      bool seam_started = false;
      if(cross_maps && state.moving == blit::Direction::none && requested != blit::Direction::none) {
        const auto next = grid_neighbour(previous, requested);
        const auto target = grid_box_origin(next, size, *shape);
        if(!cells.contains(next) && game.can_cross_map(actor, blit::Point(int(std::floor(target.x)), int(std::floor(target.y))))) {
          state.destination = next;
          state.facing = requested;
          state.moving = requested;
          state.elapsed_ms = 0;
          seam_started = true;
        }
      }
      // A step into a connected map loads it when the step ends; tell attachments how soon.
      if(state.moving != blit::Direction::none && !cells.contains(state.destination))
        game.seam_ahead(uint32_t(state.elapsed_ms < step_ms ? step_ms - state.elapsed_ms : 0));
      auto result = game.grid_step(state, actor, requested, step_ms, cell_size, blocked_property);
      result.started = result.started || seam_started;
      if(!result.finished || cells.contains(state.cell)) return result;

      const blit::Point landed(int(std::floor(position->x)), int(std::floor(position->y)));
      if(game.cross_map(actor, landed)) {
        // A held direction keeps walking across a seam; only place() after other travel holds it.
        holding_ = false;
        return result;
      }
      const auto origin = grid_box_origin(previous, size, *shape);
      position->x = origin.x;
      position->y = origin.y;
      grid_place(state, *position, *shape, size);
      return result;
    }

  private:
    bool holding_ = false;
  };
}
