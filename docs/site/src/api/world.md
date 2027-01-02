---
title: World and scenes
order: 60
summary: World, entities, components, the registry, the scene format, 2D components, collision categories, grid movement, doors, tile properties and input actions.
---

The World module stores a game's objects as entities with components, and reads them from scene files. The [Game scene](game_scene.md) module builds a ready-made player on top of it; most games use both and reach the World through `GameScene::world`.

| Header | Contents |
| --- | --- |
| `world.hpp`, `registry.hpp` | [[sdk::World]], [[sdk::Entity]], [[sdk::ComponentPool]], the built-in 2D components and `SDK_COMPONENT` |
| `scene.hpp` | The scene file reader and writer, [[sdk::SceneRuntime]] |
| `box_collision.hpp`, `collision_query.hpp`, `overlap_tracker.hpp` | Boxes, collision categories, sweeps and overlap events |
| `door_tracker.hpp` | [[sdk::DoorTracker]] |
| `grid_step.hpp`, `grid_navigation.hpp`, `tile_movement.hpp` | Cell-by-cell movement, route finding and sliding against solid tiles |
| `input_actions.hpp` | [[sdk::InputActions]] |

`game_scene.hpp` includes `world.hpp`, `registry.hpp`, the collision headers and the grid and tile movement headers.

## Entities and components

A [[sdk::World]] holds up to a fixed number of entities, chosen when it is created. An entity has no data of its own: it is a handle ([[sdk::Entity]]) that components attach to. A component is a plain struct, such as [[sdk::Transform2D]] for a position or [[sdk::Sprite]] for artwork. Each component type lives in a [[sdk::ComponentPool]] attached to the World.

`GameScene` creates the World (256 entities by default) and attaches pools for all built-in components, so with a scene game you only use the World:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

void hide_coin(const char *name) {
  sdk::Entity coin = game.world.find(name);
  sdk::Sprite *sprite = game.world.get<sdk::Sprite>(coin);
  if (sprite != nullptr) {
    sprite->visible = false;
  }
}

void remove_coin(const char *name) {
  sdk::Entity coin = game.world.find(name);
  if (coin) {
    game.world.destroy(coin);
  }
}
```

| Call | Does |
| --- | --- |
| `world.create(name)` | Creates an entity, optionally with a unique name. Returns an invalid handle when the World is full or the name is taken. |
| `world.find(name)` | Finds a live entity by name. |
| `world.get<T>(entity)` | Returns the entity's `T`, or `nullptr` when it has none. |
| `world.add<T>(entity)` | Adds a default `T` (or returns the existing one). Returns `nullptr` when the pool is full or missing. |
| `world.remove<T>(entity)` | Removes the entity's `T`. |
| `world.destroy(entity)` | Destroys the entity and all its components. |
| `world.alive(entity)` | Tests whether a handle still names a live entity. |

An `Entity` converts to `bool`: `false` for an invalid handle. A handle becomes stale when its entity is destroyed. Never store one in a save file, and do not keep component pointers across a scene load or across adding and removing components of that type.

### Visiting entities

`first_with<T>()` and `next_with<T>()` walk every entity that has a `T`:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

int count_visible_sprites() {
  int count = 0;
  for (sdk::Entity e = game.world.first_with<sdk::Sprite>(); e; e = game.world.next_with<sdk::Sprite>(e)) {
    const sdk::Sprite *sprite = game.world.get<sdk::Sprite>(e);
    if (sprite->visible) {
      count = count + 1;
    }
  }
  return count;
}
```

`world.each<A, B>(function)` calls a function for every entity that has all the listed components. The function receives the entity and a reference to each component:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

void face_right(sdk::Entity entity, sdk::Transform2D &position, sdk::Sprite &sprite) {
  if (position.x < 160.0f) {
    sprite.flip_x = false;
  }
}

