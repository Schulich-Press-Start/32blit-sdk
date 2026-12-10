#include "input_panel.hpp"
#include "edit_history.hpp"
#include "toolbar.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <exception>
#include <fstream>
#include <utility>

namespace editor {
  namespace {
    namespace fs = std::filesystem;

    const ImVec4 error_color(1.0f, 0.45f, 0.40f, 1.0f);
    const ImVec4 warning_color(0.95f, 0.75f, 0.30f, 1.0f);

    struct PhysicalChoice { const char *name; uint16_t code; };

    // The SDK's name list for a device, with each name's code so the current row can be matched in any spelling.
    const std::vector<PhysicalChoice> &choices(sdk::InputDevice device) {
      static const auto build = [](sdk::InputDevice of) {
        std::vector<PhysicalChoice> list;
        for(const char *name : sdk::physical_names(of)) {
          uint16_t code = 0;
          if(sdk::physical_code(of, name, code)) list.push_back({name, code});
        }
        return list;
      };
      static const std::vector<PhysicalChoice> keyboard = build(sdk::InputDevice::Keyboard), gamepad = build(sdk::InputDevice::Gamepad);
      return device == sdk::InputDevice::Keyboard ? keyboard : gamepad;
    }

    bool matches_filter(std::string_view name, std::string_view filter) {
      return std::search(name.begin(), name.end(), filter.begin(), filter.end(), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
      }) != name.end();
    }

