#include "../tabs.hpp"
#include "check.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
  using editor::CloseChoice;

  constexpr const char *title = "Close unsaved file?";

  // A tab bar host that shows the close prompt for one unsaved tab until the user answers it.
  struct Prompt {
    bool save_succeeds = true;
    int saves = 0;
    std::string error;
    bool open = true;
    CloseChoice answer = CloseChoice::Waiting;

    void frame() {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos({0, 0});
      ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
      ImGui::Begin("host", nullptr, ImGuiWindowFlags_NoDecoration);
      if(open) {
        const auto choice = editor::unsaved_close_prompt("assets/hero.sprite.json", error, [this] {
          ++saves;
          if(!save_succeeds) error = "Sprite descriptor changed on disk.";
          return save_succeeds;
        });
        if(choice != CloseChoice::Waiting) {
          answer = choice;
          open = false;
        }
      }
      ImGui::End();
      ImGui::Render();
    }

    void settle() {
      for(int i = 0; i < 4; ++i) frame();
    }

    // Moves the mouse over the prompt until the named button is hovered.
    ImVec2 find(const char *label) {
      const auto *window = ImGui::FindWindowByName(title);
      CHECK(window != nullptr);
      const ImGuiID id = ImHashStr(label, 0, window->ID);
      for(float y = window->Pos.y; y < window->Pos.y + window->Size.y; y += 3.0f)
        for(float x = window->Pos.x; x < window->Pos.x + window->Size.x; x += 6.0f) {
          ImGui::GetIO().AddMousePosEvent(x, y);
          frame();
          if(GImGui->HoveredId == id) return {x, y};
        }
      CHECK(!"button not found");
      return {};
    }

    void click(const char *label) {
      const auto at = find(label);
      auto &io = ImGui::GetIO();
      io.AddMousePosEvent(at.x, at.y);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      frame();
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      frame();
      frame();
    }
  };

  void a_failed_save_keeps_the_tab_and_the_prompt_open() {
    Prompt prompt;
    prompt.save_succeeds = false;
    prompt.settle();
    prompt.click("Save and Close");
    CHECK(prompt.saves == 1);
    CHECK(prompt.open);
    CHECK(GImGui->OpenPopupStack.Size == 1);

    prompt.save_succeeds = true;
    prompt.click("Save and Close");
    CHECK(prompt.saves == 2);
    CHECK(prompt.answer == CloseChoice::Close);
    CHECK(GImGui->OpenPopupStack.Size == 0);
  }

  void discard_closes_without_saving() {
    Prompt prompt;
    prompt.settle();
    prompt.click("Discard and Close");
    CHECK(prompt.answer == CloseChoice::Close);
    CHECK(prompt.saves == 0);
  }

  void cancel_keeps_the_tab_without_saving() {
    Prompt prompt;
    prompt.settle();
    prompt.click("Cancel");
    CHECK(prompt.answer == CloseChoice::Keep);
    CHECK(prompt.saves == 0);
  }
}

int main() {
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {1280, 720};
  io.DeltaTime = 1.0f / 60.0f;
  unsigned char *pixels = nullptr;
  int width = 0, height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  a_failed_save_keeps_the_tab_and_the_prompt_open();
  discard_closes_without_saving();
  cancel_keeps_the_tab_without_saving();
  ImGui::DestroyContext();
  std::puts("Unsaved close prompt tests passed");
  return EXIT_SUCCESS;
}
