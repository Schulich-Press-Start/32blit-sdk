#include "../entity_placement.hpp"
#include "../entity_placement_3d.hpp"
#include "check.hpp"

#include <cstdio>
#include <vector>

namespace {
  sdk::Camera3DValue looking(sdk::Vec3D from, sdk::Vec3D to) {
    sdk::Camera3DValue camera;
    camera.position = from;
    camera.target = to;
    return camera;
  }

  bool at(sdk::Vec3D point, float x, float y, float z) { return point.x == x && point.y == y && point.z == z; }

  void keys_are_valid_and_unique() {
    sdk::SceneDocument scene({});
    sdk::SceneError error{};
    CHECK(sdk::read_scene(scene, "scene 1 Keys\n", "keys.scene", {}, error));
    CHECK(editor::unique_entity_key(scene, "stone-wall") == "stone_wall");
    CHECK(scene.add_object("stone_wall", {}, false, error) && scene.add_object("stone_wall2", {}, false, error));
    CHECK(editor::unique_entity_key(scene, "stone-wall") == "stone_wall3");
    // A prefab has its own keys.
    CHECK(scene.add_object("crate", {}, true, error));
    CHECK(editor::unique_entity_key(scene, "crate") == "crate");
    const std::string longest(sdk::string_field_size - 1, 'a');
    CHECK(editor::unique_entity_key(scene, longest + "b") == longest);
    CHECK(scene.add_object(longest, {}, false, error));
    const auto next = editor::unique_entity_key(scene, longest);
    CHECK(next.size() == longest.size() && next.back() == '2');
  }

  void files_stand_on_the_ground_the_view_looks_at() {
    CHECK(at(editor::standing_point(looking({0, 2, 4}, {0, 1, 2}), .5f), 0, .5f, 0));
    CHECK(at(editor::standing_point(looking({1.23456f, 2, 4}, {1.23456f, 1, 2}), 0), 1.23f, 0, 0));
    // Looking up, at ground too far away, or from below it: the point the view orbits.
    CHECK(at(editor::standing_point(looking({0, 2, 4}, {0, 3, 2}), .5f), 0, 3, 2));
    CHECK(at(editor::standing_point(looking({0, 2, 4}, {0, 1.75f, 2}), .5f), 0, 1.75f, 2));
    CHECK(at(editor::standing_point(looking({0, -1, 4}, {0, -2, 2}), .5f), 0, -2, 2));
  }

  void a_mesh_rests_on_its_lowest_vertex() {
    struct Vertex { sdk::Vec3D position; };
    CHECK(editor::mesh_base_height(std::vector<Vertex>{{{0, -2, 0}}, {{0, 3, 0}}}) == 2);
    CHECK(editor::mesh_base_height(std::vector<Vertex>{{{0, 1, 0}}}) == -1);
  }

  void an_object_outside_or_too_close_is_not_seen_whole() {
    const auto camera = looking({0, 0, 10}, {0, 0, 0});
    CHECK(editor::seen_whole(camera, 1, {0, 0, 0}, 1));
    CHECK(!editor::seen_whole(camera, 1, {50, 0, 0}, 1));
    CHECK(!editor::seen_whole(camera, 1, {0, 0, 20}, 1));
    CHECK(!editor::seen_whole(camera, 1, {0, 0, 0}, 9));
    // A wide view sees further to the side.
    CHECK(editor::seen_whole(camera, 4, {12, 0, 0}, 1) && !editor::seen_whole(camera, 1, {12, 0, 0}, 1));
  }
}

int main() {
  keys_are_valid_and_unique();
  files_stand_on_the_ground_the_view_looks_at();
  a_mesh_rests_on_its_lowest_vertex();
  an_object_outside_or_too_close_is_not_seen_whole();
  std::puts("Entity placement tests passed");
  return EXIT_SUCCESS;
}
