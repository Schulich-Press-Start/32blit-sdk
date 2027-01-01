#include "../text_history.hpp"
#include "check.hpp"

#include <cstdio>

namespace {
  void a_gesture_is_one_step() {
    editor::TextHistory history;
    std::string text = "x=0";
    history.reset(text);
    CHECK(!history.can(false, text) && !history.can(true, text));
    text = "x=1";
    text = "x=2";
    history.settle(text);
    CHECK(history.apply(false, text) && text == "x=0");
    CHECK(!history.can(false, text) && history.can(true, text));
    CHECK(history.apply(true, text) && text == "x=2");
    CHECK(!history.apply(true, text));
  }

  void undo_during_a_gesture_keeps_the_edit_for_redo() {
    editor::TextHistory history;
    std::string text = "a";
    history.reset(text);
    text = "ab";
    CHECK(history.can(false, text) && !history.can(true, text));
    CHECK(history.apply(false, text) && text == "a");
    CHECK(history.apply(true, text) && text == "ab");
  }

  void a_new_edit_drops_the_redo_branch() {
    editor::TextHistory history;
    std::string text = "a";
    history.reset(text);
    text = "b";
    history.settle(text);
    CHECK(history.apply(false, text));
    text = "c";
    history.settle(text);
    CHECK(!history.can(true, text));
    CHECK(history.apply(false, text) && text == "a");
  }
}

int main() {
  a_gesture_is_one_step();
  undo_during_a_gesture_keeps_the_edit_for_redo();
  a_new_edit_drops_the_redo_branch();
  std::puts("Text history tests passed");
  return EXIT_SUCCESS;
}
