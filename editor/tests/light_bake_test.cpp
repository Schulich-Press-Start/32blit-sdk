#include "../light_bake.hpp"
#include "../../libs/game_scene/day_cycle_3d.hpp"
#include "check.hpp"

#include <algorithm>
#include <cstdio>

namespace {
  void load(sdk::SceneDocument &scene, const std::string &body) {
    sdk::SceneError error{};
    CHECK(sdk::read_scene(scene, "scene 1 Bake\n" + body, "bake.scene", {}, error));
  }

  const editor::LightBakeItem *item(const std::vector<editor::LightBakeItem> &items, std::string_view key) {
    const auto found = std::find_if(items.begin(), items.end(), [&](const auto &entry) { return entry.key == key; });
    return found == items.end() ? nullptr : &*found;
  }

  bool refused(const std::vector<editor::LightBakeItem> &items, std::string_view key, std::string_view word) {
    const auto *found = item(items, key);
    return found && found->reason.find(word) != std::string::npos;
  }

  bool offered(const std::vector<editor::LightBakeItem> &items, std::string_view key) {
    const auto *found = item(items, key);
    return found && found->reason.empty();
  }

  void only_lit_still_meshes_are_offered() {
    sdk::SceneDocument scene({});
    load(scene,
      "prefab glow\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json lighting=0\n"
      "entity floor\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n"
      "entity wall\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n  RigidBody3D mode=0\n"
      "entity sign : glow\n"
      "entity lit_sign : glow\n  MeshRenderer3D lighting=1\n"
      "entity water\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n  UvScroll3D\n"
      "entity ball\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n  RigidBody3D\n"
      "entity paused\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json\n  Motion3D enabled=false\n"
      "entity gun\n  Transform3D\n  MeshRenderer3D mesh=a.mesh.json held_in_front=true\n"
      "entity empty\n  Transform3D\n  MeshRenderer3D\n");
    const auto plan = editor::plan_light_bake(scene);
    CHECK(offered(plan.meshes, "floor") && offered(plan.meshes, "wall") && offered(plan.meshes, "lit_sign") && offered(plan.meshes, "paused"));
    CHECK(refused(plan.meshes, "sign", "Unlit") && refused(plan.meshes, "water", "scrolls") && refused(plan.meshes, "ball", "RigidBody3D") && refused(plan.meshes, "gun", "held"));
    CHECK(!item(plan.meshes, "empty"));
  }

  void a_moving_parent_moves_meshes_and_lights() {
    sdk::SceneDocument scene({});
    load(scene,
      "entity lift\n  Transform3D\n  Motion3D velocity_y=1\n"
      "entity crate\n  Transform3D\n  Parent3D parent=@lift\n  MeshRenderer3D mesh=a.mesh.json\n"
      "entity lamp\n  Transform3D\n  Parent3D parent=@lift\n  Light3D kind=1\n"
      "entity sun\n  Transform3D\n  Light3D\n"
      "entity off\n  Transform3D\n  Light3D enabled=false\n"
      "entity torch\n  Transform3D\n  Light3D kind=2\n");
    const auto plan = editor::plan_light_bake(scene);
    CHECK(refused(plan.meshes, "crate", "lift") && refused(plan.lights, "lamp", "lift"));
    CHECK(offered(plan.lights, "sun") && !item(plan.lights, "off") && !item(plan.lights, "torch"));
  }

  void the_sky_sets_the_light_that_is_baked() {
    const auto planned = [](const char *sky) {
      sdk::SceneDocument scene({});
      load(scene, std::string("entity sun\n  Transform3D\n  Light3D intensity=2\nentity sky\n  Sky3D ") + sky + "\n");
      return editor::plan_light_bake(scene).sky;
    };
    CHECK(!planned("drive_light=false") && !planned("enabled=false"));
    const auto night = planned("time=23 clouds=0.9 sunset_yaw=40"), noon = planned("time=12 clouds=0");
    CHECK(night && noon);
    auto day = sdk::day_state3d(23, 40);
    sdk::set_clouds3d(day, .9f);
    CHECK(night->strength == day.light_strength && night->ambient == day.ambient);
    CHECK(night->direction[0] == day.light_direction.x && night->direction[1] == day.light_direction.y && night->direction[2] == day.light_direction.z);
    CHECK(night->color[0] == day.light_color.r && night->color[2] == day.light_color.b);
    CHECK(night->strength < noon->strength * .5f && night->ambient < noon->ambient);
    // A sky without values of its own has the component's.
    auto usual = sdk::day_state3d(10, 0);
    sdk::set_clouds3d(usual, .35f);
    CHECK(planned("")->strength == usual.light_strength);

    editor::LightBakeOptions options;
    options.scene = "scenes/a.scene";
    options.entities = {"floor"};
    CHECK(editor::light_bake_arguments(options, "root", true).back() == "--dry-run");
    options.sky = editor::LightBakeSky{{0, -1, -.00001f}, {80, 120, 200}, .5f, .25f};
    const auto arguments = editor::light_bake_arguments(options, "root", false);
    const auto at = std::find(arguments.begin(), arguments.end(), "--sky-light");
    const std::vector<std::string> wanted{"0.000000", "-1.000000", "-0.000010", "80", "120", "200", "0.500000", "0.250000"};
    CHECK(at != arguments.end() && std::vector<std::string>(at + 1, arguments.end()) == wanted);
  }

  void a_running_day_is_warned_about() {
    for(const bool runs : {false, true}) {
      sdk::SceneDocument scene({});
      load(scene, std::string("entity sky\n  Sky3D day_seconds=") + (runs ? "120" : "0") + "\n");
      CHECK(editor::plan_light_bake(scene).warning.empty() != runs);
    }
  }

  void a_bake_that_is_too_large_offers_the_detail_that_fits() {
    const auto result = editor::light_bake_result(
      "blit: the baked textures need 2048 KiB, above the 1024 KiB budget; --density 0.5 --min-density 4 needs 512 KiB\r\n", 1, true);
    CHECK(!result.ok && result.fitting_detail == 0.5f);
    CHECK(result.message == "The baked textures need 2048 KiB, above the 1024 KiB budget.");
  }

  void success_reports_the_texture_memory() {
    const auto result = editor::light_bake_result(
      "assets/baked/a_0.png: 64x64, 8 KiB\nscenes/a_baked.scene: 1 entities, 1 lights, 1 patches\ntexture memory: 8 KiB of 1024 KiB\n", 0, false);
    CHECK(result.ok && result.message == "8 KiB of 1024 KiB");
  }

  void missing_python_packages_say_what_to_install() {
    const auto result = editor::light_bake_result("Traceback\nModuleNotFoundError: No module named 'numpy'\n", 1, true);
    CHECK(!result.ok && result.message.find("pip install") != std::string::npos);
  }
}

int main() {
  only_lit_still_meshes_are_offered();
  a_running_day_is_warned_about();
  the_sky_sets_the_light_that_is_baked();
  a_moving_parent_moves_meshes_and_lights();
  a_bake_that_is_too_large_offers_the_detail_that_fits();
  success_reports_the_texture_memory();
  missing_python_packages_say_what_to_install();
  std::puts("Light bake tests passed");
  return EXIT_SUCCESS;
}
