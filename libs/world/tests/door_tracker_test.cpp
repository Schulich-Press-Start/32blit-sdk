#include "door_tracker.hpp"

#include <gtest/gtest.h>

namespace {
  struct Fixture {
    sdk::World world{4};
    sdk::ComponentPool<sdk::Name> names{world, world.capacity()};
    sdk::ComponentPool<sdk::Transform2D> positions{world, world.capacity()};
    sdk::ComponentPool<sdk::BoxCollider2D> boxes{world, world.capacity()};
    sdk::ComponentPool<sdk::Door> doors{world, world.capacity()};
    sdk::DoorTracker tracker{world};

    sdk::Entity place(const char *name, float x) {
      const auto entity = world.create(name);
      world.add<sdk::Transform2D>(entity)->x = x;
      world.add<sdk::BoxCollider2D>(entity);
      return entity;
    }

    sdk::Door *door(const char *name, float x, const char *scene, const char *arrival) {
      auto *door = world.add<sdk::Door>(place(name, x));
      sdk::set_text(door->scene, scene);
      sdk::set_text(door->arrival, arrival);
      return door;
    }

    void move_player(float x) { world.get<sdk::Transform2D>(world.find("player"))->x = x; }
  };
}

TEST(DoorTracker, SpawnInsideADoorDoesNotFireUntilTheActorLeavesAndReturns) {
  Fixture f;
  const auto *shed = f.door("shed_door", 0, "scenes/shed.scene", "from_garden");
  f.place("player", 2);
  f.tracker.reset("player");
  EXPECT_EQ(f.tracker.entered(), nullptr);
  f.move_player(20);
  EXPECT_EQ(f.tracker.entered(), nullptr);
  f.move_player(1);
  EXPECT_EQ(f.tracker.entered(), shed);
  EXPECT_EQ(f.tracker.entered(), nullptr);
}

TEST(DoorTracker, DoorWithoutASceneOrArrivalIsNeverReported) {
  Fixture f;
  f.door("no_scene", 20, "", "from_garden");
  f.door("no_arrival", 40, "scenes/shed.scene", "");
  f.place("player", 100);
  f.tracker.reset("player");
  for(const float x : {20.0f, 100.0f, 40.0f}) {
    f.move_player(x);
    EXPECT_EQ(f.tracker.entered(), nullptr);
  }
}
