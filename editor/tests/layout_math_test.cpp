#include "../layout_math.hpp"

#include <cmath>

namespace {
  bool near(double actual, double expected) { return std::abs(actual - expected) < 1e-9; }
}

// Exit codes identify the failing group: 1 split geometry, 2 filter width, 3 drag arithmetic.
int main() {
  // A split divides the space by ratio and floors to whole pixels.
  if(!near(editor::split_first_extent(100, 0.5f, 0, 0), 50) ||
     !near(editor::split_first_extent(101, 0.5f, 0, 0), 50) ||
     !near(editor::split_first_extent(100, 0.25f, 0, 0), 25)) return 1;
  // Ratios outside [0.05, 0.95] clamp to those bounds, so neither pane can vanish.
  if(editor::split_first_extent(100, 0.99f, 0, 0) != editor::split_first_extent(100, 0.95f, 0, 0) ||
     !near(editor::split_first_extent(100, 0.0f, 0, 0), 5)) return 1;
  // A second-pane minimum holds the first pane back, even at a high ratio.
  if(!near(editor::split_first_extent(100, 0.95f, 0, 30), 70)) return 1;
  // Minimums are capped at 40% of the total, so an oversized request still leaves room for both panes.
  if(!near(editor::split_first_extent(100, 0.05f, 80, 0), 40) ||
     !near(editor::split_first_extent(100, 0.95f, 0, 80), 60)) return 1;
  // Degenerate totals stay sensible instead of going negative.
  if(!near(editor::split_first_extent(0, 0.5f, 10, 10), 0)) return 1;

  // The filter box is the text plus padding and room, and never wider than the row.
  if(!near(editor::filter_box_width(40, 6, 16, 1000), 84) ||
     !near(editor::filter_box_width(40, 6, 16, 50), 50) ||
     !near(editor::filter_box_width(40, 6, 16, -10), 0)) return 2;

  // Drags start from the origin, clamp to the range, and round integers only.
  if(!near(editor::drag_value(10, 5, 2, -100, 100, false), 20) ||
     !near(editor::drag_value(10, 100, 1, -100, 50, false), 50) ||
     !near(editor::drag_value(1, -5, 1, 0, 100, false), 0)) return 3;
  if(!near(editor::drag_value(0, 2.4, 1, -100, 100, true), 2) ||
     !near(editor::drag_value(0, 2.6, 1, -100, 100, true), 3) ||
     !near(editor::drag_value(0, 2.4, 1, -100, 100, false), 2.4)) return 3;
  return 0;
}
