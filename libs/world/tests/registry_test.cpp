// Component registry: registration, lookup, and the field data SDK_COMPONENT
// records. The registry fills before main(), so these tests read what the
// registrars below produced.
#include <gtest/gtest.h>

#include "registry.hpp"
#include "actions.hpp"
#include "world.hpp"

#include <string>

// A uint32-backed enum with named choices, to check that the registry exposes them.
enum class TestDrawMode : uint32_t { Smooth = 0, Flat = 3 };
namespace sdk::detail {
  template<> struct field_choices_of<TestDrawMode> {
    inline static constexpr FieldChoice values[] = {{0, "Smooth"}, {3, "Flat"}};
    static constexpr uint8_t count = 2;
  };
}
namespace {
  struct DrawSettings { TestDrawMode mode = TestDrawMode::Smooth; uint32_t neighbour = 42; };
  SDK_COMPONENT(DrawSettings, mode, neighbour);
}

namespace {

  struct Health {
    int32_t current, max;
    bool invulnerable;
  };
  SDK_COMPONENT(Health, current, max, invulnerable);

  // the most fields SDK_COMPONENT accepts, to cover the end of its expansion
  struct Wide {
    uint32_t f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18;
  };
  SDK_COMPONENT(Wide, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18);

}

// Game code often has `using namespace sdk;`; its components are still not built-ins.
namespace game_code {
  using namespace sdk;
  struct Score { int32_t points; };
  SDK_COMPONENT(Score, points);
}

// A second component with an existing name, as a game that kept its own Door would have.
namespace clash {
  struct Health { int32_t hp; };
  SDK_COMPONENT(Health, hp);
}

TEST(Registry, SecondComponentWithAnExistingNameIsRefusedAndReported) {
  ASSERT_NE(sdk::duplicate_component_name(), nullptr);
  EXPECT_STREQ(sdk::duplicate_component_name(), "Health");
  EXPECT_EQ(sdk::component_info<clash::Health>(), nullptr);
  const auto *health = sdk::find_component("Health");
  ASSERT_NE(health, nullptr);
  EXPECT_EQ(health->field_count, 3);
  uint16_t named_health = 0;
  for(uint16_t id = 0; id < sdk::component_count(); ++id)
    if(std::string_view(sdk::component_by_id(id)->name) == "Health") ++named_health;
  EXPECT_EQ(named_health, 1);
}

TEST(Registry, OnlyComponentsDeclaredInNamespaceSdkAreBuiltIn) {
  for(const char *name : {"Name", "Transform2D", "BoxCollider2D", "Sprite", "Camera2D", "Door"}) {
    const auto *component = sdk::find_component(name);
    ASSERT_NE(component, nullptr) << name;
    EXPECT_TRUE(component->builtin) << name;
  }
  for(const char *name : {"Health", "DrawSettings", "Score"}) {
    const auto *component = sdk::find_component(name);
    ASSERT_NE(component, nullptr) << name;
    EXPECT_FALSE(component->builtin) << name;
  }
}

TEST(Registry, UnknownNameIsNotFound) {
  EXPECT_EQ(sdk::find_component("Nonexistent"), nullptr);
  EXPECT_EQ(sdk::find_component(nullptr), nullptr);
  // lookup is case-sensitive
  EXPECT_EQ(sdk::find_component("transform"), nullptr);
}

TEST(Registry, RecordsFieldNamesTypesAndOffsets) {
  auto transform = sdk::find_component("Transform2D");
  ASSERT_NE(transform, nullptr);

  auto y = sdk::find_field(*transform, "y");
  ASSERT_NE(y, nullptr);
  EXPECT_EQ(y->type, sdk::FieldType::Float);
  EXPECT_EQ(y->offset, offsetof(sdk::Transform2D, y));

  auto health = sdk::find_component("Health");
  ASSERT_NE(health, nullptr);
  auto current = sdk::find_field(*health, "current");
  auto invulnerable = sdk::find_field(*health, "invulnerable");
  ASSERT_NE(current, nullptr);
  ASSERT_NE(invulnerable, nullptr);
  EXPECT_EQ(current->type, sdk::FieldType::Int32);
  EXPECT_EQ(invulnerable->type, sdk::FieldType::Bool);
  EXPECT_EQ(invulnerable->offset, offsetof(Health, invulnerable));

  // what a tool does: walk to the field with only the registry to go on
  const sdk::Transform2D t{1.0f, 2.0f, 3.0f};
  auto rotation = sdk::find_field(*transform, "rotation");
  ASSERT_NE(rotation, nullptr);
  auto value = *reinterpret_cast<const float *>(reinterpret_cast<const char *>(&t) + rotation->offset);
  EXPECT_FLOAT_EQ(value, 3.0f);
}

