#pragma once

#include "overlap_tracker.hpp"

#include <string_view>

namespace sdk {
  /// @brief Reports the Door an actor walks into, so the game can travel through it.
  ///
  /// Doors are entities with Door, Transform2D and BoxCollider2D. A door counts only when
  /// both its scene and arrival are set. Allocate the tracker once, beside the GameScene;
  /// reset and entered do not allocate. The World must outlive the tracker.
  class DoorTracker {
  public:
    /// @brief Track doors in a World.
    /// @param world The world holding the actor and its doors.
    explicit DoorTracker(World &world) : world_(world), overlaps_(world) {}
    DoorTracker(const DoorTracker &) = delete;
    DoorTracker &operator=(const DoorTracker &) = delete;

    /// @brief Start tracking an actor from where it stands. Call from on_loaded.
    ///
    /// Doors the actor already overlaps become the baseline, so arriving inside a door
    /// does not send the actor straight back; it must leave and walk in again.
    /// @param actor Name of the moving entity, such as "player".
    /// @param mask Collision categories that doors use.
    void reset(std::string_view actor, CollisionMask mask = all_collision_categories) {
      actor_ = world_.find(actor);
      mask_ = mask;
      overlaps_.reset();
      overlaps_.update(actor_, mask_, Configured{world_});
    }

    /// @brief Check the tracked actor against doors after it has moved. Call once per update.
    /// @return The door entered during this update, or nullptr. Valid until the next World change.
    const Door *entered() {
      for(const auto &event : overlaps_.update(actor_, mask_, Configured{world_}))
        if(event.phase == OverlapPhase::Enter) return world_.get<Door>(event.other);
      return nullptr;
    }

  private:
    // Doors without a destination are scenery; ignoring them keeps the travel call valid.
    struct Configured {
      World &world;
      bool operator()(Entity entity) const {
        const auto *door = world.get<Door>(entity);
        return door && door->scene[0] && door->arrival[0];
      }
    };

    World &world_;
    OverlapTracker overlaps_;
    Entity actor_;
    CollisionMask mask_ = all_collision_categories;
  };
}
