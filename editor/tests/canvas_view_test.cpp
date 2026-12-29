#include "../canvas_view.hpp"
#include "check.hpp"

#include <cmath>
#include <utility>

namespace {
  bool near(double actual, double expected) { return std::abs(actual - expected) < 1e-6; }

  editor::CanvasView placed(ImVec2 centre, double base) {
    editor::CanvasView view;
    view.place(centre, base);
    view.fit(0, 0, base);
    return view;
  }

  void fit_centres_the_point_at_the_requested_scale() {
    editor::CanvasView view;
    CHECK(!view.fitted());
    view.place({200, 100}, 4);
    view.fit(30, -10, 2);
    CHECK(view.fitted());
    // The zoom is relative to the base scale.
    CHECK(near(view.zoom, .5));
    CHECK(near(view.scale(), 2));
    const auto centre = view.to_screen(30, -10);
    CHECK(near(centre.x, 200) && near(centre.y, 100));
    view.reset();
    CHECK(!view.fitted());
  }

  void screen_and_content_round_trip() {
    auto view = placed({320, 240}, 3);
    view.zoom_at({100, 50}, 2.5, {1.2, .1, 32});
    view.pan_by({17, -9});
    for(const auto [x, y] : {std::pair{0.0, 0.0}, std::pair{-41.5, 12.25}, std::pair{800.0, -300.0}}) {
      const auto screen = view.to_screen(x, y);
      CHECK(std::abs(view.content_x(screen.x) - x) < 1e-3 && std::abs(view.content_y(screen.y) - y) < 1e-3);
    }
  }

  void wheel_zoom_keeps_the_point_under_the_cursor() {
    auto view = placed({320, 240}, 2);
    const ImVec2 cursor{75, 410};
    const double x = view.content_x(cursor.x), y = view.content_y(cursor.y);
    for(const double notches : {1.0, 3.0, -2.0, .5}) {
      view.zoom_at(cursor, notches, {1.25, .005, 64});
      CHECK(near(view.content_x(cursor.x), x) && near(view.content_y(cursor.y), y));
    }
    CHECK(near(view.zoom, std::pow(1.25, 2.5)));
  }

  void zoom_clamps_relative_to_the_base_scale() {
    auto view = placed({0, 0}, 10);
    view.zoom_at({0, 0}, 100, {1.2, .1, 32});
    CHECK(near(view.zoom, 32) && near(view.scale(), 320));
    view.zoom_at({0, 0}, -200, {1.2, .1, 32});
    CHECK(near(view.zoom, .1) && near(view.scale(), 1));
    // At a limit, zooming at the cursor further leaves the view where it is.
    view.zoom_at({55, 21}, -1, {1.2, .1, 32});
    CHECK(near(view.x, 0) && near(view.y, 0));
  }

  void pan_moves_content_with_the_mouse_and_resizing_keeps_the_centre() {
    auto view = placed({100, 100}, 4);
    const auto before = view.to_screen(5, 7);
    view.pan_by({12, -8});
    const auto after = view.to_screen(5, 7);
    CHECK(near(after.x - before.x, 12) && near(after.y - before.y, -8));
    // A larger pane with a larger base scale keeps the same content point at its new centre.
    const double centre_x = view.x, centre_y = view.y;
    view.place({300, 200}, 8);
    CHECK(near(view.content_x(300), centre_x) && near(view.content_y(200), centre_y));
  }
}

int main() {
  fit_centres_the_point_at_the_requested_scale();
  screen_and_content_round_trip();
  wheel_zoom_keeps_the_point_under_the_cursor();
  zoom_clamps_relative_to_the_base_scale();
  pan_moves_content_with_the_mouse_and_resizing_keeps_the_centre();
  std::puts("Canvas view tests passed");
  return EXIT_SUCCESS;
}
