#include "../layout_math.hpp"
#include "check.hpp"

#include <cmath>

namespace {
  bool near(double actual, double expected) { return std::abs(actual - expected) < 1e-9; }

  void splits_divide_by_ratio_and_keep_both_panes() {
    // A split divides the space by ratio and floors to whole pixels.
    CHECK(near(editor::split_first_extent(100, 0.5f, 0, 0), 50));
    CHECK(near(editor::split_first_extent(101, 0.5f, 0, 0), 50));
    CHECK(near(editor::split_first_extent(100, 0.25f, 0, 0), 25));
    // Ratios outside [0.05, 0.95] clamp to those bounds, so neither pane can vanish.
    CHECK(editor::split_first_extent(100, 0.99f, 0, 0) == editor::split_first_extent(100, 0.95f, 0, 0));
    CHECK(near(editor::split_first_extent(100, 0.0f, 0, 0), 5));
    // A second-pane minimum holds the first pane back, even at a high ratio.
    CHECK(near(editor::split_first_extent(100, 0.95f, 0, 30), 70));
    // Minimums are capped at 40% of the total, so an oversized request still leaves room for both panes.
    CHECK(near(editor::split_first_extent(100, 0.05f, 80, 0), 40));
    CHECK(near(editor::split_first_extent(100, 0.95f, 0, 80), 60));
    // Degenerate totals stay sensible instead of going negative.
    CHECK(near(editor::split_first_extent(0, 0.5f, 10, 10), 0));
  }

  void filter_box_fits_its_text_within_the_row() {
    CHECK(near(editor::filter_box_width(40, 6, 16, 1000), 84));
    CHECK(near(editor::filter_box_width(40, 6, 16, 50), 50));
    CHECK(near(editor::filter_box_width(40, 6, 16, -10), 0));
  }

  void drags_clamp_to_the_range_and_round_integers_only() {
    CHECK(near(editor::drag_value(10, 5, 2, -100, 100, false), 20));
    CHECK(near(editor::drag_value(10, 100, 1, -100, 50, false), 50));
    CHECK(near(editor::drag_value(1, -5, 1, 0, 100, false), 0));
    CHECK(near(editor::drag_value(0, 2.4, 1, -100, 100, true), 2));
    CHECK(near(editor::drag_value(0, 2.6, 1, -100, 100, true), 3));
    CHECK(near(editor::drag_value(0, 2.4, 1, -100, 100, false), 2.4));
  }
}

int main() {
  splits_divide_by_ratio_and_keep_both_panes();
  filter_box_fits_its_text_within_the_row();
  drags_clamp_to_the_range_and_round_integers_only();
  std::puts("Layout math tests passed");
  return EXIT_SUCCESS;
}
