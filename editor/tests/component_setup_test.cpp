#include "../component_setup.hpp"
#include "check.hpp"

#include <cstdio>
#include <fstream>
#include <string_view>

namespace {
  void load(sdk::SceneDocument &document, std::string_view body) {
    sdk::SceneError error{};
    const auto text = "scene 1 Setup\n" + std::string(body);
    CHECK(sdk::read_scene(document, text, "setup.scene", {}, error));
  }

  std::optional<editor::ComponentNeed> need(const sdk::SceneDocument &document, std::string_view key, const char *component) {
    return editor::component_need(document, document.find_object(key, false), component);
  }

  bool adds(const std::optional<editor::ComponentNeed> &found, std::string_view component) {
    return found && found->component && component == found->component;
  }

  bool asks(const std::optional<editor::ComponentNeed> &found, std::string_view word) {
    return found && !found->component && found->message.find(word) != std::string::npos;
  }

  void missing_companions_come_before_missing_values() {
    sdk::SceneDocument document({});
    load(document, "entity bot\n  Transform3D\n  Animator3D\nentity ball\n  Transform3D\n  RigidBody3D\n"
      "entity loose\n  RigidBody3D\n");
    CHECK(adds(need(document, "bot", "Animator3D"), "MeshRenderer3D"));
    CHECK(adds(need(document, "ball", "RigidBody3D"), "Collider3D"));
    CHECK(adds(need(document, "loose", "RigidBody3D"), "Transform3D"));
  }

  void a_prefab_may_leave_its_position_to_the_entity() {
    sdk::SceneDocument document({});
    load(document, "prefab slime\n  RigidBody3D\nentity one : slime\n");
    CHECK(adds(editor::component_need(document, document.find_object("slime", true), "RigidBody3D"), "Collider3D"));
    CHECK(adds(need(document, "one", "RigidBody3D"), "Transform3D"));
  }

  void required_files_are_asked_for_one_at_a_time() {
    sdk::SceneDocument document({});
    load(document,
      "entity none\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n  Animator3D\n"
      "entity half\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n  Animator3D skeleton=a.skel.json\n"
      "entity full\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n  Animator3D skeleton=a.skel.json animations=a.anim3d.json\n");
    CHECK(asks(need(document, "none", "Animator3D"), "skeleton"));
    CHECK(asks(need(document, "half", "Animator3D"), "animations"));
    CHECK(!need(document, "full", "Animator3D"));
  }

  void an_upper_body_clip_asks_for_its_bone() {
    sdk::SceneDocument document({});
    const std::string rig = "\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n  Animator3D skeleton=a.skel.json animations=a.anim3d.json";
    load(document, "entity plain" + rig + " upper_bone=spine\nentity half" + rig + " upper_clip=aim\n"
      "entity full" + rig + " upper_clip=aim upper_bone=spine\n");
    CHECK(!need(document, "plain", "Animator3D"));
    CHECK(asks(need(document, "half", "Animator3D"), "upper_bone"));
    CHECK(!need(document, "full", "Animator3D"));
  }

  void null_entity_references_count_as_missing() {
    sdk::SceneDocument document({});
    load(document, "entity one\nentity two\nentity link\n  Joint3D a=@one b=null\nentity done\n  Joint3D a=@one b=@two\n");
    CHECK(asks(need(document, "link", "Joint3D"), "body b"));
    CHECK(!need(document, "done", "Joint3D"));
  }

  void only_convex_colliders_need_a_mesh() {
    sdk::SceneDocument document({});
    load(document, "entity box\n  Transform3D\n  Collider3D\nentity hull\n  Transform3D\n  Collider3D shape=4\n"
      "entity rock\n  Transform3D\n  Collider3D shape=4 convex_mesh=rock.mesh.json\n");
    CHECK(!need(document, "box", "Collider3D"));
    CHECK(asks(need(document, "hull", "Collider3D"), "convex"));
    CHECK(!need(document, "rock", "Collider3D"));
  }

  void only_a_picture_reflection_needs_a_picture() {
    sdk::SceneDocument document({});
    load(document, "entity coin\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json reflection=3\n"
      "entity mirror\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json reflection=7\n"
      "entity hall\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json reflection=7 reflection_picture=hall.png\n");
    CHECK(!need(document, "coin", "MeshRenderer3D"));
    CHECK(asks(need(document, "mirror", "MeshRenderer3D"), "picture"));
    CHECK(!need(document, "hall", "MeshRenderer3D"));
  }

  void a_scene_with_the_sdks_3d_components_needs_3d() {
    const std::string flat = "entity hero\n  Transform2D\n  Sprite asset=a\n", deep = flat + "prefab crate\n  Transform3D\n";
    sdk::SceneDocument document({});
    load(document, flat);
    CHECK(!editor::uses_three_d(document));
    load(document, deep);
    CHECK(editor::uses_three_d(document));
    const editor::test::TemporaryFolder folder;
    const auto write = [&](const char *name, const std::string &text) { std::ofstream(folder.root / name) << text; };
    // A game may name its own component this way.
    write("flat.scene", "scene 1 Camera3D\n# Camera3D\n" + flat + "  Chess3D\n");
    write("deep.scene", "scene 1 Deep\n" + deep);
    CHECK(!editor::uses_three_d(folder.root, {"flat.scene", "missing.scene"}));
    CHECK(editor::uses_three_d(folder.root, {"flat.scene", "deep.scene"}));
  }

  void prefabs_supply_components_and_values() {
    sdk::SceneDocument document({});
    load(document, "prefab crate\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\nentity one : crate\n  MeshRenderer3D visible=false\n"
      "entity two : crate\n  MeshRenderer3D mesh=\"\"\n");
    CHECK(!need(document, "one", "MeshRenderer3D"));
    // A local blank hides the prefab's mesh.
    CHECK(asks(need(document, "two", "MeshRenderer3D"), "mesh"));
  }
}

int main() {
  missing_companions_come_before_missing_values();
  a_prefab_may_leave_its_position_to_the_entity();
  required_files_are_asked_for_one_at_a_time();
  an_upper_body_clip_asks_for_its_bone();
  null_entity_references_count_as_missing();
  only_convex_colliders_need_a_mesh();
  only_a_picture_reflection_needs_a_picture();
  prefabs_supply_components_and_values();
  a_scene_with_the_sdks_3d_components_needs_3d();
  std::puts("Component setup tests passed");
  return EXIT_SUCCESS;
}