TEST(Registry, BuiltInFieldsHaveTheirDocumentedTypes) {
  // Scene files and the inspector rely on these types: a Path is resolved
  // against the project, a String is not.
  struct Expected { const char *component, *field; sdk::FieldType type; };
  const Expected expected[] = {
    {"Name", "value", sdk::FieldType::String},
    {"Transform2D", "x", sdk::FieldType::Float},
    {"Sprite", "asset", sdk::FieldType::Path},
    {"Sprite", "clip", sdk::FieldType::String},
    {"Sprite", "layer", sdk::FieldType::Int32},
    {"Sprite", "clip_bottom", sdk::FieldType::Float},
  };
  for(const auto &row : expected) {
    SCOPED_TRACE(std::string(row.component) + "." + row.field);
    const auto *component = sdk::find_component(row.component);
    ASSERT_NE(component, nullptr);
    const auto *field = sdk::find_field(*component, row.field);
    ASSERT_NE(field, nullptr);
    EXPECT_EQ(field->type, row.type);
  }
}

TEST(Registry, ConsoleEditsTheEighteenthFieldWithoutChangingItsNeighbor) {
  sdk::World world(1);
  sdk::ComponentPool<sdk::Name> names(world, 1);
  sdk::ComponentPool<Wide> fields(world, 1);
  auto *value = world.add<Wide>(world.create("wide"));
  ASSERT_NE(value, nullptr);
  *value = {};
  value->f17 = 41;
  sdk::Action action;
  sdk::Result result;
  ASSERT_TRUE(sdk::parse_console("set wide.Wide.f18 99", action, result));
  const auto applied = sdk::apply(world, action);
  ASSERT_TRUE(applied.ok) << applied.message;
  EXPECT_EQ(value->f18, 99u);
  EXPECT_EQ(value->f17, 41u);
}

TEST(Registry, IdsAreUniqueAndLookUpTheSameComponent) {
  ASSERT_GE(sdk::component_count(), 4);

  for(uint16_t id = 0; id < sdk::component_count(); id++) {
    auto component = sdk::component_by_id(id);
    ASSERT_NE(component, nullptr);
    EXPECT_EQ(component->id, id);
    EXPECT_EQ(sdk::find_component(component->name), component);
  }

  EXPECT_EQ(sdk::component_by_id(sdk::component_count()), nullptr);
}

TEST(Registry, NumericConsoleValuesRoundTripThroughTypedEnumStorage) {
  sdk::World world(1);
  sdk::ComponentPool<sdk::Name> names(world, 1);
  sdk::ComponentPool<DrawSettings> settings(world, 1);
  const auto entity = world.create("mesh");
  auto *value = world.add<DrawSettings>(entity);
  ASSERT_NE(value, nullptr);
  sdk::Action action;
  sdk::Result result;
  ASSERT_TRUE(sdk::parse_console("set mesh.DrawSettings.mode 3", action, result));
  ASSERT_TRUE(sdk::apply(world, action).ok);
  EXPECT_EQ(value->mode, TestDrawMode::Flat);
  EXPECT_EQ(value->neighbour, 42u);
  const auto *field = sdk::find_field(*sdk::component_info<DrawSettings>(), "mode");
  ASSERT_NE(field, nullptr);
  char text[sdk::max_value_text];
  EXPECT_EQ(sdk::format_value(field->type, &value->mode, text, sizeof(text)), 1);
  EXPECT_STREQ(text, "3");
  EXPECT_EQ(field->choice_count, 2u);
  ASSERT_NE(field->choices, nullptr);
  EXPECT_STREQ(field->choices[1].name, "Flat");
  EXPECT_EQ(field->choices[1].value, 3u);
  EXPECT_FALSE(sdk::parse_value(field->type, "-1", &value->mode));
  EXPECT_EQ(value->mode, TestDrawMode::Flat);
}