void update_facing() {
  game.world.each<sdk::Transform2D, sdk::Sprite>(face_right);
}
```

Inside `each` you may change component fields, but creating or destroying entities and adding or removing components fails until it returns. Collect what to change and do it afterwards. The visiting order is not specified.

## Your own components

Declare a plain struct with fields of type `bool`, `int32_t`, `uint32_t`, `float`, `sdk::Entity`, `char[sdk::string_field_size]` or `char[sdk::path_field_size]` (an enum with `uint32_t` storage also works). Register it once, in one source file, with `SDK_COMPONENT`, listing the fields that scenes and the editor may set:

```cpp
#include "game_scene.hpp"

struct Patrol {
  float speed = 30.0f;    // pixels per second
  float distance = 64.0f; // pixels from the start point
  bool vertical = false;
};
SDK_COMPONENT(Patrol, speed, distance, vertical);

sdk::GameScene game;

void init() {
  blit::set_screen_mode(blit::ScreenMode::hires);
  static sdk::ComponentPool<Patrol> patrols(game.world, 64);
  game.open();
}
```

- Attach a pool for each of your component types in `init()`, before `game.open()`. A scene that uses a component without a pool fails to load.
- The pool capacity (64 here) is the most entities that can have the component at once, at most the World's capacity. A pool above that capacity, a second pool for the same type, or a pool attached during a query is left empty and `game.world.valid()` turns false; `game.open()` then fails with one logged error.
- A component may have at most 24 registered fields ([[sdk::max_component_fields]]), and every type must be safe to move without exceptions.
- A game can register at most 64 component types ([[sdk::max_components]]), counting the built-in ones.

The editor learns about your components from `registry.json`. In `CMakeLists.txt`, pass the source file with `SDK_COMPONENT` to `blit_component_metadata` as well as to the game, rebuild, and reopen the project:

```cmake
blit_scene_game(game SOURCES game.cpp patrol.cpp)
blit_component_metadata(game_registry "${CMAKE_CURRENT_SOURCE_DIR}/registry.json" patrol.cpp)
add_dependencies(game game_registry)
```

Scenes that use your components only run in a game you build yourself (**Run**), not in the generic player.

## The scene format

A `.scene` file is text. The first line is the header `scene 1 Title`. Each entity starts with an unindented `entity key` line; its components follow, indented, one per line, with `field=value` pairs:

```text
scene 1 Garden
# blit-map scenes/garden.map
prefab coin
  Sprite asset=assets/coin clip=spin offset_x=-4 offset_y=-4
  BoxCollider2D offset_x=-4 offset_y=-4 width=8 height=8 category=2
entity player
  Transform2D x=152 y=120
  Sprite asset=assets/gardener clip=idle offset_x=-6 offset_y=-7
  BoxCollider2D offset_x=-5 offset_y=-5 width=10 height=10
entity coin_1 : coin
  Transform2D x=200 y=96
entity coin_2 : coin name=bonus_coin group=pickups
  Transform2D x=240 y=96
  Sprite clip=shine
entity camera
  Camera2D follow=@player
```

| Syntax | Meaning |
| --- | --- |
| `scene 1 Title` | Header: format version 1 and a title. |
| `# text` | A comment. On the second line, `# blit-map path.map` chooses the scene's tile map; without it the scene uses the `.map` file with its own base name. |
| `entity key` | A placed entity. Its runtime name is the key unless `name=` gives another. `group=` files it in an editor folder and has no effect in the game. |
| `prefab key` | A template that is not placed itself. |
| `entity key : prefab` | An entity that starts with the prefab's components and values. Its own lines override single fields. |
| `include path.scene` | Reads the entities and prefabs of another scene file. Included entities are read-only in the editor. |
| `field=value` | A field value. Booleans are `true` or `false` (or `1` and `0`). Quote text that contains spaces: `text="two words"`. |
| `field=@key` | A reference to another entity in the scene, for `Entity` fields such as `Camera2D.follow`. |

Fields you leave out keep the prefab's value, or the C++ default of the struct. An unknown component or field, a bad value, or a reference to a missing entity makes the whole scene fail to load, with the file and line in the error.

Most games load scenes through `GameScene::open()` and `GameScene::travel()`. Lower-level code can read a scene into a [[sdk::SceneDocument]] with [[sdk::read_scene_file]], or load it into a World with a [[sdk::SceneRuntime]].

## Built-in 2D components