    std::size_t device_index(sdk::InputDevice device) { return device == sdk::InputDevice::Keyboard ? 0 : 1; }
  }

  // Game controllers send button events only while open, so they are open only during a gamepad capture.
  struct InputBindingsEditor::Controllers {
    std::vector<SDL_GameController *> open;
    bool subsystem = false;
    Controllers() : subsystem(SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) {
      if(!subsystem) return;
      for(int i = 0; i < SDL_NumJoysticks(); ++i) add(i);
    }
    ~Controllers() {
      for(auto *controller : open) SDL_GameControllerClose(controller);
      if(subsystem) SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    }
    void add(int index) {
      if(!SDL_IsGameController(index)) return;
      if(auto *controller = SDL_GameControllerOpen(index)) open.push_back(controller);
    }
  };

  InputBindingsEditor::InputBindingsEditor() = default;
  InputBindingsEditor::InputBindingsEditor(InputBindingsEditor &&) noexcept = default;
  InputBindingsEditor &InputBindingsEditor::operator=(InputBindingsEditor &&) noexcept = default;
  InputBindingsEditor::~InputBindingsEditor() = default;

  void InputBindingsEditor::parse(const std::string &source, const fs::path &registry) {
    needs_parse_ = false;
    document_ = BindingsDocument(source);
    declared_.reset();
    registry_note_.clear();
    try {
      std::ifstream input(registry);
      if(registry.empty() || !input) {
        registry_note_ = "No registry.json: build the game's registry target to show declared actions and fallbacks.";
      } else {
        declared_ = read_declared_actions(nlohmann::json::parse(input));
        if(!declared_) registry_note_ = "registry.json lists no actions. Declare them with SDK_INPUT_ACTIONS to show fallbacks.";
      }
    } catch(const std::exception &error) {
      declared_.reset();
      registry_note_ = error.what();
    }
    rows_ = action_rows(document_, declared_);
    issues_ = validate_bindings(document_, declared_);
  }

  void InputBindingsEditor::edit(std::string &source) {
    push_history(undo_, std::exchange(source, document_.text()));
    redo_.clear();
    rows_ = action_rows(document_, declared_);
    issues_ = validate_bindings(document_, declared_);
  }

  bool InputBindingsEditor::history(std::string &source, bool redo) {
    if(!can_history(redo)) return false;
    auto &from = redo ? redo_ : undo_;
    push_history(redo ? undo_ : redo_, std::exchange(source, std::move(from.back())));
    from.pop_back();
    needs_parse_ = true;
    return true;
  }

  void InputBindingsEditor::start_capture(Capture capture) {
    capture_error_.clear();
    if(capture.device == sdk::InputDevice::Gamepad) controllers_ = std::make_unique<Controllers>();
    capture_ = std::move(capture);
  }

  void InputBindingsEditor::cancel_capture() {
    capture_.reset();
    controllers_.reset();
  }

  bool InputBindingsEditor::capture_event(const SDL_Event &event) {
    if(!capture_) return false;
    const char *name = nullptr;
    if(event.type == SDL_KEYDOWN) {
      if(event.key.repeat) return true;
      if(event.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
        cancel_capture();
        return true;
      }
      if(capture_->device != sdk::InputDevice::Keyboard) return true;
      name = sdk::physical_name(sdk::InputDevice::Keyboard, static_cast<uint16_t>(event.key.keysym.scancode));
    } else if(event.type == SDL_CONTROLLERBUTTONDOWN && capture_->device == sdk::InputDevice::Gamepad) {
      name = sdk::physical_name(sdk::InputDevice::Gamepad, event.cbutton.button);
    } else if(event.type == SDL_CONTROLLERDEVICEADDED && controllers_) {
      controllers_->add(event.cdevice.which);
      return false;
    } else {
      return false;
    }
    if(!name) {
      capture_error_ = "That control has no binding name; press another.";
      return true;
    }
    captured_ = name;
    return true;
  }

  bool InputBindingsEditor::draw(std::string &source, const fs::path &registry) {
    if(needs_parse_) parse(source, registry);
    bool changed = false;
    if(captured_ && capture_) {
      if(capture_->line == BindingIssue::no_line) document_.add(capture_->action, capture_->device, *captured_);
      else document_.set_physical(capture_->line, *captured_);
      edit(source);
      changed = true;
      cancel_capture();
    }
    captured_.reset();
    if(!registry_note_.empty()) ImGui::TextWrapped("%s", registry_note_.c_str());
    if(rows_.empty()) {
      ImGui::TextDisabled("No actions. Declare them in the game with SDK_INPUT_ACTIONS, or add rows with Show Text.");
    } else {
      SplitOptions options{"input split", "bindings", "problems"};
      options.min_first = ImGui::GetFrameHeight() * 4;
      options.min_second = ImGui::GetFrameHeight() * 2.5f;
      split_pane(split_, options, [&] { draw_table(source, changed); }, [&] { draw_issues(); });
    }
    draw_capture();
    return changed;
  }

  void InputBindingsEditor::draw_table(std::string &source, bool &changed) {
    // Edits wait until the table is drawn: they rebuild rows_, which the loop is reading.
    std::optional<std::pair<std::size_t, const char *>> chosen;
    std::optional<std::size_t> removed;
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY |
                                  ImGuiTableFlags_SizingStretchProp;
    if(!ImGui::BeginTable("bindings", 4, flags)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    // Names and fallbacks fit their text, so the binding columns get the rest of the width.
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Fallback", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Keyboard", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Gamepad", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();
    const auto &lines = document_.lines();
    for(std::size_t i = 0; i < rows_.size(); ++i) {
      const auto &row = rows_[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableNextRow(0, editor_list_row_height());
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(row.name.c_str());
      if(declared_ && !row.declared) ImGui::SetItemTooltip("The game does not declare this action.");
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      if(!row.declared) ImGui::TextDisabled("-");
      else if(row.fallback.empty()) ImGui::TextDisabled("none");
      else ImGui::TextUnformatted(row.fallback.c_str());
      ImGui::SetItemTooltip(row.declared ? "Declared in the game's code; read while the file binds nothing to this action."
                                         : "Only actions the game declares have a fallback button.");
      for(const auto device : sdk::input_devices) {
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(device_index(device)));
        const char *press = device == sdk::InputDevice::Keyboard ? "Press a key to bind" : "Press a controller button to bind";
        for(const auto line_index : row.bindings[device_index(device)]) {
          const auto &line = lines[line_index];
          ImGui::PushID(static_cast<int>(line_index));
          const auto &style = ImGui::GetStyle();
          const float buttons = ImGui::CalcTextSize("Press").x + ImGui::CalcTextSize("-").x + style.FramePadding.x * 4 + style.ItemSpacing.x * 2;
          ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 3, ImGui::GetContentRegionAvail().x - buttons));
          const bool unknown = line.kind == sdk::BindingLineKind::UnknownName;
          if(unknown) ImGui::PushStyleColor(ImGuiCol_Text, error_color);
          const bool open = ImGui::BeginCombo("##control", line.physical.c_str(), ImGuiComboFlags_HeightLarge);
          if(unknown) ImGui::PopStyleColor();
          if(unknown) ImGui::SetItemTooltip("Unknown name; choose one from the list.");
          if(open) {
            if(ImGui::IsWindowAppearing()) {
              filter_.clear();
              ImGui::SetKeyboardFocusHere();
            }
            filter_input("##filter", filter_);
            for(const auto &choice : choices(device)) {
              if(!filter_.empty() && !matches_filter(choice.name, filter_)) continue;
              const bool selected = line.kind == sdk::BindingLineKind::Binding && line.code == choice.code;
              if(ImGui::Selectable(choice.name, selected) && !selected) chosen.emplace(line_index, choice.name);
              if(selected && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
            }
            ImGui::EndCombo();
          }
          ImGui::SameLine();
          if(compact_button("Press")) start_capture({row.name, device, line_index});
          ImGui::SetItemTooltip("%s instead of %s.", press, line.physical.c_str());
          ImGui::SameLine();
          if(compact_button("-")) removed = line_index;
          ImGui::SetItemTooltip("Remove this binding.");
          ImGui::PopID();
        }
        if(compact_button("+")) start_capture({row.name, device, BindingIssue::no_line});
        ImGui::SetItemTooltip("%s to %s.", press, row.name.c_str());
        ImGui::PopID();
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
    if(chosen) document_.set_physical(chosen->first, chosen->second);
    else if(removed) document_.remove(*removed);
    else return;
    edit(source);
    changed = true;
  }

  void InputBindingsEditor::draw_issues() {
    if(issues_.empty()) {
      ImGui::TextDisabled("No problems. Save, then relaunch the game to apply the bindings.");
      return;
    }
    for(const auto &issue : issues_) {
      ImGui::PushStyleColor(ImGuiCol_Text, issue.warning ? warning_color : error_color);
      ImGui::TextUnformatted(issue.warning ? "Warning" : "Error");
      ImGui::PopStyleColor();
      ImGui::SameLine();
      ImGui::TextWrapped("%s", issue.message.c_str());
    }
  }

  void InputBindingsEditor::draw_capture() {
    // Opened here rather than at the button, so the popup ID does not depend on the table row's ID stack.
    if(capture_ && !ImGui::IsPopupOpen("Press a control")) ImGui::OpenPopup("Press a control");
    if(!ImGui::BeginPopupModal("Press a control", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if(!capture_) {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      return;
    }
    const bool keyboard = capture_->device == sdk::InputDevice::Keyboard;
    ImGui::Text("%s for %s.", keyboard ? "Press a key" : "Press a controller button", capture_->action.c_str());
    ImGui::TextDisabled("Esc cancels.");
    if(!keyboard && (!controllers_ || controllers_->open.empty())) ImGui::TextDisabled("No controller is connected.");
    if(!capture_error_.empty()) ImGui::TextColored(warning_color, "%s", capture_error_.c_str());
    if(ImGui::Button("Cancel")) cancel_capture();
    ImGui::EndPopup();
  }
}
