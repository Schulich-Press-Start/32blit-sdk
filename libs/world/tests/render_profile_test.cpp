#include "../render_profile.hpp"
#include <gtest/gtest.h>
#include <limits>

namespace {
  using Json = nlohmann::json;

  TEST(RenderProfile3D, EveryEditorChoiceRoundTripsAndDefaultRemovesSelection) {
    Json manifest{{"scene", "scenes/main.scene"}, {"unrelated", {{"nested", Json::array({1, "two", false})}}}};
    const auto unrelated = manifest;
    EXPECT_FALSE(sdk::read_render_profile3d(manifest).selected());
    for(const auto profile : sdk::render_profiles3d) {
      sdk::write_render_profile3d(manifest, profile);
      const auto parsed = sdk::read_render_profile3d(Json::parse(manifest.dump()));
      EXPECT_EQ(parsed.width, profile.width);
      EXPECT_EQ(parsed.height, profile.height);
      EXPECT_TRUE(parsed.selected());
      EXPECT_EQ(manifest["unrelated"], unrelated["unrelated"]);
      EXPECT_EQ(sdk::render_profile3d_key(parsed), std::to_string(profile.width) + "x" + std::to_string(profile.height));
    }
    sdk::write_render_profile3d(manifest, {});
    EXPECT_EQ(manifest, unrelated);
    EXPECT_FALSE(sdk::read_render_profile3d(manifest).selected());
  }

  TEST(RenderProfile3D, RejectsMalformedNumbersObjectsAndUnsupportedPairs) {
    for(const auto &value : Json::array({nullptr, false, 320, "320x240", Json::array({320, 240}),
        Json::object(), Json{{"width", 320}}, Json{{"height", 240}},
        Json{{"width", 320.0}, {"height", 240}}, Json{{"width", 320}, {"height", 240.0}},
        Json{{"width", "320"}, {"height", 240}}, Json{{"width", true}, {"height", 240}},
        Json{{"width", nullptr}, {"height", 240}}, Json{{"width", -320}, {"height", 240}},
        Json{{"width", 0}, {"height", 0}}, Json{{"width", 480}, {"height", 240}},
        Json{{"width", 640}, {"height", 272}}, Json{{"width", 65536}, {"height", 240}},
        Json{{"width", std::numeric_limits<uint64_t>::max()}, {"height", 240}}})) {
      EXPECT_THROW(sdk::read_render_profile3d(Json{{"render3d", value}}), std::runtime_error) << value;
    }
    for(const auto profile : {sdk::RenderProfile3D{0, 240}, sdk::RenderProfile3D{320, 0}, sdk::RenderProfile3D{480, 240}}) {
      Json manifest{{"keep", 1}};
      EXPECT_THROW(sdk::write_render_profile3d(manifest, profile), std::runtime_error);
      EXPECT_EQ(manifest, (Json{{"keep", 1}}));
    }
  }

  TEST(RenderProfile3D, KeepsFutureFieldsWhenChangingExplicitChoice) {
    nlohmann::ordered_json manifest = nlohmann::ordered_json::parse(
      R"({"name":"Workshop","render3d":{"width":320,"height":240,"future":{"enabled":true}},"platform":{"custom":7}})");
    const auto future = manifest["render3d"]["future"];
    sdk::write_render_profile3d(manifest, {480, 272});
    EXPECT_EQ(manifest["render3d"]["future"], future);
    EXPECT_EQ(manifest["platform"]["custom"], 7);
    EXPECT_EQ(sdk::read_render_profile3d(manifest).height, 272);
    EXPECT_EQ(manifest.begin().key(), "name");
  }

  TEST(RenderProfile3D, GuardBandRoundTripsAndRejectsOtherWidths) {
    Json manifest{{"keep", 1}};
    for(const auto columns : sdk::render_guard_bands3d) {
      sdk::write_render_profile3d(manifest, {320, 240, columns});
      EXPECT_EQ(sdk::read_render_profile3d(Json::parse(manifest.dump())).guard_band, columns);
      EXPECT_EQ(manifest["render3d"].contains("guard_band"), columns != 0);
    }
    for(const auto &band : Json::array({8, -16, "16", 16.0, nullptr}))
      EXPECT_THROW(sdk::read_render_profile3d(Json{{"render3d", {{"width", 320}, {"height", 240}, {"guard_band", band}}}}),
                   std::runtime_error) << band;
    const auto before = manifest;
    EXPECT_THROW(sdk::write_render_profile3d(manifest, {320, 240, 24}), std::runtime_error);
    EXPECT_EQ(manifest, before);
  }

  TEST(RenderProfile3D, OutputScaleRoundTripsWhereTheDoubledScreenIsSupported) {
    Json manifest{{"keep", 1}};
    for(const auto size : sdk::render_profiles3d) {
      const bool doubles = size.width <= 320;
      EXPECT_EQ(sdk::supported_render_output_scale3d(size, 2), doubles);
      sdk::write_render_profile3d(manifest, size);
      EXPECT_FALSE(manifest["render3d"].contains("output_scale"));
      EXPECT_EQ(sdk::read_render_profile3d(manifest).output_scale, 1);
      auto profile = size;
      profile.output_scale = 2;
      if(!doubles) {
        const auto before = manifest;
        EXPECT_THROW(sdk::write_render_profile3d(manifest, profile), std::runtime_error);
        EXPECT_EQ(manifest, before);
        continue;
      }
      sdk::write_render_profile3d(manifest, profile);
      EXPECT_EQ(sdk::read_render_profile3d(Json::parse(manifest.dump())).output_scale, 2);
    }
    EXPECT_EQ(sdk::render_profile3d_panel({320, 240, 16}), "320x240");
    EXPECT_EQ(sdk::render_profile3d_panel({320, 240, 16, 2}), "640x480");
    for(const auto &scale : Json::array({0, 3, -2, "2", 2.0, nullptr}))
      EXPECT_THROW(sdk::read_render_profile3d(Json{{"render3d", {{"width", 320}, {"height", 240}, {"output_scale", scale}}}}),
                   std::runtime_error) << scale;
  }
}
