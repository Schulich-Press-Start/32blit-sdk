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
      uint32_t next = value;
      const bool done = editor::numeric_edit<uint32_t>("##number", sdk::FieldType::UInt32, value, next, 200.0f, 1.0f, 0, maximum);
      if(done) committed = next;
      pending = editor::numeric_pending("##number");
      ImGui::End();
      ImGui::Render();
      return done;
    }
    bool pending = false;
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
  draft_refresh_keeps_pending_text_and_adopts_new_values_otherwise();
  ImGui::DestroyContext();
  std::puts("Numeric field drag and typed-entry tests passed");
  return EXIT_SUCCESS;
}
