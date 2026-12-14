#include "../toolbar.hpp"
#include "check.hpp"

namespace {
  bool same(ImVec2 a, ImVec2 b) { return a.x == b.x && a.y == b.y; }

  void titled_pickers_open_below_the_swatch_when_they_fit() {
    const ImVec2 picker(500, 560), screen_min(0, 0), screen_max(1600, 900);
    CHECK(same(editor::picker_position({800, 200}, {830, 230}, picker, screen_min, screen_max, 4), {800, 234}));
    // Near the right edge the picker shifts left to stay on screen, still below the swatch.
    CHECK(same(editor::picker_position({1500, 200}, {1530, 230}, picker, screen_min, screen_max, 4), {1100, 234}));
  }

  void titled_pickers_move_beside_the_swatch_instead_of_over_the_rows_above() {
    const ImVec2 picker(500, 560), screen_min(0, 0), screen_max(1600, 900);
    // No room below a swatch low in a right-hand panel: the picker opens to its left, centred on it, so the rows
    // above the swatch that name the edited item stay visible.
    CHECK(same(editor::picker_position({800, 790}, {830, 820}, picker, screen_min, screen_max, 4), {296, 340}));
    // Centring never pushes the picker off the bottom of the screen.
    CHECK(same(editor::picker_position({800, 860}, {830, 890}, picker, screen_min, screen_max, 4), {296, 340}));
    // No room on the left either: the picker stays on screen, as close below the swatch as it can.
    CHECK(same(editor::picker_position({100, 790}, {130, 820}, picker, screen_min, screen_max, 4), {100, 340}));
  }
}

int main() {
  titled_pickers_open_below_the_swatch_when_they_fit();
  titled_pickers_move_beside_the_swatch_instead_of_over_the_rows_above();
  std::puts("Color picker tests passed");
  return EXIT_SUCCESS;
}
