#include <gtest/gtest.h>
#include "actions.hpp"
#include "world.hpp"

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
