#include "detail/weather.hpp"
#include "effects_test.hpp"

namespace {
using namespace sdk;
using namespace sdk::effects;
using effects_test::Frame;

constexpr int width = 160, height = 120;

Weather3DValue weather(WeatherKind3D kind, double time) {
  Weather3DValue value;
  value.enabled = true;
  value.kind = kind;
  value.amount = 1;
  value.wind_x = 1.5f;
  value.wind_z = -0.5f;
  value.time = time;
  return value;
}

// Moving the camera either leaves a drop where it is or moves it by whole boxes.
void drops_stay_in_the_world() {
  for(const WeatherKind3D kind : {WeatherKind3D::Rain, WeatherKind3D::Snow}) {
    WeatherMotion motion;
    motion.set(weather(kind, 123.456));
    const float box[3] = {motion.size.x, motion.size.y, motion.size.z};
    int stayed = 0, wrapped = 0;
    for(int i = 0; i < max_drops; ++i) {
      const Vec3D from{5, 1, -3}, to{6, 1.5f, -3.5f};
      const Vec3D a = motion.place(i, weather_detail::Box(from, motion.size)), b = motion.place(i, weather_detail::Box(to, motion.size));
      const float moved[3] = {b.x - a.x, b.y - a.y, b.z - a.z}, offset[3] = {b.x - to.x, b.y - to.y, b.z - to.z};
      bool same = true;
      for(int axis = 0; axis < 3; ++axis) {
        const float boxes = std::round(moved[axis] / box[axis]);
        CHECK(std::fabs(moved[axis] - boxes * box[axis]) < 0.001f);
        CHECK(std::fabs(offset[axis]) <= box[axis] * 0.5f + 0.001f);
        if(boxes != 0) same = false;
      }
      ++(same ? stayed : wrapped);
    }
    CHECK(stayed > max_drops * 2 / 3 && wrapped > 0);
  }
}

void drops_fall_with_the_clock() {
  for(const double time : {0.0, 1000.0, 400000.0}) {
    WeatherMotion before, after;
    before.set(weather(WeatherKind3D::Rain, time));
    after.set(weather(WeatherKind3D::Rain, time + 0.01));
    for(int i = 0; i < 64; ++i) {
      const Vec3D a = before.place(i, weather_detail::Box({}, before.size)), b = after.place(i, weather_detail::Box({}, after.size));
      float fell = a.y - b.y;
      if(fell < 0) fell += weather_box_y;
      CHECK(std::fabs(fell + before.group[i % WeatherMotion::speeds].velocity.y * 0.01f) < 0.001f);
    }
  }
}

void bands_agree_and_stay_inside() {
  PreparedWeather prepared;
  for(const WeatherKind3D kind : {WeatherKind3D::Rain, WeatherKind3D::Snow})
    for(const float pitch : {0.0f, -70.0f, 50.0f})
      for(const int wide : effects_test::widths) {
        const View view = effects_test::view(effects_test::camera({2, 1, 2}, 30, pitch), wide, height);
        Weather3DValue value = weather(kind, 7.5);
        // Strong enough for streaks that are wider than they are tall.
        if(wide == 45) value.wind_x = 25;
        prepare_weather(value, view, RedBits::High, prepared);
        CHECK(prepared.count <= max_drops && (wide < 160 || prepared.count > 30));
        Frame start(wide, height);
        effects_test::scramble(start, uint32_t(wide));
        Frame whole = start;
        whole.draw(1, [&](const Band &band) { draw_weather(band, prepared); });
        if(wide >= 45) CHECK(!(whole == start));
        for(const int bands : {2, 8, height}) {
          Frame split = start;
          split.draw(bands, [&](const Band &band) { draw_weather(band, prepared); });
          CHECK(split == whole);
        }
      }
}

// A guard band draws a larger picture of the same view. Its middle must have every drop the small one has,
// also streaks that reach in from outside.
void a_wider_view_shows_the_same_drops() {
  PreparedWeather prepared;
  constexpr int border = 16;
  for(const WeatherKind3D kind : {WeatherKind3D::Rain, WeatherKind3D::Snow})
    for(const float pitch : {0.0f, -70.0f, 50.0f})
      for(const float wind : {0.0f, 8.0f}) {
        int wrong = 0;
        for(int step = 0; step < 50; ++step) {
          Weather3DValue value = weather(kind, step * 0.37);
          value.wind_x = wind;
          const View view = effects_test::view(effects_test::camera({2, 1, 2}, 30, pitch), width, height);
          View wider = view;
          wider.width += 2 * border;
          wider.height += 2 * border;
          wider.center_x += border;
          wider.center_y += border;
          Frame small(width, height), large(wider.width, wider.height);
          for(Frame *frame : {&small, &large}) frame->fill([](int, int) { return 0; }, [](int, int) { return 0; });
          prepare_weather(value, view, RedBits::High, prepared);
          small.draw(1, [&](const Band &band) { draw_weather(band, prepared); });
          prepare_weather(value, wider, RedBits::High, prepared);
          large.draw(1, [&](const Band &band) { draw_weather(band, prepared); });
          for(int y = 0; y < height; ++y)
            for(int x = 0; x < width; ++x) wrong += small.pixel(x, y) != large.pixel(x + border, y + border);
        }
        // The larger numbers can round a drop on the edge between two pixels to the other one. That is one
        // streak in many pictures; a streak missing at a side of the view is hundreds of pixels.
        CHECK(wrong <= 16);
      }
}

void walls_hide_drops() {
  PreparedWeather prepared;
  const View view = effects_test::view(effects_test::camera({}, 0, 0), width, height);
  prepare_weather(weather(WeatherKind3D::Rain, 3), view, RedBits::High, prepared);
  const auto changed = [&](int depth, uint16_t key_offset) {
    Frame frame(width, height);
    frame.fill([](int, int) { return 0; }, [&](int, int) { return depth; });
    frame.draw(4, [&](const Band &band) { draw_weather(band, prepared, key_offset); });
    int count = 0;
    for(int y = 0; y < height; ++y)
      for(int x = 0; x < width; ++x) count += frame.pixel(x, y) != 0;
    return count;
  };
  const int nearest_wall = int(depth_numerator * view.near_plane / (nearest_drop * 0.9f));
  const int wall = int(depth_numerator * view.near_plane / 3);
  CHECK(changed(nearest_wall, 0) == 0 && changed(nearest_wall + 1, 1) == 0);
  CHECK(changed(0, 0) > 300 && changed(wall, 0) > 0 && changed(wall, 0) < changed(0, 0));
  // Keys of a warped frame are one more than depth, and 1 is background.
  CHECK(changed(1, 1) == changed(0, 0) && changed(wall + 1, 1) == changed(wall, 0));
}

void nothing_without_weather() {
  PreparedWeather prepared;
  Weather3DValue value = weather(WeatherKind3D::Snow, 1);
  value.amount = 0;
  prepare_weather(value, effects_test::view(effects_test::camera({}, 0, 0), width, height), RedBits::High, prepared);
  CHECK(prepared.count == 0);
}
}

int main() {
  drops_stay_in_the_world();
  drops_fall_with_the_clock();
  bands_agree_and_stay_inside();
  a_wider_view_shows_the_same_drops();
  walls_hide_drops();
  nothing_without_weather();
  std::puts("weather effect tests passed");
}
