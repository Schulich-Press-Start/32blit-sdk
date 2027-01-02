#include "editor_app.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <stdexcept>

namespace editor {
  namespace {
    using Json = nlohmann::json;

    bool console_name(const std::string &name) {
      return !name.empty() && name.find_first_of(". \t\r\n") == std::string::npos;
    }

    const char *description(Operation op) {
      switch(op) {
        case Operation::Connect: return "Connect";
        case Operation::Disconnect: return "Disconnect";
        case Operation::Entities: return "List entities";
        case Operation::Components: return "List component types";
        case Operation::Get: return "Read component";
        case Operation::Set: return "Apply field";
        case Operation::Ragdoll: return "Ragdoll";
        case Operation::Console: return "Console";
        case Operation::Pause: return "Pause";
        case Operation::Step: return "Step";
        case Operation::Resume: return "Resume";
      }
      return "Bridge request";
    }
  }

  void Editor::draw_live() {
    if(!has_world_) {
      ImGui::TextWrapped("Play or attach to a running game with a World to inspect live entities.");
      return;
    }
    ImGui::TextDisabled("Temporary changes only");
    ImGui::BeginDisabled(busy_);
    draw_entity_picker();
    if(selected_ >= 0) draw_component_fields(entities_[selected_]);
    ImGui::EndDisabled();
  }

  void Editor::draw_tools() {
    constexpr const char *tools[] = {"Console", "Build / Game Log"};
    ImGui::SetNextItemWidth(200);
    ImGui::Combo("##bottom tool", &tool_, tools, IM_ARRAYSIZE(tools));
    ImGui::Separator();
    if(tool_ == 0) draw_console();
    else {
      project_.draw_log();
      log_frame_ = ImGui::GetFrameCount();
      log_drawn_ms_ = frame_clock_ms();
    }
  }

  // The log is the second choice in Tools.
  void Editor::show_log() {
    tool_ = 1;
    workspace_.show(Workspace::ToolsPanel);
  }

