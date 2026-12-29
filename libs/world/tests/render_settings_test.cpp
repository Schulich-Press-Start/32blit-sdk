#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include "render_settings.hpp"

using Json = nlohmann::json;

TEST(RenderSettings, DefaultsAndExplicitModesAreIndependentOfResolution) {
  auto settings = sdk::read_render_settings(Json::object());
  EXPECT_EQ(settings.render_fps, 60u);
  EXPECT_FALSE(settings.motion_interpolation);
  for(const uint16_t fps : {1, 30, 60, 240}) {
    Json manifest = {{"scene", "scenes/start.scene"}, {"render3d", {{"width", 320}, {"height", 240}}}};
    sdk::write_render_settings(manifest, {fps, true});
    settings = sdk::read_render_settings(manifest);
    EXPECT_EQ(settings.render_fps, fps);
    EXPECT_TRUE(settings.motion_interpolation);
    EXPECT_EQ(manifest.at("scene"), "scenes/start.scene");
    EXPECT_EQ(manifest.at("render3d").at("width"), 320);
  }
}

TEST(RenderSettings, InvalidValuesDoNotSilentlyTruncateOrReset) {
  for(const auto &fps : {Json(-1), Json(0), Json(241), Json(UINT64_MAX), Json(60.5), Json("60"), Json(true), Json(nullptr)})
    EXPECT_THROW(sdk::read_render_settings(Json{{"render_fps", fps}}), std::runtime_error);
  for(const auto &interpolation : {Json(0), Json("true"), Json(nullptr)})
    EXPECT_THROW(sdk::read_render_settings(Json{{"motion_interpolation", interpolation}}), std::runtime_error);
  Json manifest = {{"scene", "scenes/start.scene"}, {"render_fps", 30}};
  const auto original = manifest;
  EXPECT_THROW(sdk::write_render_settings(manifest, {0, true}), std::runtime_error);
  EXPECT_EQ(manifest, original);
  EXPECT_THROW(sdk::write_render_settings(manifest, {241, true}), std::runtime_error);
  EXPECT_EQ(manifest, original);
}
