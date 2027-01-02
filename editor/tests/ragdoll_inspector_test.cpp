#include "../ragdoll_inspector.hpp"
#include "check.hpp"

#include <cstdio>
#include <cstring>

namespace {
// The inspector walks the hints instead of the reflection, so a field without one would be invisible.
void every_ragdoll_field_is_shown_once_with_a_range_the_sdk_accepts() {
  const auto *type = sdk::component_info<sdk::Ragdoll3D>();
  CHECK(type->field_count == sizeof(editor::ragdoll_hints) / sizeof(editor::ragdoll_hints[0]));
  for(uint8_t i = 0; i < type->field_count; ++i) {
    const auto &field = type->fields[i];
    unsigned shown = 0;
    for(const auto &hint : editor::ragdoll_hints) {
      if(std::strcmp(hint.field, field.name)) continue;
      ++shown;
      if(field.type != sdk::FieldType::Float) continue;
      for(const double limit : {hint.minimum, hint.maximum}) {
        sdk::Ragdoll3D value;
        const float number = float(limit);
        std::memcpy(reinterpret_cast<char *>(&value) + field.offset, &number, sizeof(number));
        CHECK(!sdk::validate_ragdoll3d(value));
      }
    }
    CHECK(shown == 1);
  }
}

editor::RunningRagdolls playing() {
  editor::RunningRagdolls running;
  running.set_game(true, false);
  running.set_entities({"guard"});
  return running;
}

void drop_sends_unsaved_tuning_between_standing_up_and_falling() {
  auto running = playing();
  sdk::Ragdoll3D tuning;
  tuning.gravity = 4.5f;
  tuning.collision_mask = 9;
  running.drop("guard", tuning);
  std::vector<std::string> sent;
  while(const auto *command = running.command()) {
    sent.push_back(*command);
    CHECK(running.status("guard").empty());
    running.replied({});
  }
  // Standing up first makes a second Drop fall again; the fall comes last, once all values have arrived.
  CHECK(sent.size() == 10);
  CHECK(sent.front() == "set guard.Ragdoll3D.limp false" && sent.back() == "set guard.Ragdoll3D.limp true");
  CHECK(std::count(sent.begin(), sent.end(), "set guard.Ragdoll3D.gravity 4.5") == 1);
  CHECK(std::count(sent.begin(), sent.end(), "set guard.Ragdoll3D.collision_mask 9") == 1);
  CHECK(!running.status("guard").empty() && running.status("other").empty());
}

void a_hit_sends_the_tuning_and_then_the_push_instead_of_a_fall() {
  auto running = playing();
  sdk::Ragdoll3D tuning;
  tuning.impulse_radius = 1.5f;
  running.hit("guard", tuning, {"chest", {0, .5f, -.25f}, {1, 0, 0}}, 4);
  std::vector<std::string> sent;
  while(const auto *command = running.command()) {
    sent.push_back(*command);
    running.replied({});
  }
  CHECK(sent.size() == 10 && sent.front() == "set guard.Ragdoll3D.limp false");
  CHECK(std::count(sent.begin(), sent.end(), "set guard.Ragdoll3D.impulse_radius 1.5") == 1);
  CHECK(sent.back() == "hit guard 0 0.5 -0.25 1 0 0 4");
  CHECK(running.status("guard").find("Hit") != std::string_view::npos);
  // A game from before the command lists the ones it knows.
  running.hit("guard", tuning, {"chest", {}, {1, 0, 0}}, 4);
  while(running.command()->compare(0, 4, "hit ")) running.replied({});
  running.replied("expected set, destroy, add, remove, spawn or load_scene");
  CHECK(running.status("guard").find("Build it again") != std::string_view::npos);
}

void a_refused_command_stops_the_fall_and_says_why() {
  auto running = playing();
  running.drop("guard", {});
  running.replied({});
  running.replied("unknown entity");
  CHECK(!running.command());
  CHECK(running.status("guard").find("unknown entity") != std::string_view::npos);
  running.stand_up("guard");
  CHECK(*running.command() == "set guard.Ragdoll3D.limp false");
}

void blocker_names_what_is_missing() {
  editor::RunningRagdolls running;
  CHECK(running.blocker("guard").find("Run") != std::string::npos);
  running = playing();
  CHECK(running.blocker("guard").empty());
  CHECK(running.blocker("other").find("other") != std::string::npos);
  running.set_game(true, true);
  CHECK(running.blocker("guard").find("Resume") != std::string::npos);
  // A game that goes away takes its unsent commands and its entities with it.
  running = playing();
  running.drop("guard", {});
  running.set_game(false, false);
  CHECK(!running.command());
  running.set_game(true, false);
  // Until the new game has listed its entities, nothing is known to be missing.
  CHECK(running.blocker("guard").find("Connecting") != std::string::npos);
}
}

int main() {
  every_ragdoll_field_is_shown_once_with_a_range_the_sdk_accepts();
  drop_sends_unsaved_tuning_between_standing_up_and_falling();
  a_hit_sends_the_tuning_and_then_the_push_instead_of_a_fall();
  a_refused_command_stops_the_fall_and_says_why();
  blocker_names_what_is_missing();
  std::puts("Ragdoll inspector tests passed");
}