  void Editor::draw_attach_dialog(bool show_attach) {
    constexpr const char *attach = "Attach to Running Game";
    if(show_attach) {
      attach_address_ = address_;
      feedback_.clear();
      ImGui::OpenPopup(attach);
    }
    if(ImGui::BeginPopupModal(attach, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      if(connected_) ImGui::CloseCurrentPopup();
      else {
        ImGui::TextUnformatted("Enter the local bridge address for the running game.");
        ImGui::BeginDisabled(busy_);
        if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        const bool enter = ImGui::InputText("##bridge address", &attach_address_, ImGuiInputTextFlags_EnterReturnsTrue);
        if(ImGui::Button("Attach") || enter) connect(attach_address_);
        ImGui::SameLine();
        if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndDisabled();
        if(busy_) ImGui::TextDisabled("Connecting...");
        else if(!feedback_.empty()) ImGui::TextWrapped("%s", feedback_.c_str());
      }
      ImGui::EndPopup();
    }
  }

  // The scene a player previews: the selected scene, or the project's start scene while a map or nothing is selected.
  const std::string &Editor::preview_scene_path() const {
    const auto *selected = scene_context();
    return selected && !selected->map_only() ? selected->path() : project_.scene();
  }

  void Editor::start_game(Project::Launch mode) {
    if(ask_for_3d(mode)) return;
    auto_connect_ = mode != Project::Launch::PackagedGame;
    if(mode == Project::Launch::Dev) {
      prepare_host_tools();
      project_.set_host_tools(std::filesystem::u8path(host_sdk_), host_python_);
    }
    project_.start(mode, address_, preview_scene_path());
  }

  void Editor::save_then_run(const char *command, const std::function<void()> &start) {
    save_problems_ = commands_.save_then_run(start);
    stopped_command_ = command;
    if(!save_problems_.empty()) ImGui::OpenPopup("Unsaved files");
  }

  void Editor::draw_save_problems() {
    center_creation_popup(38.0f, ImGuiCond_Always);
    if(!ImGui::BeginPopupModal("Unsaved files", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("%s did not start, because %s could not be saved. Your edits are still open in the editor.",
                       stopped_command_, save_problems_.size() == 1 ? "this file" : "these files");
    ImGui::Separator();
    for(const auto &problem : save_problems_) {
      ImGui::PushID(&problem);
      if(compact_button("Show")) {
        problem.show();
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      ImGui::TextWrapped("%s", problem.path.c_str());
      ImGui::PushStyleColor(ImGuiCol_Text, warning_text_color());
      ImGui::TextWrapped("%s", problem.message.empty() ? "The file could not be saved." : problem.message.c_str());
      ImGui::PopStyleColor();
      ImGui::Spacing();
      ImGui::PopID();
    }
    ImGui::Separator();
    if(ImGui::Button("Close")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  void Editor::submit(Request request) {
    if(!busy_ && client_.submit(std::move(request))) busy_ = true;
  }

  void Editor::connect(const std::string &address) {
    if(const auto port = bridge_port(address)) {
      feedback_.clear();
      submit({Operation::Connect, {}, *port});
    } else {
      feedback_ = "Enter 127.0.0.1:<port>, with a port from 1 to 65535.";
    }
  }

  void Editor::clear_selection() {
    selected_ = -1;
    component_.clear();
    fields_.clear();
    loaded_ = false;
  }

  void Editor::disconnected() {
    connected_ = has_world_ = paused_ = false;
    title_.clear();
    entities_.clear();
    schemas_.clear();
    clear_selection();
  }

  void Editor::get_component() {
    fields_.clear();
    loaded_ = false;
    if(selected_ >= 0 && !entities_[selected_].name.empty() && !component_.empty())
      submit({Operation::Get, entities_[selected_].name + '.' + component_});
  }

  void Editor::update_entities(const Json &list) {
    if(!list.is_array()) throw std::invalid_argument("expected an entity list");
    std::vector<EntityRow> next;
    next.reserve(list.size());
    int selection = -1;
    const EntityRow *previous = selected_ < 0 ? nullptr : &entities_[selected_];
    for(const auto &item : list) {
      EntityRow entity{item.at("index").get<int>(), {}, {}, item.at("components").get<std::vector<std::string>>()};
      const auto &name = item.at("name");
      if(!name.is_null()) entity.name = name.get<std::string>();
      entity.label = "#" + std::to_string(entity.index) + "  ";
      if(entity.name.empty()) entity.label += "(unnamed)";
      else if(entity.name.find_first_of("\r\n\t") != std::string::npos) entity.label += name.dump();
      else entity.label += entity.name;
      if(previous && entity.index == previous->index && entity.name == previous->name)
        selection = static_cast<int>(next.size());
      next.push_back(std::move(entity));
    }
    entities_ = std::move(next);
    std::vector<std::string> ragdolls;
    for(const auto &entity : entities_)
      if(console_name(entity.name) && std::find(entity.components.begin(), entity.components.end(), "Ragdoll3D") != entity.components.end())
        ragdolls.push_back(entity.name);
    three_d_.running_ragdolls().set_entities(std::move(ragdolls));
    if(selection < 0) {
      clear_selection();
      return;
    }
    select_entity(selection);
  }

  void Editor::update_fields(const Json &values) {
    if(!values.is_object()) throw std::invalid_argument("expected a component object");
    const auto schema = std::find_if(schemas_.begin(), schemas_.end(), [&](const Json &item) {
      return item.at("name") == component_;
    });
    const auto *types = schema != schemas_.end() ? &schema->at("fields") : nullptr;
    std::vector<Field> next;
    next.reserve(values.size());
    for(auto item = values.begin(); item != values.end(); ++item) {
      Field field{item.key(), "unknown", item->is_string() ? item->get<std::string>() : item->dump(), {}};
      if(types) {
        const auto type = std::find_if(types->begin(), types->end(), [&](const Json &entry) {
          return entry.at("name") == field.name;
        });
        if(type != types->end()) field.type = type->at("type").get<std::string>();
      }
      if(field.editable()) field.draft = field.value;
      next.push_back(std::move(field));
    }
    fields_ = std::move(next);
    loaded_ = true;
  }

  void Editor::receive(Reply &reply) {
    busy_ = false;
    const auto op = reply.operation;
    if(!reply.transport_error.empty() || op == Operation::Disconnect) {
      disconnected();
      feedback_ = reply.transport_error.empty() ? "Disconnected." : std::move(reply.transport_error);
      return;
    }
    auto &data = reply.data;
    try {
      if(!data.at("ok").get<bool>()) {
        feedback_ = std::string(description(op)) + " failed: " + data.at("error").get<std::string>();
        if(data.contains("file")) feedback_ += " (" + data.at("file").get<std::string>() + ')';
        if(data.contains("line")) feedback_ += " at line " + data.at("line").dump();
        if(op == Operation::Components) submit({Operation::Entities});
        if(op == Operation::Ragdoll) three_d_.running_ragdolls().replied(data.at("error").get<std::string>());
        return;
      }
      paused_ = data.at("paused").get<bool>();
      switch(op) {
        case Operation::Connect:
          connected_ = true;
          has_world_ = data.at("world").get<bool>();
          title_ = data.at("title").get<std::string>();
          if(has_world_) submit({Operation::Components});
          break;
        case Operation::Components:
          schemas_ = std::move(data.at("components"));
          submit({Operation::Entities});
          break;
        case Operation::Entities:
          update_entities(data.at("entities"));
          break;
        case Operation::Get:
          update_fields(data.at("value"));
          break;
        case Operation::Set:
          feedback_ = "Applied " + applied_path_ + '.';
          if(renamed_to_) {
            // Name.value is the addressing key for get and console.
            entities_[selected_].name = std::move(*renamed_to_);
            renamed_to_.reset();
            submit({Operation::Entities});
          } else {
            get_component();
          }
          break;
        case Operation::Ragdoll:
          three_d_.running_ragdolls().replied({});
          // The Live panel may be showing the same component.
          if(!three_d_.running_ragdolls().busy() && component_ == "Ragdoll3D") get_component();
          break;
        case Operation::Console:
          feedback_ = "Console OK: " + sent_command_;
          submit({Operation::Entities});
          break;
        case Operation::Pause:
          feedback_ = "Paused.";
          get_component();
          break;
        case Operation::Step:
          feedback_ = "Advanced one 10 ms update.";
          get_component();
          break;
        case Operation::Resume:
          feedback_ = "Resumed.";
          break;
        case Operation::Disconnect:
          break;
      }
    } catch(const std::exception &error) {
      feedback_ = std::string(description(op)) + ": invalid bridge response: " + error.what();
    }
  }

  void Editor::select_entity(int index) {
    selected_ = index;
    const auto &types = entities_[index].components;
    if(std::find(types.begin(), types.end(), component_) == types.end())
      component_ = types.empty() ? std::string{} : types.front();
    get_component();
  }

  void Editor::draw_entity_picker() {
    if(entities_.empty()) { ImGui::TextDisabled("No entities."); return; }
    ImGui::TextUnformatted("Entity");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##entity picker", nullptr, ImGuiComboFlags_CustomPreview)) {
      ImGuiListClipper clipper;
      clipper.Begin(static_cast<int>(entities_.size()));
      if(selected_ >= 0 && ImGui::IsWindowAppearing()) clipper.IncludeItemByIndex(selected_);
      while(clipper.Step()) for(int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
        const auto &row = entities_[i];
        ImGui::PushID(row.index);
        // Entity names are literal text, not ImGui labels (## or ###).
        if(literal_selectable("##entity", row.label.c_str(), i == selected_) && i != selected_) select_entity(i);
        if(i == selected_) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if(ImGui::BeginComboPreview()) {
      ImGui::TextUnformatted(selected_ < 0 ? "Select an entity" : entities_[selected_].label.c_str());
      ImGui::EndComboPreview();
    }
  }

  void Editor::apply_field(const EntityRow &row, const Field &field) {
    const auto &value = field.draft;
    if(value.empty() || value.find_first_of("\r\n") != std::string::npos ||
       value.front() == ' ' || value.front() == '\t' || value.back() == ' ' || value.back() == '\t') {
      feedback_ = "The console requires a nonempty, trimmed, single-line value.";
      return;
    }
    applied_path_ = row.name + '.' + component_ + '.' + field.name;
    renamed_to_.reset();
    if(component_ == "Name" && field.name == "value") renamed_to_ = value;
    submit({Operation::Set, "set " + applied_path_ + ' ' + value});
  }

  void Editor::draw_component_fields(const EntityRow &row) {
    ImGui::Spacing();
    if(row.components.empty()) {
      ImGui::TextDisabled("No components.");
      return;
    }
    ImGui::TextUnformatted("Component");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##component picker", component_.c_str())) {
      for(const auto &type : row.components) {
        const bool active = component_ == type;
        if(ImGui::Selectable(type.c_str(), active) && !active) {
          component_ = type;
          get_component();
        }
        if(active) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    if(row.name.empty()) {
      ImGui::TextWrapped("The bridge can only read component values by entity name.");
      return;
    }
    const bool can_edit = console_name(row.name);
    if(!can_edit) ImGui::TextWrapped("This entity name cannot be addressed by the console. Values are read-only.");
    if(loaded_ && fields_.empty()) ImGui::TextDisabled("No reflected fields.");
    for(auto &field : fields_) {
      ImGui::PushID(field.name.c_str());
      ImGui::Text("%s (%s)", field.name.c_str(), field.type.c_str());
      if(can_edit && field.editable()) {
        const float apply_width = ImGui::CalcTextSize("Apply").x + 2 * ImGui::GetStyle().FramePadding.x;
        ImGui::SetNextItemWidth(-apply_width - ImGui::GetStyle().ItemSpacing.x);
        const bool enter = ImGui::InputText("##field value", &field.draft, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        const bool changed = field.draft != field.value;
        ImGui::BeginDisabled(busy_ || !changed);
        const bool apply = ImGui::Button("Apply");
        ImGui::EndDisabled();
        if(!busy_ && changed && (apply || enter)) apply_field(row, field);
        if(changed) ImGui::TextDisabled("Current: %s", field.value.c_str());
      } else {
        ImGui::TextWrapped("%s (read-only)", field.value.c_str());
      }
      ImGui::PopID();
    }
  }

  void Editor::draw_console() {
    ImGui::SeparatorText("Console");
    ImGui::BeginDisabled(busy_ || !has_world_);
    const float send_width = ImGui::CalcTextSize("Send").x + 2 * ImGui::GetStyle().FramePadding.x;
    ImGui::SetNextItemWidth(-send_width - ImGui::GetStyle().ItemSpacing.x);
    const bool enter = ImGui::InputTextWithHint("##console command", "set entity.Component.field value", &command_,
                                               ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if((ImGui::Button("Send") || enter) && !command_.empty()) {
      sent_command_ = command_;
      submit({Operation::Console, command_});
    }
    ImGui::EndDisabled();
    if(!feedback_.empty()) ImGui::InputTextMultiline("##console output", feedback_.data(), feedback_.size() + 1,
                                                    ImGui::GetContentRegionAvail(), ImGuiInputTextFlags_ReadOnly);
  }
}
