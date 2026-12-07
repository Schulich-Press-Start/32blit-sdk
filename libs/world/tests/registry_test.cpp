// Component registry: registration, lookup, and the field data SDK_COMPONENT
// records. The registry fills before main(), so these tests read what the
// registrars below produced.
#include <gtest/gtest.h>

#include "registry.hpp"
#include "actions.hpp"
#include "world.hpp"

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

TEST(Registry, FindsComponentByName) {
  auto transform = sdk::find_component("Transform2D");

  ASSERT_NE(transform, nullptr);
  EXPECT_STREQ(transform->name, "Transform2D");
  EXPECT_EQ(transform->size, sizeof(sdk::Transform2D));
  EXPECT_EQ(transform->field_count, 3);
}

TEST(Registry, UnknownNameIsNotFound) {
  EXPECT_EQ(sdk::find_component("Nonexistent"), nullptr);
  EXPECT_EQ(sdk::find_component(nullptr), nullptr);
  EXPECT_EQ(sdk::find_component("transform"), nullptr);  // lookup is case-sensitive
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
}

TEST(Registry, OffsetsReachTheRightMember) {
  sdk::Transform2D t{1.0f, 2.0f, 3.0f};
  auto rotation = sdk::find_field(*sdk::component_info<sdk::Transform2D>(), "rotation");
  ASSERT_NE(rotation, nullptr);

  // what a tool does: walk to the field with only the registry to go on
  auto value = *reinterpret_cast<const float *>(reinterpret_cast<const char *>(&t) + rotation->offset);
  EXPECT_FLOAT_EQ(value, 3.0f);
}

TEST(Registry, HandlesStringFields) {
  auto name = sdk::find_component("Name");
  ASSERT_NE(name, nullptr);
  EXPECT_EQ(name->field_count, 1);
  EXPECT_EQ(name->fields[0].type, sdk::FieldType::String);
  EXPECT_EQ(name->size, sdk::string_field_size);
}

TEST(Registry, SpriteAssetIsAPathButClipRemainsAString) {
  const auto *sprite = sdk::component_info<sdk::Sprite>();
  ASSERT_NE(sprite, nullptr);
  const auto *asset = sdk::find_field(*sprite, "asset");
  const auto *clip = sdk::find_field(*sprite, "clip");
  ASSERT_NE(asset, nullptr);
  ASSERT_NE(clip, nullptr);
  EXPECT_EQ(asset->type, sdk::FieldType::Path);
  EXPECT_EQ(clip->type, sdk::FieldType::String);
  EXPECT_EQ(asset->offset, offsetof(sdk::Sprite, asset));
  EXPECT_EQ(clip->offset, offsetof(sdk::Sprite, clip));
  EXPECT_EQ(sizeof(sdk::Sprite::asset), sdk::path_field_size);
  EXPECT_EQ(sizeof(sdk::Sprite::clip), sdk::string_field_size);
}

TEST(Registry, SpriteLayerIsSignedAndDefaultsToZero) {
  const auto *sprite = sdk::component_info<sdk::Sprite>();
  ASSERT_NE(sprite, nullptr);
  const auto *layer = sdk::find_field(*sprite, "layer");
  ASSERT_NE(layer, nullptr);
  EXPECT_EQ(layer->type, sdk::FieldType::Int32);
  EXPECT_EQ(layer->offset, offsetof(sdk::Sprite, layer));
  EXPECT_EQ(sdk::Sprite{}.layer, 0);
}

TEST(Registry, SpriteBottomClipIsAnEditableFloat) {
  sdk::World world(1);
  sdk::ComponentPool<sdk::Name> names(world, 1);
  sdk::ComponentPool<sdk::Sprite> sprites(world, 1);
  auto *value = world.add<sdk::Sprite>(world.create("actor"));
  ASSERT_NE(value, nullptr);
  EXPECT_EQ(value->clip_bottom, 0);
  sdk::Action action;
  sdk::Result result;
  ASSERT_TRUE(sdk::parse_console("set actor.Sprite.clip_bottom 0.25", action, result));
  const auto applied = sdk::apply(world, action);
  ASSERT_TRUE(applied.ok) << applied.message;
  EXPECT_EQ(value->clip_bottom, 0.25f);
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
