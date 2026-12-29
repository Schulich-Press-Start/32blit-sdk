#include "../numeric_field.hpp"
#include "check.hpp"

#include <cstdio>
#include <cstdlib>

namespace {

  // One box at the window's top-left corner; returns true on the frame it commits.
  struct Harness {
    uint32_t value = 0, committed = 0, maximum = UINT32_MAX;
    bool frame(ImVec2 mouse, bool down) {
      auto &io = ImGui::GetIO();
      io.AddMousePosEvent(mouse.x, mouse.y);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, down);
      ImGui::NewFrame();
      ImGui::SetNextWindowPos({0, 0});
      ImGui::SetNextWindowSize({400, 200});
      ImGui::Begin("numbers", nullptr, ImGuiWindowFlags_NoDecoration);
      bool done = false;
      if(shown) {
        uint32_t next = value;
        done = editor::numeric_edit<uint32_t>("##number", sdk::FieldType::UInt32, value, next, 200.0f, 1.0f, 0, maximum);
        if(done) committed = next;
      }
      id = ImGui::GetID("##number");
      pending = editor::numeric_pending(id);
      ImGui::End();
      ImGui::Render();
      return done;
    }
    bool pending = false;
    // False while the tab holding the box is closed.
    bool shown = true;
    ImGuiID id = 0;
  };

  ImVec2 box_center() {
    const auto &style = ImGui::GetStyle();
    return {style.WindowPadding.x + 100.0f, style.WindowPadding.y + ImGui::GetFrameHeight() * .5f};
  }

  void drag_keeps_large_uint32_exact() {
    Harness box;
    box.value = 123456789;
    const auto at = box_center();
    box.frame(at, false);
    box.frame(at, true);
    box.frame({at.x + 1, at.y}, true);
    CHECK(box.frame({at.x + 1, at.y}, false));
    CHECK(box.committed == 123456790);
  }

  void draft_refresh_keeps_pending_text_and_adopts_new_values_otherwise() {
    editor::NumericTextDraft draft;
    draft.refresh("10");
    draft.refresh("11");
    CHECK(draft.value == "11" && !draft.pending());
    draft.value = "5 +";
    draft.refresh("12");
    CHECK(draft.value == "5 +" && draft.original == "11" && draft.pending());
  }

  void typed_value_out_of_range_is_kept_not_clamped() {
    Harness box;
    box.value = 100;
    box.maximum = 60000;
    const auto at = box_center();
    // A plain click switches the box to typed entry; a second click puts the caret in it with the text selected.
    for(const bool down : {false, true, false, false, true, false, false}) box.frame(at, down);
    auto &io = ImGui::GetIO();
    io.AddInputCharactersUTF8("70000");
    box.frame(at, false);
    io.AddKeyEvent(ImGuiKey_Enter, true);
    const bool committed = box.frame(at, false);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    box.frame(at, false);
    CHECK(!committed);
    CHECK(box.value == 100);
    CHECK(box.pending);
  }

  // A sprite or tileset tab closed with unapplied duration text reopens under the same box ID, so closing must discard
  // the text or the reopened tab stays unsaveable.
  void discarded_text_does_not_come_back_with_a_reopened_box() {
    Harness box;
    box.value = 100;
    box.maximum = 60000;
    const auto at = box_center();
    // Start from a box without text left by an earlier test.
    box.shown = false;
    box.frame({300, 150}, false);
    editor::numeric_discard(box.id);
    box.shown = true;
    for(const bool down : {false, true, false, false, true, false, false}) box.frame(at, down);
    auto &io = ImGui::GetIO();
    io.AddInputCharactersUTF8("70000");
    box.frame(at, false);
    io.AddKeyEvent(ImGuiKey_Enter, true);
    box.frame(at, false);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    box.frame(at, false);
    CHECK(box.pending);

    box.shown = false;
    box.frame({300, 150}, false);
    box.shown = true;
    box.frame({300, 150}, false);
    CHECK(box.pending);

    box.shown = false;
    box.frame({300, 150}, false);
    editor::numeric_discard(box.id);
    box.shown = true;
    box.frame({300, 150}, false);
    CHECK(!box.pending);
    CHECK(box.value == 100);
  }
}

int main() {
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {400, 200};
  io.DeltaTime = 1.0f / 60.0f;
  io.MouseDragThreshold = 0.5f;
  io.ConfigInputTrickleEventQueue = false;
  unsigned char *pixels = nullptr;
  int width = 0, height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  drag_keeps_large_uint32_exact();
  typed_value_out_of_range_is_kept_not_clamped();
  discarded_text_does_not_come_back_with_a_reopened_box();
  draft_refresh_keeps_pending_text_and_adopts_new_values_otherwise();
  ImGui::DestroyContext();
  std::puts("Numeric field drag and typed-entry tests passed");
  return EXIT_SUCCESS;
}
