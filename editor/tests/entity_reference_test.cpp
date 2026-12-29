#include "../entity_reference.hpp"
#include "check.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
  using State = editor::EntityReference::State;

  void garden(sdk::SceneDocument &scene) {
    sdk::SceneError error{};
    CHECK(sdk::read_scene(scene,
      "scene 1 Garden\nprefab crate\nentity player\nentity camera\n  Camera2D clamp_to_map=true\n",
      "garden.scene", {}, error));
  }

  uint32_t object(const sdk::SceneDocument &scene, std::string_view key) {
    const auto index = scene.find_object(key, false);
    CHECK(index != sdk::scene_end);
    return index;
  }

  void field(const sdk::SceneDocument &scene, uint16_t &component, uint8_t &member) {
    component = scene.type_id("Camera2D");
    CHECK(component != UINT16_MAX);
    const auto *follow = sdk::find_field(*scene.type(component), "follow");
    CHECK(follow && follow->type == sdk::FieldType::Entity);
    member = static_cast<uint8_t>(follow - scene.type(component)->fields);
  }

  std::string text(const sdk::SceneDocument &scene) {
    std::string out(4096, '\0');
    const int size = sdk::write_scene(scene, out.data(), static_cast<int>(out.size()));
    CHECK(size > 0 && size < static_cast<int>(out.size()));
    out.resize(static_cast<size_t>(size));
    return out;
  }

  void values_resolve_only_to_placed_entities() {
    sdk::SceneDocument scene({});
    garden(scene);
    const auto player = editor::resolve_entity_reference(scene, "@player");
    CHECK(player.state == State::Placed && player.object == object(scene, "player") && player.key == "player");
    CHECK(editor::resolve_entity_reference(scene, "").state == State::None);
    CHECK(editor::resolve_entity_reference(scene, "null").state == State::None);
    // Prefabs are never reference targets, and the parser needs the '@'.
    const auto prefab = editor::resolve_entity_reference(scene, "@crate");
    CHECK(prefab.state == State::Missing && prefab.object == sdk::scene_end && prefab.key == "crate");
    CHECK(editor::resolve_entity_reference(scene, "@ghost").state == State::Missing);
    CHECK(editor::resolve_entity_reference(scene, "player").state == State::Missing);
  }

  void picked_values_save_as_parser_syntax_and_clear_to_null() {
    sdk::SceneDocument scene({});
    garden(scene);
    uint16_t component;
    uint8_t member;
    field(scene, component, member);
    sdk::SceneError error{};
    const auto camera = object(scene, "camera");
    const auto reference = editor::entity_reference_value("player");
    std::string_view value = reference;
    CHECK(scene.edit_field(camera, component, member, &value, error));
    const auto saved = text(scene);
    CHECK(saved.find("Camera2D clamp_to_map=true follow=@player") != std::string::npos);

    sdk::SceneDocument reopened({});
    CHECK(sdk::read_scene(reopened, saved, "garden.scene", {}, error));
    CHECK(editor::resolve_entity_reference(reopened, "@player").object == object(reopened, "player"));

    value = editor::null_entity_reference;
    CHECK(scene.edit_field(camera, component, member, &value, error));
    CHECK(text(scene).find("follow=null") != std::string::npos);
  }
}

int main() {
  values_resolve_only_to_placed_entities();
  picked_values_save_as_parser_syntax_and_clear_to_null();
  std::puts("Entity reference picker value tests passed");
  return EXIT_SUCCESS;
}
