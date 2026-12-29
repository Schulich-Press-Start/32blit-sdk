#include "../asset_path_ui.hpp"
#include "../numeric_field.hpp"
#include "check.hpp"

#include <cstdio>
#include <cstdlib>

namespace {

  // A popup laid out like the Add Component dialog: a heading, a list of ticked fields with value boxes,
  // then Add and Cancel. Records where the buttons ended up.
  struct Dialog {
    int rows = 0;
    bool open = false;
    ImVec2 popup_min{}, popup_max{}, cancel_max{};
    float list_scroll_max = 0;
    bool cancel_drawn = false;

    void frame() {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos({0, 0});
      ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
      ImGui::Begin("host", nullptr, ImGuiWindowFlags_NoDecoration);
      if(!open) {
        ImGui::OpenPopup("Add component");
        open = true;
      }
      ImVec2 max_size(0, 0);
      if(ImGui::IsPopupOpen("Add component")) max_size = editor::center_creation_popup(38.0f, ImGuiCond_Always);
      cancel_drawn = false;
      if(ImGui::BeginPopup("Add component")) {
        ImGui::TextUnformatted("Add Sprite");
        editor::begin_popup_list("fields", max_size);
        for(int i = 0; i < rows; ++i) {
          ImGui::PushID(i);
          bool ticked = true;
          ImGui::Checkbox("field", &ticked);
          ImGui::Indent();
          char value[16] = "0";
          ImGui::InputText("##value", value, sizeof(value));
          ImGui::Unindent();
          ImGui::PopID();
        }
        list_scroll_max = ImGui::GetScrollMaxY();
        ImGui::EndChild();
        ImGui::Button("Add");
        ImGui::SameLine();
        ImGui::Button("Cancel");
        cancel_max = ImGui::GetItemRectMax();
        cancel_drawn = true;
        popup_min = ImGui::GetWindowPos();
        popup_max = {popup_min.x + ImGui::GetWindowWidth(), popup_min.y + ImGui::GetWindowHeight()};
        ImGui::EndPopup();
      }
      ImGui::End();
      ImGui::Render();
    }

    void settle() {
      for(int i = 0; i < 6; ++i) frame();
    }
  };

  void long_field_list_scrolls_and_keeps_buttons_on_screen() {
    Dialog dialog;
    dialog.rows = 60;
    dialog.settle();
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    CHECK(dialog.cancel_drawn);
    CHECK(dialog.list_scroll_max > 0.0f);
    CHECK(dialog.popup_min.y >= 0.0f);
    CHECK(dialog.popup_max.y <= display.y);
    CHECK(dialog.cancel_max.y <= dialog.popup_max.y);
  }

  void short_field_list_fits_without_scrolling() {
    Dialog dialog;
    dialog.rows = 3;
    dialog.settle();
    CHECK(dialog.cancel_drawn);
    CHECK(dialog.list_scroll_max == 0.0f);
    CHECK(dialog.popup_max.y - dialog.popup_min.y < ImGui::GetIO().DisplaySize.y * 0.5f);
  }

  // Frame size boxes followed by Apply grid on the same row, as in Sprites > Sheet settings.
  // Boxes sized from the available width would widen the popup every frame.
  void fixed_width_pair_keeps_its_row_button_inside_the_popup() {
    float first_width = 0, last_width = 0, button_right = 0, popup_right = 0;
    for(int frame = 0; frame < 12; ++frame) {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos({0, 0});
      ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
      ImGui::Begin("host", nullptr, ImGuiWindowFlags_NoDecoration);
      if(frame == 0) ImGui::OpenPopup("Sheet settings");
      if(ImGui::IsPopupOpen("Sheet settings")) editor::center_creation_popup(30.0f, ImGuiCond_Always);
      if(ImGui::BeginPopup("Sheet settings")) {
        ImGui::TextUnformatted("Frame size (px)");
        int dimensions[] = {16, 16};
        editor::numeric_pair<int>("##w", "##h", sdk::FieldType::Int32, dimensions, 1.0f, 1, 4096, ImGui::GetFontSize() * 6.0f);
        ImGui::SameLine();
        ImGui::Button("Apply grid");
        button_right = ImGui::GetItemRectMax().x;
        popup_right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth();
        if(frame == 4) first_width = ImGui::GetWindowWidth();
        last_width = ImGui::GetWindowWidth();
        ImGui::EndPopup();
      }
      ImGui::End();
      ImGui::Render();
    }
    CHECK(last_width == first_width);
    CHECK(button_right <= popup_right);
    CHECK(popup_right <= ImGui::GetIO().DisplaySize.x);
  }
}

int main() {
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  // A 1840x950 window at 150% scale, where the unbounded dialog used to run off the bottom.
  io.DisplaySize = {1840, 950};
  io.DeltaTime = 1.0f / 60.0f;
  io.FontGlobalScale = 1.5f;
  ImGui::GetStyle().ScaleAllSizes(1.5f);
  unsigned char *pixels = nullptr;
  int width = 0, height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  long_field_list_scrolls_and_keeps_buttons_on_screen();
  short_field_list_fits_without_scrolling();
  fixed_width_pair_keeps_its_row_button_inside_the_popup();
  ImGui::DestroyContext();
  std::puts("Popup list tests passed");
  return EXIT_SUCCESS;
}
