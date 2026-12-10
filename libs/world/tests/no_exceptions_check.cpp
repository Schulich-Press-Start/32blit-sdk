// Compile-only: built without exceptions, like the device toolchains.
// Instantiates the world templates so their bodies are checked as well.
#include "actions.hpp"
#include "scene.hpp"
#include "world.hpp"

namespace {
  struct NoExceptionsCounter { int value = 0; };
}

int blit_world_no_exceptions_check() {
  sdk::World world(4);
  sdk::ComponentPool<NoExceptionsCounter> counters(world, 4);
  sdk::ComponentPool<sdk::Transform2D> transforms(world, 4);
  const auto entity = world.create();
  counters.emplace(entity);
  int total = 0;
  world.each<sdk::Transform2D>([&](sdk::Entity, sdk::Transform2D &transform) { total += int(transform.x); });
  return world.valid() ? total : -1;
}
