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

  void spans_sit_in_the_middle_of_odd_and_even_ranges() {
    // Equal margins on both sides and both ends on pixel centres, for even, odd and half-pixel-offset ranges.
    for(float lo : {5.0f, 7.0f, 4.5f}) {
      for(float size : {30.0f, 31.0f}) {
        const auto span = editor::centered_pixel_span(lo, lo + size, 10);
        const double before = (span.first - 0.5) - lo, after = (lo + size) - (span.last + 0.5);
        CHECK(near(before, after));
        CHECK(near(span.first - std::floor(span.first), 0.5) && near(span.last - std::floor(span.last), 0.5));
        CHECK(span.last - span.first + 1 >= 10 && span.last - span.first + 1 <= 11);
      }
    }
  }

  void atlas_zoom_fits_the_width_but_keeps_cells_readable() {
    // 128 px wide atlas in a 520 px panel: 4x fits.
    CHECK(editor::fitted_atlas_zoom(520, 128, 16, 24, 8) == 4);
    // A wide atlas would shrink below readable cells: 8 px cells need 3x for 24 px targets.
    CHECK(editor::fitted_atlas_zoom(300, 512, 8, 24, 8) == 3);
    // Tiny sheets stop at the largest step; huge cells never go below 1x.
    CHECK(editor::fitted_atlas_zoom(2000, 16, 16, 24, 8) == 8);
    CHECK(editor::fitted_atlas_zoom(100, 1024, 256, 24, 8) == 1);
  }

  void labels_share_a_row_only_where_both_parts_fit() {
    // Labels of different lengths put their values in one column.
    CHECK(near(editor::label_column_width(400, 30, 16), 168) && near(editor::label_column_width(400, 160, 16), 168));
    // Wide panes keep the value near its label.
    CHECK(near(editor::label_column_width(1000, 30, 16), 192));
    // A narrow pane, or a label longer than the column, stacks them. The same pane at 150% is narrow.
    CHECK(near(editor::label_column_width(300, 30, 16), 0) && near(editor::label_column_width(400, 200, 16), 0));
    CHECK(near(editor::label_column_width(400, 30, 24), 0));
  }

  void tooltips_stay_clear_of_the_item_and_its_neighbours() {
    const editor::ScreenRect screen{0, 0, 1000, 700};
    // Right-hand pane: beside it, level with the item.
    auto at = editor::tooltip_position({710, 300, 980, 320}, {700, 100, 1000, 600}, {200, 60}, screen, 8);
    CHECK(near(at.x, 492) && near(at.y, 300));
    // A narrow pane at the left edge: on its right.
    at = editor::tooltip_position({10, 690, 180, 700}, {0, 0, 200, 700}, {200, 60}, screen, 8);
    CHECK(near(at.x, 208) && near(at.y, 640));
    // A wide pane: under the item, and above it at the bottom of the screen.
    at = editor::tooltip_position({900, 10, 960, 30}, {0, 0, 1000, 700}, {200, 60}, screen, 8);
    CHECK(near(at.x, 800) && near(at.y, 38));
    at = editor::tooltip_position({20, 660, 80, 680}, {0, 500, 1000, 700}, {200, 60}, screen, 8);
    CHECK(near(at.x, 20) && near(at.y, 592));
  }

  void long_text_keeps_its_start_and_its_file_name() {
    const auto within = [](size_t limit) { return [limit](std::string_view text) { return text.size() <= limit; }; };
    CHECK(editor::shorten_middle("assets/characters/gardener.sprite.json", within(21)) == "assets....sprite.json");
    CHECK(editor::shorten_middle("assets/gardener.png", within(2)) == "...");
    // "e" with an accent is two bytes: a cut never leaves half of it.
    for(size_t limit = 3; limit < 12; ++limit) {
      const auto text = editor::shorten_middle("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", within(limit));
      CHECK(text.size() <= limit && text.size() % 2 == 1);
    }
  }
}

int main() {
  splits_divide_by_ratio_and_keep_both_panes();
  filter_box_fits_its_text_within_the_row();
  drags_clamp_to_the_range_and_round_integers_only();
  spans_sit_in_the_middle_of_odd_and_even_ranges();
  atlas_zoom_fits_the_width_but_keeps_cells_readable();
  labels_share_a_row_only_where_both_parts_fit();
  tooltips_stay_clear_of_the_item_and_its_neighbours();
  long_text_keeps_its_start_and_its_file_name();
  std::puts("Layout math tests passed");
  return EXIT_SUCCESS;
}
