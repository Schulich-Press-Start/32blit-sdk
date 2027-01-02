#pragma once

#include "component_draft.hpp"
#include "three_d_components.hpp"

#include "../libs/three_d/vec3d_math.hpp"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {
/// @brief How the inspector shows one numeric, mask or checkbox field.
struct FieldHint {
  /// Reflected field name.
  const char *field;
  /// Heading drawn above the field; null continues the section before it.
  const char *section;
  /// Unit shown after the name; empty for none.
  const char *unit;
  /// Value change per pixel while dragging.
  float speed = 1;
  /// Accepted range.
  double minimum = 0, maximum = 0;
};

/// @brief The Ragdoll3D inspector, in display order. Ranges match sdk::validate_ragdoll3d.
inline constexpr FieldHint ragdoll_hints[] = {
  {"limp", nullptr, ""},
  {"gravity", "Falling", "m/s\xc2\xb2", .05f, -1000, 1000},
  {"damping", nullptr, "per s", .01f, 0, 50},
  {"impulse_radius", nullptr, "m", .01f, 0, 1000},
  {"friction", "Landing", "", .01f, 0, 10},
  {"radius", nullptr, "m, 0 = automatic", .002f, 0, 10},
  {"collision_mask", nullptr, ""},
  {"rest_speed", "Coming to rest", "m/s", .002f, 0, 100},
  {"max_seconds", nullptr, "s", .05f, .1, 600},
};

/// @brief Where a hit lands on a character, in the character's own space.
struct RagdollHit {
  /// Bone that is hit, for the inspector's text.
  std::string bone;
  /// Point of the hit, and where it pushes.
  sdk::Vec3D point, direction;
};

/// @brief The inspector's Drop, Hit and Stand up buttons: what they send to the running game, and why they cannot.
///
/// The commands change the game's live component only, never the scene document. The editor sends them one at a time
/// over the debug bridge.
class RunningRagdolls {
public:
  /// @brief Records the state of the connected game. Call every frame.
  /// @param world True while a game with a World is connected.
  /// @param paused True while that game is paused.
  void set_game(bool world, bool paused) {
    world_ = world;
    paused_ = paused;
    if(world) return;
    listed_ = false;
    entities_.clear();
    commands_.clear();
    status_.clear();
  }
  /// @brief Reports whether a game with a World is connected.
  bool game_running() const { return world_; }
  /// @brief Records which entities of the running game can drop.
  /// @param names Names of entities with a Ragdoll3D that console commands can address.
  void set_entities(std::vector<std::string> names) {
    entities_ = std::move(names);
    listed_ = true;
  }
  /// @brief Why an entity cannot be dropped right now.
  /// @param entity Entity name.
  /// @return The reason and what to do about it; empty when the buttons work.
  std::string blocker(std::string_view entity) const {
    if(!world_) return "Start the game to try the fall: Run or Preview.";
    if(!listed_) return "Connecting to the running game...";
    if(std::find(entities_.begin(), entities_.end(), entity) == entities_.end())
      return "The running game has no \"" + std::string(entity) + "\" with a Ragdoll3D. Save the scene and start the game again.";
    if(paused_) return "The game is paused. Choose Game > Resume to try the fall.";
    return {};
  }
  /// @brief Queues a fall with the given tuning. A character that is already limp stands up first and falls again.
  /// @param entity Entity name.
  /// @param tuning Tuning as shown in the inspector, saved or not.
  /// @throws std::runtime_error When a value cannot be formatted.
  void drop(const std::string &entity, const sdk::Ragdoll3D &tuning) {
    if(busy()) return;
    stand_with(entity, tuning);
    queue(entity, "limp", "true");
    begin(entity, "Dropped in the running game. Change a value and press Drop again.");
  }
  /// @brief Queues a fall with the given tuning and a push.
  /// @param entity Entity name.
  /// @param tuning Tuning as shown in the inspector, saved or not.
  /// @param hit Where it lands.
  /// @param strength Speed the hit adds at its point, in metres per second.
  /// @throws std::runtime_error When a value cannot be formatted.
  void hit(const std::string &entity, const sdk::Ragdoll3D &tuning, const RagdollHit &hit, float strength) {
    if(busy()) return;
    stand_with(entity, tuning);
    std::string command = "hit " + entity;
    for(const float value : {hit.point.x, hit.point.y, hit.point.z, hit.direction.x, hit.direction.y, hit.direction.z, strength}) {
      char text[32];
      std::snprintf(text, sizeof(text), " %.5g", double(value));
      command += text;
    }
    commands_.push_back(std::move(command));
    begin(entity, "Hit in the running game. Change a value and press Hit again.");
  }
  /// @brief Queues the return to the clip.
  /// @param entity Entity name.
  void stand_up(const std::string &entity) {
    if(busy()) return;
    queue(entity, "limp", "false");
    begin(entity, "Standing again in the running game.");
  }
  /// @brief Reports whether commands are still on their way.
  bool busy() const { return !commands_.empty(); }
  /// @brief The console command to send next.
  /// @return The command, or null when there is none. It stays first until replied().
  const std::string *command() const { return commands_.empty() ? nullptr : &commands_.front(); }
  /// @brief Takes the game's answer to command(). An error drops the commands after it.
  /// @param error The game's message; empty on success.
  void replied(const std::string &error) {
    if(commands_.empty()) return;
    // A game that does not know the command answers with the ones it has.
    const bool unknown_hit = commands_.front().compare(0, 4, "hit ") == 0 && error.compare(0, 13, "expected set,") == 0;
    commands_.pop_front();
    if(!error.empty()) {
      commands_.clear();
      status_ = unknown_hit ? "This game was built before Hit existed. Build it again." : "The game refused: " + error;
    } else if(commands_.empty()) status_ = done_;
  }
  /// @brief The outcome of the last button press.
  /// @param entity Entity name.
  /// @return A message, or an empty string when the last press was for another entity.
  std::string_view status(std::string_view entity) const {
    return entity == entity_ ? std::string_view(status_) : std::string_view();
  }

private:
  void stand_with(const std::string &entity, const sdk::Ragdoll3D &tuning) {
    const auto fields = component_fields(tuning);
    queue(entity, "limp", "false");
    for(const auto &[field, value] : fields) if(field != "limp") queue(entity, field, value);
  }
  void queue(const std::string &entity, const std::string &field, const std::string &value) {
    commands_.push_back("set " + entity + ".Ragdoll3D." + field + ' ' + value);
  }
  void begin(const std::string &entity, const char *done) {
    entity_ = entity;
    status_.clear();
    done_ = done;
  }
  // listed_: the connected game's entity list has arrived.
  bool world_ = false, paused_ = false, listed_ = false;
  std::vector<std::string> entities_;
  std::deque<std::string> commands_;
  std::string entity_, status_;
  const char *done_ = "";
};
}
