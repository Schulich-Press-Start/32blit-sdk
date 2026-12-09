// The library must not allocate while a game is running: the handheld has no
// room for fragmentation and no tolerance for a malloc inside a frame. This
// counts allocations around the calls under test, which catches the usual way
// that rule gets broken, someone reaching for std::string or std::vector.
//
// A program of its own, with no GoogleTest. Replacing global operator new and
// delete in a binary means every allocation in it must go through the pair
// below; GoogleTest allocates through variants it is not worth replacing
// (std::get_temporary_buffer uses nothrow new), and the mismatch shows up
// under AddressSanitizer as alloc-dealloc-mismatch.
#include <cstdio>
#include <cstdlib>
#include <new>

#include "actions.hpp"
#include "overlap_tracker.hpp"
#include "registry.hpp"
#include "scene.hpp"
#include "tile_movement.hpp"
#include "terrain_tiles.hpp"
#include "world.hpp"
#include "tileset_descriptor.hpp"
#include "../../../32blit/types/map.hpp"

namespace {
  int allocations = 0;

  void *counted(size_t size) {
    allocations++;
    void *memory = malloc(size ? size : 1);

    if(!memory)
      abort();

    return memory;
  }
}

void *operator new(size_t size) { return counted(size); }
void *operator new[](size_t size) { return counted(size); }
void *operator new(size_t size, const std::nothrow_t &) noexcept { return counted(size); }
void *operator new[](size_t size, const std::nothrow_t &) noexcept { return counted(size); }

void operator delete(void *memory) noexcept { free(memory); }
void operator delete[](void *memory) noexcept { free(memory); }
void operator delete(void *memory, size_t) noexcept { free(memory); }
void operator delete[](void *memory, size_t) noexcept { free(memory); }
void operator delete(void *memory, const std::nothrow_t &) noexcept { free(memory); }
void operator delete[](void *memory, const std::nothrow_t &) noexcept { free(memory); }

namespace {
  bool read_scene_fixture(void *, std::string_view path, std::string_view &text) {
    if(path != "level.scene") return false;
    text = "scene 1 Level\nprefab enemy\n  Transform2D rotation=5\nentity pilot\n  Transform2D x=9\n";
    return true;
  }
}