| Component | Fields | Use |
| --- | --- | --- |
| [[sdk::Transform2D]] | `x`, `y`, `rotation` | Position in world pixels (y down) and rotation in radians |
| [[sdk::Sprite]] | `asset`, `clip`, `offset_x`, `offset_y`, `layer`, `flip_x`, `clip_bottom`, `visible` | Artwork from a `.sprite.json` and its named clip, drawn at the transform plus the offset |
| [[sdk::BoxCollider2D]] | `offset_x`, `offset_y`, `width`, `height`, `category`, `mask` | An axis-aligned box relative to the transform |
| [[sdk::Camera2D]] | `clamp_to_map`, `follow` | A view that game code can draw through |
| [[sdk::Door]] | `scene`, `arrival` | A travel target, used with `DoorTracker` |
| [[sdk::ScreenUi]] | `asset`, `layer`, `dim`, `visible`, `interactive`, `modal`, `menu_toggles` | A full-screen `.ui.json` layout over the world |
| [[sdk::ParticleEmitter2D]] | `asset`, `layer`, `seed`, `emitting` | Particle emitters from a `.vfx.json` |
| [[sdk::Vfx2D]] | `asset`, `layer`, `playing` | A one-shot `.vfx.json` composition |

The runtime name of an entity is the `Name` component, which a scene sets with the entity key or `name=`. The 3D components (`Transform3D`, `MeshRenderer3D`, `Camera3D` and others) are listed in [All 3D components](../start/3d-scenes.md#all-3d-components).

`layer` orders drawing: smaller values draw nearer the front, and sprites, effects and map layers share the same order. Change sprite fields at runtime through `world.get<sdk::Sprite>()`, and use [[sdk::set_text]] for `asset` and `clip`, which refuses text that does not fit.

## Collision

[[sdk::bounds]] turns a `Transform2D` and a `BoxCollider2D` into a [[sdk::Box]] (`left`, `top`, `right`, `bottom` in world pixels), and [[sdk::overlaps]] tests two boxes. Boxes that only touch do not overlap, and a box with zero width or height never overlaps anything.

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

bool player_touches(const char *name) {
  const sdk::Transform2D *player_position = game.position("player");
  const sdk::BoxCollider2D *player_box = game.collider("player");
  const sdk::Transform2D *other_position = game.position(name);
  const sdk::BoxCollider2D *other_box = game.collider(name);
  if (!player_position || !player_box || !other_position || !other_box) {
    return false;
  }
  return sdk::overlaps(sdk::bounds(*player_position, *player_box), sdk::bounds(*other_position, *other_box));
}
```

The SDK never moves or stops entities on its own when boxes overlap. Your code decides what a contact means.

### Collision categories

`BoxCollider2D::category` is a number from 0 to 31 that says what kind of thing a box is. Name the categories in the editor with **File > Collision Categories...**. The names are saved in `blit-project.json`, index 0 first, and the inspector shows them:

```json
"collision_categories": ["Default", "Door", "Pickup", "Enemy"]
```

Queries take a [[sdk::CollisionMask]] that selects the categories to test. Build one with [[sdk::collision_bit]] and combine bits with `|`:

```cpp
#include "collision_query.hpp"

const sdk::CollisionMask pickups_and_enemies = sdk::collision_bit(2) | sdk::collision_bit(3);
```

[[sdk::all_collision_categories]] selects every category. A category of 32 or more matches no mask. The mask filters the targets only; the moving box's own category does not matter.

### Collider masks

`BoxCollider2D::mask` is the set of categories a box detects, like a collision mask in Godot: box A detects box B when A's `mask` has the bit of B's `category`. The default mask has every bit set, so a box detects every category until you clear some of the inspector's mask checkboxes or set `mask` in code.

Calls without a mask argument use the entity's own mask:

| Call | Uses the mask of |
| --- | --- |
| `tracker.update(entity)`, `tracker.update(entity, filter)` | the observed entity |
| `sdk::sweep_entities(world, entity, delta)` | the moving entity, which the sweep skips |
| `game.sweep(entity, delta)` | the moving entity, which the sweep skips; solid tiles are tested too |

A mask argument, such as `tracker.update(entity, mask)` or `sdk::sweep_entities(world, box, delta, mask)`, replaces the entity's own mask for that call.

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

// Move the player unless a box in its mask's categories is in the way.
void step_player(blit::Vec2 delta) {
  sdk::Entity player = game.world.find("player");
  const sdk::SceneSweepHit hit = game.sweep(player, delta);
  sdk::Transform2D *position = game.world.get<sdk::Transform2D>(player);
  if (position != nullptr && hit.kind == sdk::SceneHitKind::None) {
    position->x += delta.x;
    position->y += delta.y;
  }
}
```

### Sweeps and overlap events

- [[sdk::sweep_entities]] moves a box by a delta and returns the first entity box it would touch, with the fraction of the move completed and the face normal. `GameScene::sweep()` also tests solid tiles.
- [[sdk::OverlapTracker]] reports when one entity starts touching (`Enter`), keeps touching (`Stay`) or stops touching (`Exit`) other boxes. Create it once with the World and call `update()` after moving each update.

```cpp
#include "game_scene.hpp"
#include "overlap_tracker.hpp"

sdk::GameScene game;
sdk::OverlapTracker pickups(game.world);
int coins = 0;

void collect_pickups() {
  sdk::Entity player = game.world.find("player");
  const std::vector<sdk::OverlapEvent> &events = pickups.update(player, sdk::collision_bit(2));
  for (const sdk::OverlapEvent &event : events) {
    if (event.phase == sdk::OverlapPhase::Enter) {
      coins = coins + 1;
      blit::log("coins: %d", coins);
    }
  }
}
```

Handle the events after `update()` returns. An `Exit` event can refer to an entity that has already been destroyed, so check `world.alive(event.other)` before using it. Call `reset()` after a scene load so the new scene starts with no contacts.

## Doors

A door is an entity with a [[sdk::Door]] (the destination `scene` and the `arrival` entity there), a `Transform2D` and a `BoxCollider2D`:

```text
entity shed_door
  Transform2D x=144 y=208
  BoxCollider2D offset_x=-12 offset_y=-9 width=24 height=18 category=1
  Door scene=scenes/shed.scene arrival=from_garden
entity from_shed
  Transform2D x=152 y=184
```

**Migrating an older project:** `Door` used to be a game component (`door.hpp`/`door.cpp` with `SDK_COMPONENT(Door, scene, arrival)`). It is built in now, so delete your own `Door` and use `sdk::Door`; scenes keep working because the fields are the same. Two components with one name are refused: `sdk::duplicate_component_name()` reports the name, `GameScene::open()` fails with one logged error, and the registry exporter stops.

[[sdk::DoorTracker]] reports the door an actor walks into. Reset it after every load, then check it after moving:

```cpp
#include "game_scene.hpp"
#include "door_tracker.hpp"

sdk::GameScene game;
sdk::DoorTracker doors(game.world);
const sdk::CollisionMask door_mask = sdk::collision_bit(1);

void on_scene_loaded() {
  doors.reset("player", door_mask);
}

void init() {
  blit::set_screen_mode(blit::ScreenMode::hires);
  game.open(on_scene_loaded);
}

void check_doors() {
  const sdk::Door *door = doors.entered();
  if (door != nullptr) {
    game.travel(door->scene, "player", door->arrival);
  }
}
```

An actor that arrives inside a door does not trigger it until it leaves and walks in again. A door with an empty `scene` or `arrival` is ignored. `travel()` loads the destination scene and moves the entity with the same name (`player`) there to the arrival entity's position.

## Tile properties

A tileset names its properties and lists the tiles that have them. Tile numbers are one-based cells of the tileset image:

```json
{
  "image": "assets/garden.png",
  "tile_size": 16,
  "properties": ["solid", "water"],
  "tiles": {
    "3": {"solid": true},
    "9": {"water": true}
  }
}
```

Test a map cell with `GameScene::tile_has_property(cell, "solid")`. It is true when the tile on any layer of that cell has the property. For `solid`, the map's `.map.json` can override single cells with `solid_overrides`; the editor's **Solid**, **Walkable** and **Inherit** paint modes write them (see [Solidity](../editor/scene-viewport.md#solidity)). Cells outside the map have no properties.

In loops that test many cells, look the property up once with `tile_property_bit(name)` and pass the bit to `tile_has_property(cell, bit)`. The bit stays valid until the next scene load.

## Moving on a grid

### Free movement against tiles

`GameScene::move_against_tiles(position, collider, delta)` moves a box by `delta`, first along x and then along y, and stops it at the first tile with the `solid` property (or another property you name). By default the map edges block too. The [[sdk::TileMoveResult]] says whether each axis was blocked.

### Step by step with GridWalker

[[sdk::GridWalker]] (in `grid_walker.hpp`) moves an actor one whole cell at a time, like a top-down adventure game. It takes `step_ms` milliseconds per step, never stops between cells, and walks into a connected neighbouring map at the map edge:

```cpp
#include "game_scene.hpp"
#include "grid_walker.hpp"

sdk::GameScene game;
sdk::GridWalker walker;

void on_scene_loaded() {
  walker.place(game, "player");
}

void init() {
  blit::set_screen_mode(blit::ScreenMode::hires);
  walker.step_ms = 180;
  walker.hold_until_released = true;
  game.open(on_scene_loaded);
}

void update(uint32_t time) {
  sdk::GameSceneUpdate frame = game.update(time);
  if (frame.paused || frame.consumed) {
    return;
  }
  walker.update(game, "player", blit::held_direction());
  sdk::Sprite *sprite = game.world.get<sdk::Sprite>(game.world.find("player"));
  if (sprite != nullptr) {
    sdk::set_walk_clip(*sprite, walker.state);
  }
}
```

- `place()` snaps the actor to the cell under its collider. Call it after every load.
- `cell_size` sets a walk cell wider than one map cell (a multiple of the cell width); a walk cell is blocked when any tile inside it is solid. On a map with non-square cells, such as 16 x 8 px tiles, each axis steps by its own size: [[sdk::GameScene::walk_cell_size]] gives the walk cell and [[sdk::GameScene::walk_cells]] the bounds.
- `hold_until_released` ignores a held direction after `place()` until it is released, so an actor that arrives next to a door does not walk straight back through it.
- `state.facing` and `state.moving` tell you which way the actor faces and whether it is between cells. `sdk::set_walk_clip()` sets the sprite clip to `left`, `right`, `up` or `down` while moving and `left_idle`, `right_idle`, `up_idle` or `down_idle` while standing.
- While a step heads into a connected map, each update reports the time left to `GameScene::seam_ahead()`, and the crossing itself reaches the scene's seam hooks ([[sdk::GameScene::SeamHooks]]). A 3D game uses them through [[sdk::GameScene3D::attach]]; see [3D reprojection](../start/3d-reprojection.md#seams-doors-and-cuts).

For lower-level control, `GameScene::grid_step()` and `sdk::grid_step()` (in `grid_step.hpp`) do the same stepping without the map crossing.

### Finding a route

[[sdk::GridNavigation]] finds the shortest four-direction route between two cells. Size it after each load and pass it to `GameScene::find_route()`:

```cpp
#include "game_scene.hpp"
#include "grid_navigation.hpp"

sdk::GameScene game;
sdk::GridNavigation navigation;

void on_scene_loaded() {
  blit::Size cells = game.map_cells();
  navigation.resize(cells.w, cells.h);
}

int steps_to_fountain() {
  const sdk::Transform2D *player = game.position("player");
  const sdk::Transform2D *fountain = game.position("fountain");
  if (!player || !fountain) {
    return -1;
  }
  const std::vector<blit::Point> &route = game.find_route(navigation, game.cell_at(*player), game.cell_at(*fountain));
  if (route.empty()) {
    return -1; // no way through
  }
  return int(route.size()) - 1;
}
```

The route includes the start and goal cells and avoids cells with the `solid` property. It belongs to `navigation` and is replaced by the next search.

## Input actions

[[sdk::InputActions]] maps named actions such as `jump` to buttons, keys and controller buttons from a data file. See [Input actions](../start/input-actions.md) for the file format and examples.
