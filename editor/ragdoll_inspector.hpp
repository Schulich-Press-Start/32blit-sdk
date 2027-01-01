#pragma once

#include "component_draft.hpp"
#include "three_d_components.hpp"

#include <algorithm>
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
  /// Tooltip.
  const char *help;
  /// Value change per pixel while dragging.
  float speed = 1;
  /// Accepted range.
  double minimum = 0, maximum = 0;
};

/// @brief The Ragdoll3D inspector, in display order. Ranges match sdk::validate_ragdoll3d.
inline constexpr FieldHint ragdoll_hints[] = {
  {"limp", nullptr, "", "The character is limp: it falls, and stands up again when this is turned off.\n"
                        "Leave it off and let a trigger or other game code turn it on.\n"
                        "On in the saved scene, the character falls as soon as the scene starts."},
  {"gravity", "Falling", "m/s\xc2\xb2", "Downward acceleration. Lower it for a slow, floating fall.", .05f, -1000, 1000},
  {"damping", nullptr, "per s", "Share of the speed lost to the air per second. Higher falls more softly.", .01f, 0, 50},
  {"impulse_radius", nullptr, "m", "How far a hit from code spreads over the body. Around 1.5 topples a person hit in the\n"
                                   "chest; 0 pushes the whole body alike, so it slides. Drop has no hit, so it does not use this.",
   .01f, 0, 1000},
  {"friction", "Landing", "", "Grip on the floor and walls: 0 slides like ice, 1 hardly slides.", .01f, 0, 10},
  {"radius", nullptr, "m, 0 = automatic", "Collision radius of every joint. 0 measures each limb from the mesh.", .002f, 0, 10},
  {"collision_mask", nullptr, "", "The collision categories the body lands on."},
  {"rest_speed", "Coming to rest", "m/s", "The body comes to rest once every joint is slower than this.", .002f, 0, 100},
  {"max_seconds", nullptr, "s", "The body rests after this long wherever it is, even if it is still moving.", .05f, .1, 600},
};

/// @brief The inspector's Drop and Stand up buttons: what they send to the running game, and why they cannot.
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
    if(!world_) return "Start the game to try the fall: Build & Run or Preview saved scene.";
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
    const auto fields = component_fields(tuning);
    queue(entity, "limp", "false");
    for(const auto &[field, value] : fields) if(field != "limp") queue(entity, field, value);
    queue(entity, "limp", "true");
    begin(entity, "Dropped in the running game. Change a value and press Drop again.");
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
    commands_.pop_front();
    if(!error.empty()) {
      commands_.clear();
      status_ = "The game refused: " + error;
    } else if(commands_.empty()) status_ = done_;
  }
  /// @brief The outcome of the last button press.
  /// @param entity Entity name.
  /// @return A message, or an empty string when the last press was for another entity.
  std::string_view status(std::string_view entity) const {
    return entity == entity_ ? std::string_view(status_) : std::string_view();
  }

private:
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
