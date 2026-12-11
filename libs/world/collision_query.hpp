#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

#include "../../32blit/types/point.hpp"
#include "../../32blit/types/vec2.hpp"
#include "box_collision.hpp"
#include "world.hpp"

namespace sdk {
  /// @brief A set of collision categories, one bit per BoxCollider2D::category (0 to 31).
  using CollisionMask = uint32_t;
  /// @brief The mask holding one category.
  /// @param category Category number.
  /// @return Its bit, or 0 for categories of 32 and above.
  constexpr CollisionMask collision_bit(uint32_t category) {
    return category < 32 ? CollisionMask{1} << category : 0;
  }
  /// @brief A mask that selects every category.
  constexpr CollisionMask all_collision_categories = UINT32_MAX;

  /// @brief Where a swept box first touched another.
  struct BoxSweepHit {
    /// @brief Fraction of the move completed at contact, 0 to 1; 1 means no contact.
    double fraction = 1;
    /// @brief Unit axis normal of the face hit, pointing back at the mover; (0, 0) for an initial overlap.
    blit::Point normal{};
  };

  /// @brief Sweep a positive-area box against a stationary positive-area box. Initial
  /// overlap has no entry normal. Head-on contact at either endpoint counts;
  /// touching without moving into overlap does not. X wins a corner-entry tie.
  /// @param moving The box at its start.
  /// @param delta Requested movement.
  /// @param target The stationary box.
  /// @param hit Receives the contact; reset to no contact otherwise.
  /// @return true when the move touches the target.
  inline bool sweep_box(Box moving, blit::Vec2 delta, Box target, BoxSweepHit &hit) {
    hit = {};
    if(!(moving.left < moving.right && moving.top < moving.bottom &&
         target.left < target.right && target.top < target.bottom) ||
       !std::isfinite(delta.x) || !std::isfinite(delta.y)) return false;
    if(overlaps(moving, target)) {
      hit.fraction = 0;
      return true;
    }

    double enter = -std::numeric_limits<double>::infinity();
    double exit = std::numeric_limits<double>::infinity();
    blit::Point normal{};
    const auto clip_axis = [&](double lo, double hi, double target_lo, double target_hi,
                               double velocity, blit::Point negative_normal) {
      if(velocity == 0) return lo < target_hi && target_lo < hi;
      const bool forward = velocity > 0;
      const double entry_time = forward ? (target_lo - hi) / velocity : (target_hi - lo) / velocity;
      const double exit_time = forward ? (target_hi - lo) / velocity : (target_lo - hi) / velocity;
      if(entry_time > enter) {
        enter = entry_time;
        normal = forward ? negative_normal : blit::Point{-negative_normal.x, -negative_normal.y};
      }
      if(exit_time < exit) exit = exit_time;
      return enter < exit;
    };
    if(!clip_axis(moving.left, moving.right, target.left, target.right, delta.x, {-1, 0}) ||
       !clip_axis(moving.top, moving.bottom, target.top, target.bottom, delta.y, {0, -1}) ||
       !(enter >= 0 && enter <= 1)) return false;
    hit = {enter == 0 ? 0 : enter, normal};
    return true;
  }

  /// @brief The first entity a sweep_entities move touched.
  struct EntitySweepHit {
    /// @brief The entity hit, or invalid when nothing was.
    Entity entity{};
    /// @brief Where the contact happened.
    BoxSweepHit contact{};
  };

  /// @brief Sweep against current collider positions. The mask selects target categories
  /// only, and equal fractions prefer the lowest live entity slot.
  /// @param world World whose Transform2D and BoxCollider2D pairs are the targets.
  /// @param moving The box at its start, in world pixels.
  /// @param delta Requested movement.
  /// @param mask Target categories to test.
  /// @param ignore An entity to skip, usually the mover.
  /// @return The first contact, or an invalid entity.
  inline EntitySweepHit sweep_entities(World &world, Box moving, blit::Vec2 delta,
                                       CollisionMask mask = all_collision_categories, Entity ignore = {}) {
    EntitySweepHit best;
    if(!mask) return best;
    const auto ignored_index = world.alive(ignore) ? ignore.index() : UINT16_MAX;
    world.each<Transform2D, BoxCollider2D>([&](Entity entity, const Transform2D &pos, const BoxCollider2D &shape) {
      if(entity.index() == ignored_index || !(mask & collision_bit(shape.category))) return;
      BoxSweepHit contact;
      if(sweep_box(moving, delta, bounds(pos, shape), contact) &&
         (!best.entity || contact.fraction < best.contact.fraction ||
          (contact.fraction == best.contact.fraction && entity.index() < best.entity.index())))
        best = {entity, contact};
    });
    return best;
  }

  /// @brief Sweep an entity's own box by delta against the categories its BoxCollider2D::mask
  /// selects, skipping the entity itself. Otherwise like the Box overload.
  /// @param world World holding the mover and its targets.
  /// @param mover A live entity with Transform2D and BoxCollider2D.
  /// @param delta Requested movement.
  /// @return The first contact, or an invalid entity when nothing is hit or the mover has no box.
  inline EntitySweepHit sweep_entities(World &world, Entity mover, blit::Vec2 delta) {
    const auto *position = world.alive(mover) ? world.get<Transform2D>(mover) : nullptr;
    const auto *shape = position ? world.get<BoxCollider2D>(mover) : nullptr;
    if(!shape) return {};
    return sweep_entities(world, bounds(*position, *shape), delta, shape->mask, mover);
  }
}
