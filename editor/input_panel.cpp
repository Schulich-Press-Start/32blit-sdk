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
    const ImVec4 info_color(0.55f, 0.75f, 1.0f, 1.0f);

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

    float button_width(const char *label) { return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2; }

    // Moves the cursor down to the middle of a frame-height line, so a compact button keeps every line of the table
    // one frame high and its label on the baseline of the dropdowns and names beside it. The offset is whole pixels,
    // so the button's frame stays crisp.
    void to_line_middle() { ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::floor(ImGui::GetStyle().FramePadding.y * 0.5f)); }

    bool line_button(const char *label) {
      to_line_middle();
      return compact_button(label);
    }

    // Fits the longest blit::button_names name and the combo's arrow.
    float fallback_combo_width() {
      float widest = 0;
      for(const auto &entry : blit::button_names) widest = std::max(widest, ImGui::CalcTextSize(entry.name).x);
      return widest + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetFrameHeight();
    }

    // An item of the fallback dropdown: a button word for the file's row, or the code fallback (no file row).
    struct FallbackChoice {
      bool use_code;
      std::string button;
    };

    // Fallback dropdown: the code fallback first when the code declares the action, then none and every button.
    // `selected` is the file row's button word, or empty without a file row.
    std::optional<FallbackChoice> fallback_combo(const char *id, const std::string &preview, bool unknown, std::string_view selected,
                                                 const std::string *code, const char *tooltip) {
      ImGui::SetNextItemWidth(fallback_combo_width());
      if(unknown) ImGui::PushStyleColor(ImGuiCol_Text, error_color);
      const bool open = ImGui::BeginCombo(id, preview.c_str(), ImGuiComboFlags_HeightLarge);
      if(unknown) ImGui::PopStyleColor();
      if(tooltip) ImGui::SetItemTooltip("%s", tooltip);
      if(!open) return std::nullopt;
      std::optional<FallbackChoice> chosen;
      if(code) {
        const std::string label = "Code fallback (" + (code->empty() ? std::string(sdk::binding_fallback_none) : *code) + ")";
        if(ImGui::Selectable(label.c_str(), selected.empty()) && !selected.empty()) chosen = FallbackChoice{true, {}};
        ImGui::SetItemTooltip("Remove this file's fallback row, so the game reads the fallback its code declares.");
        ImGui::Separator();
      }
      const auto item = [&](const char *name) {
        const bool current = selected == name;
        if(ImGui::Selectable(name, current) && !current) chosen = FallbackChoice{false, name};
        if(current && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
      };
      item(sdk::binding_fallback_none.data());
      for(const auto &entry : blit::button_names) item(entry.name);
      ImGui::EndCombo();
      return chosen;
    }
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
    registry_error_ = false;
    try {
      std::ifstream input(registry);
      // Declaring actions in code is optional: fallback rows in the file declare them too.
      if(registry.empty() || !input) registry_note_ = "Actions declared in code with SDK_INPUT_ACTIONS appear once the game's registry is built.";
      else declared_ = read_declared_actions(nlohmann::json::parse(input));
    } catch(const std::exception &error) {
      declared_.reset();
      registry_note_ = error.what();
      registry_error_ = true;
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
    if(compact_button("+ Add action")) name_dialog_ = NameDialog{{}, {}, std::string(sdk::binding_fallback_none)};
    ImGui::SetItemTooltip("Add an action to this file with its fallback button, then bind keys and controller buttons to it.");
    if(!registry_note_.empty()) {
      if(registry_error_) ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
      else ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      ImGui::TextWrapped("%s", registry_note_.c_str());
      ImGui::PopStyleColor();
    }
    if(rows_.empty()) {
      ImGui::TextDisabled("No actions yet. Use + Add action to create one, then bind keys and controller buttons to it.");
    } else {
      SplitOptions options{"input split", "bindings", "problems"};
      options.min_first = ImGui::GetFrameHeight() * 4;
      options.min_second = ImGui::GetFrameHeight() * 2.5f;
      split_pane(split_, options, [&] { draw_table(source, changed); }, [&] { draw_issues(); });
    }
    draw_capture();
    draw_name_dialog(source, changed);
    return changed;
  }

  void InputBindingsEditor::draw_table(std::string &source, bool &changed) {
    // Edits wait until the table is drawn: they rebuild rows_, which the loop is reading.
    std::optional<std::pair<std::size_t, const char *>> chosen;
    std::optional<std::size_t> removed;
    std::optional<std::pair<std::string, FallbackChoice>> fallback;
    std::optional<std::size_t> fallback_row;
    std::optional<std::string> removed_action;
    const auto &style = ImGui::GetStyle();
    static constexpr const char *headers[] = {"Action", "Fallback button", "Keyboard", "Gamepad"};
    static constexpr const char *header_tips[] = {
      "Action names the game reads with input.action(\"name\").",
      "The 32blit button an action reads on every device while no key or controller button below binds it. "
      "\"file\": set by this file; \"code\": declared in the game's code. The file wins.",
      "Keys that trigger the action in the desktop build; they replace the fallback button there.",
      "Controller buttons that trigger the action in the desktop build; they replace the fallback button there."};
    // Fixed columns fit their content, so the binding columns share the rest of the width.
    const float menu_width = button_width("...");
    float name_width = ImGui::CalcTextSize(headers[0]).x;
    for(const auto &row : rows_) name_width = std::max(name_width, ImGui::CalcTextSize(row.name.c_str()).x);
    const float action_width = name_width + style.ItemSpacing.x + menu_width;
    const float fallback_width = std::max(ImGui::CalcTextSize(headers[1]).x,
                                          fallback_combo_width() + style.ItemSpacing.x + ImGui::CalcTextSize("code").x);
    // A binding line needs a readable dropdown, Press and remove; narrower panels scroll sideways instead of clipping.
    const float binding_width = ImGui::GetFontSize() * 5 + button_width("Press") + compact_square_size() + style.ItemSpacing.x * 2;
    const float table_width = action_width + fallback_width + binding_width * 2 + style.CellPadding.x * 8;
    const float inner_width = ImGui::GetContentRegionAvail().x - style.ScrollbarSize < table_width ? table_width : 0.0f;
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    if(!ImGui::BeginTable("bindings", 4, flags, ImVec2(0, 0), inner_width)) return;
    ImGui::TableSetupScrollFreeze(1, 1);
    ImGui::TableSetupColumn(headers[0], ImGuiTableColumnFlags_WidthFixed, action_width);
    ImGui::TableSetupColumn(headers[1], ImGuiTableColumnFlags_WidthFixed, fallback_width);
    ImGui::TableSetupColumn(headers[2], ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(headers[3], ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for(int column = 0; column < 4; ++column) {
      ImGui::TableSetColumnIndex(column);
      ImGui::TableHeader(headers[column]);
      ImGui::SetItemTooltip("%s", header_tips[column]);
    }
    const auto &lines = document_.lines();
    for(std::size_t i = 0; i < rows_.size(); ++i) {
      const auto &row = rows_[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableNextRow(0, editor_list_row_height());

      ImGui::TableNextColumn();
      const float cell_x = ImGui::GetCursorPosX();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(row.name.c_str());
      const bool in_file = row.fallback_line || !row.bindings[0].empty() || !row.bindings[1].empty();
      ImGui::SetItemTooltip("%s", !row.declared ? "Declared by this file."
                                  : in_file      ? "Declared in the game's code and bound in this file."
                                                 : "Declared in the game's code; this file does not name it yet.");
      ImGui::SameLine();
      ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), cell_x + action_width - menu_width));
      if(line_button("...")) ImGui::OpenPopup("action menu");
      ImGui::SetItemTooltip("Rename or delete %s.", row.name.c_str());
      if(ImGui::BeginPopup("action menu")) {
        if(ImGui::MenuItem("Rename...")) name_dialog_ = NameDialog{row.name, row.name, {}};
        if(ImGui::MenuItem(row.declared ? "Remove from file" : "Delete action", nullptr, false, in_file)) removed_action = row.name;
        if(row.declared) ImGui::SetItemTooltip("Deletes this action's rows from the file; the game's code still declares it.");
        ImGui::EndPopup();
      }

      ImGui::TableNextColumn();
      const auto *file_row = row.fallback_line ? &lines[*row.fallback_line] : nullptr;
      const std::string code_preview = row.code_fallback.empty() ? std::string(sdk::binding_fallback_none) : row.code_fallback;
      const std::string preview = file_row ? file_row->physical : row.declared ? code_preview : std::string(sdk::binding_fallback_none);
      const bool unknown = file_row && file_row->kind == sdk::BindingLineKind::UnknownButton;
      const std::string tip = unknown          ? "Unknown button; choose one from the list."
                              : file_row && row.declared ? "Set by this file; the game's code declares " + code_preview + "."
                              : file_row       ? "Set by this file."
                              : row.declared   ? "Declared in the game's code. Choose a button to set it in this file instead."
                                               : "No fallback row: the game reads no button unless its code gives one.";
      if(auto choice = fallback_combo("##fallback", preview, unknown, file_row && !unknown ? std::string_view(file_row->physical) : std::string_view(),
                                      row.declared ? &row.code_fallback : nullptr, tip.c_str())) {
        fallback.emplace(row.name, std::move(*choice));
        fallback_row = row.fallback_line;
      }
      ImGui::SameLine();
      ImGui::TextDisabled("%s", file_row ? "file" : row.declared ? "code" : "");

      for(const auto device : sdk::input_devices) {
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(device_index(device)));
        const bool keyboard = device == sdk::InputDevice::Keyboard;
        for(const auto line_index : row.bindings[device_index(device)]) {
          const auto &line = lines[line_index];
          ImGui::PushID(static_cast<int>(line_index));
          const float buttons = button_width("Press") + compact_square_size() + style.ItemSpacing.x * 2;
          ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 3, ImGui::GetContentRegionAvail().x - buttons));
          const bool unknown_name = line.kind == sdk::BindingLineKind::UnknownName;
          if(unknown_name) ImGui::PushStyleColor(ImGuiCol_Text, error_color);
          const bool open = ImGui::BeginCombo("##control", line.physical.c_str(), ImGuiComboFlags_HeightLarge);
          if(unknown_name) ImGui::PopStyleColor();
          if(unknown_name) ImGui::SetItemTooltip("Unknown name; choose one from the list.");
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
          if(line_button("Press")) start_capture({row.name, device, line_index});
          ImGui::SetItemTooltip("%s to use instead of %s.", keyboard ? "Press a key" : "Press a controller button", line.physical.c_str());
          ImGui::SameLine();
          to_line_middle();
          if(remove_button("##remove")) removed = line_index;
          ImGui::SetItemTooltip("Remove %s from %s.", line.physical.c_str(), row.name.c_str());
          ImGui::PopID();
        }
        if(line_button(keyboard ? "+ Key" : "+ Button")) start_capture({row.name, device, BindingIssue::no_line});
        ImGui::SetItemTooltip("%s to add to %s.", keyboard ? "Press a key" : "Press a controller button", row.name.c_str());
        ImGui::PopID();
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
    if(chosen) document_.set_physical(chosen->first, chosen->second);
    else if(removed) document_.remove(*removed);
    else if(fallback && fallback->second.use_code) document_.remove(*fallback_row);
    else if(fallback) document_.set_fallback(fallback->first, fallback->second.button);
    else if(removed_action) document_.remove_action(*removed_action);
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
      const bool error = issue.level == BindingIssue::Level::Error, warning = issue.level == BindingIssue::Level::Warning;
      ImGui::PushStyleColor(ImGuiCol_Text, error ? error_color : warning ? warning_color : info_color);
      ImGui::TextUnformatted(error ? "Error" : warning ? "Warning" : "Note");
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

  void InputBindingsEditor::draw_name_dialog(std::string &source, bool &changed) {
    // One popup ID for both titles, opened outside the table like the capture popup.
    static constexpr const char *id = "###action name";
    if(name_dialog_ && !ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
    const bool adding = !name_dialog_ || name_dialog_->from.empty();
    if(!ImGui::BeginPopupModal(adding ? "Add action###action name" : "Rename action###action name", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) return;
    if(!name_dialog_) {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      return;
    }
    auto &dialog = *name_dialog_;
    if(dialog.focus) {
      ImGui::SetKeyboardFocusHere();
      dialog.focus = false;
    }
    ImGui::SetNextItemWidth(fallback_combo_width() * 1.5f);
    const bool entered = ImGui::InputTextWithHint("Name", "jump", &dialog.name, ImGuiInputTextFlags_EnterReturnsTrue);
    if(adding) {
      if(auto choice = fallback_combo("Fallback button", dialog.fallback, false, dialog.fallback, nullptr,
                                      "The 32blit button the action reads on every device until a key or controller button binds it."))
        dialog.fallback = std::move(choice->button);
    }
    const auto problem = action_name_problem(dialog.name, rows_, dialog.from);
    if(!dialog.name.empty() && !problem.empty()) ImGui::TextColored(warning_color, "%s", problem.c_str());
    const bool declared = !adding && declared_ && std::any_of(declared_->begin(), declared_->end(), [&](const DeclaredAction &action) {
      return action.name == dialog.from;
    });
    if(declared) ImGui::TextDisabled("The game's code declares '%s'; rename it there too.", dialog.from.c_str());
    const bool ready = problem.empty() && dialog.name != dialog.from;
    ImGui::BeginDisabled(!ready);
    const bool confirm = ImGui::Button(adding ? "Add" : "Rename") || (entered && ready);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool cancel = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if(confirm) {
      if(adding) document_.set_fallback(dialog.name, dialog.fallback);
      else document_.rename_action(dialog.from, dialog.name);
      edit(source);
      changed = true;
    }
    if(confirm || cancel) {
      name_dialog_.reset();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}
