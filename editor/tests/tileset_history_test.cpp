#include "../tileset_history.hpp"
#include "check.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
  using editor::FrameDurationChange;
  using editor::TilesetHistory;

  struct Frame {
    uint32_t cell = 0, duration_ms = 0;
  };
  struct Animation {
    std::string name;
    std::vector<Frame> frames;
  };
  struct Descriptor {
    std::vector<Animation> animations;
    std::vector<sdk::TerrainSet> terrains;
  };
  // The fields of the Tilesets tab that Undo and Redo touch.
  struct Tab {
    Descriptor descriptor;
    int selected_tile = 1;
    size_t animation_frame = 0;
    int terrain_set = -1, terrain_color = 0;
  };

  sdk::TerrainSet grass_set() {
    sdk::TerrainSet set;
    set.name = "Ground";
    set.colors.push_back({"Grass", "#3c8c3c", 1});
    return set;
  }

  TilesetHistory::TerrainChange before(const Tab &tab) { return {tab.descriptor.terrains, tab.terrain_set, tab.terrain_color}; }

  void undo_and_redo_restore_terrain_tags_and_selection() {
    Tab tab;
    tab.descriptor.terrains.push_back(grass_set());
    tab.terrain_set = 0;
    TilesetHistory history;

    // Tag tile 5's top-left corner with Grass.
    history.record(before(tab));
    tab.terrain_color = 1;
    tab.descriptor.terrains[0].tiles.push_back({5, {0, 0, 0, 0, 0, 0, 0, 1}});

    CHECK(history.can(false) && !history.can(true));
    CHECK(history.apply(false, tab));
    CHECK(tab.descriptor.terrains[0].tiles.empty());
    CHECK(tab.terrain_color == 0);
    CHECK(history.apply(true, tab));
    CHECK(tab.descriptor.terrains[0].tiles.size() == 1 && tab.descriptor.terrains[0].tiles[0].colors[7] == 1);
    CHECK(tab.terrain_color == 1);
  }

  void undo_restores_a_deleted_set_and_its_colour() {
    Tab tab;
    tab.descriptor.terrains.push_back(grass_set());
    tab.terrain_set = 0;
    TilesetHistory history;
    history.record(before(tab));
    tab.descriptor.terrains[0].colors[0].color = "#ff0000";
    history.record(before(tab));
    tab.descriptor.terrains.clear();
    tab.terrain_set = -1;

    history.apply(false, tab);
    CHECK(tab.terrain_set == 0 && tab.descriptor.terrains.size() == 1);
    CHECK(tab.descriptor.terrains[0].colors[0].color == "#ff0000");
    history.apply(false, tab);
    CHECK(tab.descriptor.terrains[0].colors[0].color == "#3c8c3c");
  }

  void duration_and_terrain_steps_undo_in_the_order_they_were_made() {
    Tab tab;
    tab.descriptor.animations.push_back({"water", {{3, 100}, {4, 100}}});
    tab.descriptor.terrains.push_back(grass_set());
    tab.terrain_set = 0;
    TilesetHistory history;
    history.record(FrameDurationChange{"water", 1, 4, 100});
    tab.descriptor.animations[0].frames[1].duration_ms = 250;
    history.record(before(tab));
    tab.descriptor.terrains[0].name = "Meadow";

    CHECK(history.apply(false, tab));
    CHECK(tab.descriptor.terrains[0].name == "Ground");
    CHECK(tab.descriptor.animations[0].frames[1].duration_ms == 250);
    CHECK(!history.apply(false, tab));
    CHECK(tab.descriptor.animations[0].frames[1].duration_ms == 100);
    CHECK(tab.selected_tile == 4 && tab.animation_frame == 1);
    CHECK(!history.can(false));
  }

  void a_frame_change_drops_duration_steps_but_keeps_terrain_steps() {
    Tab tab;
    tab.descriptor.animations.push_back({"water", {{3, 100}}});
    tab.descriptor.terrains.push_back(grass_set());
    tab.terrain_set = 0;
    TilesetHistory history;
    history.record(before(tab));
    tab.descriptor.terrains[0].name = "Meadow";
    history.record(FrameDurationChange{"water", 0, 3, 100});
    tab.descriptor.animations[0].frames[0].duration_ms = 300;
    // A frame added in front of frame 0 makes the duration step point at the wrong frame.
    tab.descriptor.animations[0].frames.insert(tab.descriptor.animations[0].frames.begin(), Frame{9, 50});
    history.drop_durations();

    CHECK(history.apply(false, tab));
    CHECK(tab.descriptor.terrains[0].name == "Ground");
    CHECK(tab.descriptor.animations[0].frames[0].duration_ms == 50);
    CHECK(!history.can(false));
  }

  void a_new_edit_clears_redo() {
    Tab tab;
    tab.descriptor.terrains.push_back(grass_set());
    TilesetHistory history;
    history.record(before(tab));
    tab.descriptor.terrains[0].name = "Meadow";
    history.apply(false, tab);
    CHECK(history.can(true));
    history.record(before(tab));
    CHECK(!history.can(true));
  }
}

int main() {
  undo_and_redo_restore_terrain_tags_and_selection();
  undo_restores_a_deleted_set_and_its_colour();
  duration_and_terrain_steps_undo_in_the_order_they_were_made();
  a_frame_change_drops_duration_steps_but_keeps_terrain_steps();
  a_new_edit_clears_redo();
  std::puts("Tileset history tests passed");
  return EXIT_SUCCESS;
}
