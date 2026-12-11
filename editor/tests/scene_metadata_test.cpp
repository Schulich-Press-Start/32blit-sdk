#include "../scene_metadata.hpp"
#include "check.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
  using Json = nlohmann::json;

  struct Metadata {
    Json registry;
    editor::SceneMetadataTypes types{};
    editor::SceneMetadataFields fields{};
    editor::SceneMetadataChoices choices;
    uint16_t count;
    explicit Metadata(Json source) : registry(std::move(source)),
      count(editor::read_scene_metadata(registry, types, fields, choices)) {}
    const sdk::ComponentInfo &type(std::string_view name) const {
      for(uint16_t i = 0; i < count; ++i) if(name == types[i].name) return types[i];
      editor::test::fail(__FILE__, __LINE__, "component metadata exists");
    }
  };

  Json custom_registry() {
    return {{"version", 1}, {"components", {{"RenderPolicy", {{"mode", "uint32"}, {"enabled", "bool"}}}}},
      {"choices", {{"RenderPolicy", {{"mode", Json::array({{{"value", 10}, {"name", "Low ## detail"}},
                                                           {{"value", 20}, {"name", "High ### detail"}},
                                                           {{"value", UINT32_MAX}, {"name", "Unlimited"}}})}}}}}};
  }

  const sdk::FieldInfo &field(const sdk::ComponentInfo &type, const char *name) {
    const auto *result = sdk::find_field(type, name);
    CHECK(result);
    return *result;
  }

  const char *value(const sdk::SceneDocument &document, std::string_view key,
                    std::string_view component, std::string_view name) {
    for(const auto &object : document.objects()) {
      if(key != object.key) continue;
      for(auto c = object.first_component; c != sdk::scene_end; c = document.component(c).next) {
        const auto &entry = document.component(c);
        const auto *type = document.type(entry.type);
        if(!type || component != type->name) continue;
        for(auto f = entry.first_field; f != sdk::scene_end; f = document.field(f).next) {
          const auto &member = document.field(f);
          if(name == type->fields[member.field].name) return member.value;
        }
      }
    }
    return nullptr;
  }

  struct SceneSource {
    std::string text;
    static bool read(void *context, std::string_view name, std::string_view &text) {
      if(name != "main.scene") return false;
      text = static_cast<SceneSource *>(context)->text;
      return true;
    }
  };

  void old_registries_gain_native_choices_and_accept_numeric_scene_options() {
    Metadata metadata({{"version", 1}, {"components", {{"MeshRenderer3D", {{"mesh", "path"},
      {"material", "path"}, {"visible", "bool"}}}}}});
    const auto &mesh = metadata.type("MeshRenderer3D");
    const auto &lighting = field(mesh, "lighting"), &mapping = field(mesh, "texture_mapping");
    CHECK(lighting.type == sdk::FieldType::UInt32 && mapping.type == sdk::FieldType::UInt32);
    CHECK(field(mesh, "double_sided").type == sdk::FieldType::Bool);
    const auto &filter = field(mesh, "filter");
    CHECK(filter.type == sdk::FieldType::UInt32);
    CHECK(std::string_view(editor::scene_field_choice(filter, 0)->name) == "Nearest");
    CHECK(std::string_view(editor::scene_field_choice(filter, 1)->name) == "PixelArt");
    CHECK(!editor::scene_field_choice(filter, 2));
    CHECK(std::string_view(editor::scene_field_choice(lighting, 0)->name) == "Unlit");
    CHECK(std::string_view(editor::scene_field_choice(lighting, 1)->name) == "Flat");
    CHECK(std::string_view(editor::scene_field_choice(lighting, 2)->name) == "Gouraud");
    CHECK(std::string_view(editor::scene_field_choice(mapping, 0)->name) == "Perspective");
    CHECK(std::string_view(editor::scene_field_choice(mapping, 1)->name) == "Affine");
    CHECK(!editor::scene_field_choice(lighting, 99));
    SceneSource source{"scene 1 Options\nprefab surface\n  MeshRenderer3D lighting=0 texture_mapping=1 double_sided=false filter=1\n"
                       "entity model : surface\n  MeshRenderer3D lighting=2 filter=0\n"};
    sdk::SceneDocument authored(editor::scene_authoring_limits(metadata.types.data(), metadata.count));
    sdk::SceneError error;
    CHECK(sdk::read_scene_authoring(authored, "main.scene", {&source, SceneSource::read}, error,
                                    metadata.types.data(), metadata.count));
    CHECK(std::string_view(value(authored, "surface", "MeshRenderer3D", "double_sided")) == "false");
    char output[2048];
    const int size = sdk::write_scene(authored, output, sizeof(output));
    CHECK(size > 0);
    sdk::SceneDocument runtime({});
    CHECK(sdk::read_scene(runtime, {output, static_cast<size_t>(size)}, "main.scene", {}, error));
    CHECK(std::string_view(value(runtime, "surface", "MeshRenderer3D", "lighting")) == "0");
    CHECK(std::string_view(value(runtime, "surface", "MeshRenderer3D", "texture_mapping")) == "1");
    CHECK(std::string_view(value(runtime, "model", "MeshRenderer3D", "lighting")) == "2");
    CHECK(std::string_view(value(runtime, "surface", "MeshRenderer3D", "filter")) == "1");
    CHECK(std::string_view(value(runtime, "model", "MeshRenderer3D", "filter")) == "0");
  }

  void imported_choice_labels_own_storage_and_history_keeps_numeric_values() {
    Metadata metadata(custom_registry());
    const auto &policy = metadata.type("RenderPolicy");
    const auto &mode = field(policy, "mode");
    CHECK(mode.type == sdk::FieldType::UInt32);
    CHECK(std::string_view(editor::scene_field_choice(mode, 10)->name) == "Low ## detail");
    CHECK(std::string_view(editor::scene_field_choice(mode, UINT32_MAX)->name) == "Unlimited");
    CHECK(!field(policy, "enabled").choice_count);
    SceneSource source{"scene 1 Choices\nprefab base\n  RenderPolicy mode=10 enabled=true\n"
                       "entity item : base\n  RenderPolicy mode=20\n"};
    sdk::SceneDocument authored(editor::scene_authoring_limits(metadata.types.data(), metadata.count));
    sdk::SceneError error;
    CHECK(sdk::read_scene_authoring(authored, "main.scene", {&source, SceneSource::read}, error,
                                    metadata.types.data(), metadata.count));
    const auto before = authored.snapshot_copy();
    CHECK(sdk::set_scene_field(authored, "item", "RenderPolicy", "mode", "4294967295", error));
    const auto after = authored.snapshot_copy();
    // Registry choice JSON can be replaced without dangling or changing displayed labels.
    metadata.registry["choices"] = {{"RenderPolicy", {{"mode", Json::array({{{"value", 10}, {"name", "replacement"}}})}}}};
    CHECK(std::string_view(editor::scene_field_choice(mode, 10)->name) == "Low ## detail");
    CHECK(std::string_view(editor::scene_field_choice(mode, 20)->name) == "High ### detail");
    authored.restore_from(*before);
    CHECK(std::string_view(value(authored, "item", "RenderPolicy", "mode")) == "20");
    authored.restore_from(*after);
    CHECK(std::string_view(value(authored, "item", "RenderPolicy", "mode")) == "4294967295");
    char output[2048];
    const int size = sdk::write_scene(authored, output, sizeof(output));
    CHECK(size > 0);
    source.text.assign(output, static_cast<size_t>(size));
    sdk::SceneDocument reopened(editor::scene_authoring_limits(metadata.types.data(), metadata.count));
    CHECK(sdk::read_scene_authoring(reopened, "main.scene", {&source, SceneSource::read}, error,
                                    metadata.types.data(), metadata.count));
    CHECK(std::string_view(value(reopened, "base", "RenderPolicy", "mode")) == "10");
    CHECK(std::string_view(value(reopened, "item", "RenderPolicy", "mode")) == "4294967295");
    // Choice metadata describes the UI, not a new restricted scene value format.
    CHECK(sdk::set_scene_field(reopened, "item", "RenderPolicy", "mode", "42", error));
    CHECK(std::string_view(value(reopened, "item", "RenderPolicy", "mode")) == "42");
  }

  void imported_builtin_choices_override_only_the_named_field() {
    auto registry = Json{{"version", 1}, {"components", Json::object()},
      {"choices", {{"MeshRenderer3D", {{"lighting", Json::array({{{"value", 0}, {"name", "No lighting"}},
                                                                    {{"value", 2}, {"name", "Smooth"}}})}}}}}};
    Metadata metadata(std::move(registry));
    const auto &mesh = metadata.type("MeshRenderer3D");
    const auto &lighting = field(mesh, "lighting"), &mapping = field(mesh, "texture_mapping");
    CHECK(std::string_view(editor::scene_field_choice(lighting, 2)->name) == "Smooth");
    CHECK(!editor::scene_field_choice(lighting, 1));
    CHECK(std::string_view(editor::scene_field_choice(mapping, 1)->name) == "Affine");
  }

  void malformed_choice_metadata_is_rejected_without_coercion() {
    for(const auto &invalid : Json::array({nullptr, false, Json::object(),
      Json::array({{{"value", -1}, {"name", "Negative"}}}),
      Json::array({{{"value", UINT64_MAX}, {"name", "Too large"}}}),
      Json::array({{{"value", 1.0}, {"name", "Fraction"}}}),
      Json::array({{{"value", "1"}, {"name", "Text"}}}),
      Json::array({{{"value", 1}, {"name", ""}}}),
      Json::array({{{"value", 1}, {"name", std::string("bad\0label", 9)}}}),
      Json::array({{{"value", 1}, {"name", "First"}}, {{"value", 1}, {"name", "Second"}}})})) {
      auto registry = custom_registry();
      registry["choices"]["RenderPolicy"]["mode"] = invalid;
      bool rejected = false;
      try { Metadata metadata(std::move(registry)); }
      catch(const std::runtime_error &) { rejected = true; }
      CHECK(rejected);
    }
    for(const auto &invalid : Json::array({false, Json::array(),
      Json{{"Unknown", {{"mode", Json::array()}}}},
      Json{{"RenderPolicy", {{"missing", Json::array()}}}},
      Json{{"RenderPolicy", {{"enabled", Json::array()}}}}})) {
      auto registry = custom_registry();
      registry["choices"] = invalid;
      bool rejected = false;
      try { Metadata metadata(std::move(registry)); }
      catch(const std::runtime_error &) { rejected = true; }
      CHECK(rejected);
    }
    auto registry = custom_registry();
    auto &choices = registry["choices"]["RenderPolicy"]["mode"];
    choices = Json::array();
    for(uint32_t i = 0; i < UINT8_MAX; ++i) choices.push_back({{"value", i}, {"name", "Choice " + std::to_string(i)}});
    Metadata maximum(registry);
    CHECK(std::string_view(editor::scene_field_choice(field(maximum.type("RenderPolicy"), "mode"), 254)->name) == "Choice 254");
    choices.push_back({{"value", 255}, {"name", "Too many"}});
    bool rejected = false;
    try { Metadata metadata(std::move(registry)); }
    catch(const std::runtime_error &) { rejected = true; }
    CHECK(rejected);
  }

  // The back-fill comes from the SDK registry itself, so a built-in can never be left out of it.
  void every_registered_builtin_and_field_reaches_an_old_registry() {
    Metadata metadata({{"version", 1}, {"components", {{"Camera3D", {{"fov", "float"}}}, {"RenderPolicy", {{"mode", "uint32"}}}}}});
    CHECK(sdk::find_component("Camera3D") && sdk::find_component("Transform2D"));
    for(uint16_t id = 0; id < sdk::component_count(); ++id) {
      const auto *native = sdk::component_by_id(id);
      if(!native->builtin) continue;
      const auto &type = metadata.type(native->name);
      CHECK(type.field_count == native->field_count);
      for(uint8_t i = 0; i < native->field_count; ++i)
        CHECK(field(type, native->fields[i].name).type == native->fields[i].type);
    }
    CHECK(field(metadata.type("Camera3D"), "near_plane").type == sdk::FieldType::Float);
    CHECK(field(metadata.type("Name"), "value").type == sdk::FieldType::String);
    CHECK(metadata.type("RenderPolicy").field_count == 1);
  }
}

int main() {
  old_registries_gain_native_choices_and_accept_numeric_scene_options();
  imported_choice_labels_own_storage_and_history_keeps_numeric_values();
  imported_builtin_choices_override_only_the_named_field();
  malformed_choice_metadata_is_rejected_without_coercion();
  every_registered_builtin_and_field_reaches_an_old_registry();
  std::puts("Scene metadata named choices and numeric persistence tests passed");
  return EXIT_SUCCESS;
}