int main() {
  char text[sdk::max_value_text];
  char name[sdk::string_field_size] = {};
  float number = 0.0f;
  sdk::World world(8);
  sdk::ComponentPool<sdk::Name> names(world, 4);
  sdk::ComponentPool<sdk::Transform2D> positions(world, 4);
  sdk::ComponentPool<sdk::BoxCollider2D> boxes(world, 4);
  sdk::OverlapTracker contacts(world);
  const sdk::SceneLimits scene_limits{8, 8, 16, 2};
  sdk::SceneRuntime scenes(world, scene_limits, {nullptr, read_scene_fixture});
  sdk::SceneDocument scratch(scene_limits);
  sdk::Entity bindings[8];
  std::array<sdk::TerrainSet, 3> terrain_sets;
  terrain_sets[0].kind = sdk::TerrainKind::Corner;
  terrain_sets[1].kind = sdk::TerrainKind::Edge;
  terrain_sets[2].kind = sdk::TerrainKind::Mixed;
  for(auto &set : terrain_sets) {
    set.colors.push_back({"Ground", "#aa6633", 1});
    const unsigned combinations = set.kind == sdk::TerrainKind::Mixed ? 256 : 16;
    for(unsigned mask = 1; mask < combinations; ++mask) {
      sdk::TerrainTile tile{static_cast<uint8_t>(mask), {}};
      unsigned bit = 0;
      for(unsigned slot = 0; slot < 8; ++slot)
        if(sdk::terrain_slot_active(set.kind, slot)) tile.colors[slot] = (mask >> bit++) & 1u;
      set.tiles.push_back(tile);
    }
  }
  sdk::TerrainSet missing_terrain;
  missing_terrain.colors.push_back({"Ground", "#aa6633", 0});
  blit::Map native_map({});
  native_map.infinite = true;
  native_map.projection.kind = blit::MapProjectionKind::Hexagonal;
  native_map.projection.cell_width = 30; native_map.projection.cell_height = 18;
  native_map.projection.hex_side_length = 8;
  native_map.add_layer("tiles", {});
  auto &native_layer = native_map.layers.at("tiles");
  native_layer.chunks = {{{-2,-1,2,1}, {300,70000}, {1,8}}};
  native_layer.prepare_draw_order();
  const std::vector<sdk::TileAnimation> tile_animations{{"pulse",300,{{70000,13},{300,11}}}};

  const int before = allocations;

  // lookup
  auto component = sdk::find_component("Transform2D");
  if(!component) return 1;
  sdk::component_by_id(0);
  sdk::component_count();
  sdk::field_type_name(sdk::FieldType::Float);

  // values, including a rejected one
  sdk::parse_value(sdk::FieldType::Float, "not-a-float", &number);
  sdk::parse_value(sdk::FieldType::Float, "1.5", &number);
  sdk::format_value(sdk::FieldType::Float, &number, text, sizeof(text));
  sdk::parse_value(sdk::FieldType::String, "player", name);
  sdk::format_value(sdk::FieldType::String, name, text, sizeof(text));

  for(int tick = 0; tick < 1000; ++tick) {
    auto entity = world.create("player");
    sdk::Action action;
    sdk::Result result;
    if(!sdk::parse_console("add player.Transform2D", action, result) || !sdk::apply(world, action).ok) return 2;
    if(!sdk::parse_console("set player.Transform2D.x 2", action, result) || !sdk::apply(world, action).ok) return 3;
    char printed[128];
    if(sdk::to_console(action, printed, sizeof(printed)) < 0 ||
       sdk::to_cpp(action, printed, sizeof(printed)) < 0 ||
       sdk::to_scene(action, printed, sizeof(printed)) < 0) return 6;
    int visited = 0;
    world.each<sdk::Name, sdk::Transform2D>([&](sdk::Entity match, const sdk::Name &, sdk::Transform2D &t) {
      if(match.index() == entity.index() && t.x == 2) ++visited;
    });
    if(visited != 1) return 5;
    if(!sdk::parse_console("remove player.Transform2D", action, result) || !sdk::apply(world, action).ok) return 4;
    if(!sdk::parse_console("destroy player", action, result) || !sdk::apply(world, action).ok || world.find("player")) return 4;
  }

  sdk::Transform2D mover{4, 4};
  const auto movement = sdk::move_against_tiles(mover, {}, blit::Vec2(72, 32), 6, 6, 16,
    [](blit::Point cell) { return cell.x == 3; });
  if(!movement.hit_x || movement.hit_y || movement.moved.x != 36 || movement.moved.y != 32) return 10;

  sdk::Action scene_action;
  sdk::Result scene_result;
  if(!sdk::parse_console("load_scene level.scene", scene_action, scene_result) ||
     !sdk::apply(world, scene_action, &scenes).ok) return 7;
  if(!sdk::parse_console("spawn enemy 300 100", scene_action, scene_result) ||
     !sdk::apply(world, scene_action, &scenes).ok) return 8;
  char snapshot[512];
  sdk::SceneError error;
  const int length = sdk::save_world(world, snapshot, sizeof(snapshot));
  if(length < 0 || !sdk::load_world(world, {snapshot, static_cast<size_t>(length)}, scratch,
                                    bindings, 8, error) || !world.find("pilot") || world.size() != 2) return 9;
  const auto actor = world.find("pilot"), other = world.create();
  world.add<sdk::BoxCollider2D>(actor);
  world.add<sdk::BoxCollider2D>(other)->category = 31;
  auto *position = world.add<sdk::Transform2D>(other);
  if(!position) return 11;
  const auto mask = sdk::collision_bit(31);
  for(int tick = 0; tick < 1000; ++tick) {
    position->x = 10;
    const auto &events = contacts.update(actor, mask);
    if(events.size() != 1 || events[0].phase != sdk::OverlapPhase::Enter) return 11;
    contacts.update(actor);
    position->x = 30;
    const auto hit = sdk::sweep_entities(world, {9, 0, 17, 8}, blit::Vec2(26, 0), mask, actor);
    if(hit.entity.index() != other.index() || hit.contact.fraction != 0.5) return 12;
    contacts.update(actor);
  }
  contacts.reset();

  // Every kind plans successful transitions and erase dabs without allocating.
  // Rejected plans also cannot allocate (including actionable error strings).
  for(const auto &set : terrain_sets) {
    for(int dab = 0; dab < 1000; ++dab) {
      std::array<blit::TileRef, 9> tiles{};
      std::array<sdk::TerrainPaintChange, 9> changes{};
      size_t count = 0;
      const char *error = nullptr;
      if(!sdk::plan_terrain_paint(set, tiles.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error) ||
         count != (set.kind == sdk::TerrainKind::Edge ? 5u : 9u)) return 13;
      for(size_t index = 0; index < count; ++index) tiles[changes[index].cell] = changes[index].tile;
      if(!sdk::plan_terrain_paint(set, tiles.data(), nullptr, 3, 3, 1, 1, 0, changes, count, error)) return 14;
      for(size_t index = 0; index < count; ++index) tiles[changes[index].cell] = changes[index].tile;
      for(const auto tile : tiles) if(tile) return 14;
      if(sdk::plan_terrain_paint(missing_terrain, tiles.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error) ||
         count || !error) return 15;
      tiles[8] = 255;
      if(sdk::plan_terrain_paint(terrain_sets[0], tiles.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error) ||
         count || !error) return 16;
      tiles[8] = 0;
      std::array<uint8_t, 9> transforms{};
      transforms[4] = 1;
      if(sdk::plan_terrain_paint(set, tiles.data(), transforms.data(), 3, 3, 1, 1, 1, changes, count, error) ||
         count || !error) return 17;
    }
  }

  for(int tick = 0; tick < 1000; ++tick) {
    const auto frames = sdk::tile_animation_frames(tile_animations, uint64_t(tick));
    if(frames[300] != (tick % 24 < 13 ? 70000u : 300u)) return 18;
    int drawn = 0;
    const auto reach = blit::map_art_overhang({4,8.0/3.0},{0.25,-0.5},{4,4});
    native_layer.for_each_visible_tile({-200.25,-100.5,400,200}, reach,
      [&](blit::Point, blit::TileRef, uint8_t, blit::Rect) { ++drawn; });
    if(drawn != 2 || native_map.cell_at({-30,-4}) != blit::Point(-2,-1)) return 19;
    const auto pivot = blit::map_art_pivot({40,40},{30,18},{0.5,1},{0.25,-0.5});
    const auto position = blit::map_tile_position(native_map.projection,{-2,-1},{30,18},{0.25,-0.5},{40,40});
    const auto quad = blit::map_art_quad(position,pivot,{30,18},uint8_t(tick & 15),true,0,0.25);
    if(!std::isfinite(quad[0].x)) return 20;
    int texture_pixels = 0;
    blit::for_each_map_texture_pixel({1,1},{-0.5,-0.5},{0,0,64,64},{0,0,8,8},{},0.125,true,true,
      [&](blit::Point,blit::Point sample) { if(sample == blit::Point(0,0)) ++texture_pixels; });
    if(texture_pixels != 64) return 21;
  }

  const int allocated = allocations - before;

  if(allocated) {
    printf("FAILED: %d allocation(s) during runtime World operations\n", allocated);
    return 1;
  }

  printf("PASSED: no allocations during runtime World operations\n");
  return 0;
}
