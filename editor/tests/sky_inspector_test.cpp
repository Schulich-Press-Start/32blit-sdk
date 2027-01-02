#include "../component_draft.hpp"
#include "../sky_inspector.hpp"
#include "check.hpp"

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <string_view>

namespace {
  using editor::SkyBackground;
  using editor::SkyChoices;
  using editor::SkyClouds;

  // The names of the fields an edit would write.
  std::vector<std::string> written(const sdk::Sky3D &before, const sdk::Sky3D &after) {
    editor::ComponentDraft<sdk::Sky3D> draft;
    draft.refresh(before);
    draft.value = after;
    std::vector<std::string> names;
    for(const auto &[name, text] : draft.changes()) names.push_back(name);
    return names;
  }
  bool only(const std::vector<std::string> &names, std::initializer_list<std::string_view> allowed) {
    return std::all_of(names.begin(), names.end(), [&](const std::string &name) { return std::find(allowed.begin(), allowed.end(), name) != allowed.end(); });
  }

  void presets_are_valid_and_leave_the_authors_setup_alone() {
    for(const auto &preset : editor::sky_presets) {
      sdk::Sky3D value;
      value.enabled = false;
      value.sunset_yaw = 70;
      value.day_seconds = 90;
      value.drive_light = false;
      value.lens_flare = .3f;
      value.picture_yaw = 20;
      sdk::set_text(value.picture, "assets/sky.png");
      sdk::set_text(value.cloud_picture, "assets/puff.png");
      const auto before = value;
      SkyChoices choices;
      choices.apply(value, preset);
      CHECK(!sdk::validate_sky3d(value));
      CHECK(&editor::sky_presets[editor::matching_sky_preset(value)] == &preset);
      // The picture leaves visibly: the background is built-in now, and switching back finds it again.
      CHECK(choices.background(value) == SkyBackground::BuiltIn && !*value.cloud_picture);
      for(const auto &name : written(before, value))
        CHECK(name != "enabled" && name != "sunset_yaw" && name != "day_seconds" && name != "drive_light" && name != "lens_flare" && name != "picture_yaw");
      choices.set_background(value, SkyBackground::Picture);
      CHECK(std::string_view(value.picture) == "assets/sky.png" && editor::matching_sky_preset(value) == -1);
    }
    sdk::Sky3D own;
    own.time = 9.5f;
    CHECK(editor::matching_sky_preset(own) == -1);
  }

  void a_preset_without_clouds_does_not_write_their_style() {
    sdk::Sky3D value;
    value.cloud_softness = .3f;
    const auto before = value;
    const auto *night = std::find_if(std::begin(editor::sky_presets), std::end(editor::sky_presets), [](const auto &preset) { return !(preset.clouds > 0); });
    CHECK(night != std::end(editor::sky_presets));
    SkyChoices().apply(value, *night);
    CHECK(only(written(before, value), {"time", "clouds"}));
    CHECK(&editor::sky_presets[editor::matching_sky_preset(value)] == night);
  }

  void switching_the_background_keeps_both_sides() {
    sdk::Sky3D value;
    value.sky_r = 10;
    value.clouds = .7f;
    SkyChoices choices;
    const auto before = value;
    // Nothing is written until an image is chosen.
    choices.set_background(value, SkyBackground::Picture);
    CHECK(choices.background(value) == SkyBackground::Picture && written(before, value).empty());
    sdk::set_text(value.picture, "assets/sky.png");
    value.picture_speed = 2;
    choices.settle(value);
    CHECK(choices.clouds_shown(value) == SkyClouds::None);
    const auto painted = value;
    choices.set_background(value, SkyBackground::BuiltIn);
    CHECK(only(written(painted, value), {"picture"}) && value.picture_speed == 2 && value.sky_r == 10 && value.clouds == .7f);
    choices.set_background(value, SkyBackground::Picture);
    CHECK(written(painted, value).empty());
  }

  void switching_the_clouds_keeps_amount_and_shape() {
    sdk::Sky3D value;
    value.clouds = .6f;
    SkyChoices choices;
    choices.set_clouds(value, SkyClouds::Shape);
    CHECK(choices.clouds_shown(value) == SkyClouds::Shape && !*value.cloud_picture);
    sdk::set_text(value.cloud_picture, "assets/puff.png");
    choices.settle(value);
    const auto shaped = value;
    choices.set_clouds(value, SkyClouds::None);
    CHECK(only(written(shaped, value), {"clouds"}) && value.clouds == 0);
    choices.set_clouds(value, SkyClouds::Shape);
    CHECK(written(shaped, value).empty());
    choices.set_clouds(value, SkyClouds::BuiltIn);
    CHECK(only(written(shaped, value), {"cloud_picture"}));
    choices.set_clouds(value, SkyClouds::Shape);
    CHECK(written(shaped, value).empty());

    // Over a picture, clouds have a switch of their own, so the built-in sky keeps its clouds.
    sdk::set_text(value.picture, "assets/sky.png");
    const auto painted = value;
    CHECK(choices.clouds_shown(value) == SkyClouds::None);
    choices.set_clouds(value, SkyClouds::BuiltIn);
    CHECK(value.picture_clouds && value.clouds == .6f);
    choices.set_clouds(value, SkyClouds::None);
    CHECK(only(written(painted, value), {"cloud_picture"}) && !value.picture_clouds && value.clouds == .6f);
  }
}

int main() {
  presets_are_valid_and_leave_the_authors_setup_alone();
  a_preset_without_clouds_does_not_write_their_style();
  switching_the_background_keeps_both_sides();
  switching_the_clouds_keeps_amount_and_shape();
  std::puts("Sky inspector tests passed");
  return EXIT_SUCCESS;
}
