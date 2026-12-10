#include "bindings_document.hpp"

#include <algorithm>
#include <stdexcept>

namespace editor {
  namespace {
    std::size_t device_index(sdk::InputDevice device) { return device == sdk::InputDevice::Keyboard ? 0 : 1; }

    std::string row_text(std::string_view action, sdk::InputDevice device, std::string_view physical) {
      std::string text(action);
      text += ' ';
      text += sdk::input_device_name(device);
      text += ' ';
      text += physical;
      return text;
    }

    std::string line_label(std::size_t line) { return "Line " + std::to_string(line + 1) + ": "; }
  }

  std::optional<std::vector<DeclaredAction>> read_declared_actions(const nlohmann::json &registry) {
    const auto found = registry.find("actions");
    if(found == registry.end()) return std::nullopt;
    if(!found->is_array()) throw std::runtime_error("registry.json: expected an actions array.");
    std::vector<DeclaredAction> actions;
    for(const auto &entry : *found) {
      const auto name = entry.is_object() ? entry.find("name") : entry.end();
      const auto fallback = entry.is_object() ? entry.find("fallback") : entry.end();
      if(name == entry.end() || !name->is_string() || name->get_ref<const std::string &>().empty() ||
         fallback == entry.end() || !(fallback->is_string() || fallback->is_null()))
        throw std::runtime_error("registry.json: each action needs a name and a fallback button name or null.");
      DeclaredAction action{name->get<std::string>(), fallback->is_string() ? fallback->get<std::string>() : std::string()};
      blit::Button button{};
      if(!action.fallback.empty() && !sdk::button_from_name(action.fallback, button))
        throw std::runtime_error("registry.json: unknown fallback button '" + action.fallback + "' for action '" +
                                 action.name + "'. Rebuild the registry with this SDK.");
      actions.push_back(std::move(action));
    }
    // A game that declares nothing names its actions only in code, so there is nothing to check rows against.
    if(actions.empty()) return std::nullopt;
    return actions;
  }

  BindingsDocument::BindingsDocument(std::string_view text) {
    for(;;) {
      const auto end = text.find('\n');
      lines_.push_back(parse(std::string(text.substr(0, end))));
      if(end == text.npos) break;
      text.remove_prefix(end + 1);
    }
  }

  BindingsDocument::Line BindingsDocument::parse(std::string text) {
    Line line;
    line.text = std::move(text);
    const auto parsed = sdk::parse_binding_line(line.text);
    line.kind = parsed.kind;
    line.device = parsed.device;
    line.code = parsed.code;
    line.action = parsed.action;
    line.physical = parsed.physical;
    line.error = parsed.error;
    return line;
  }

  std::string BindingsDocument::text() const {
    std::string text;
    for(std::size_t i = 0; i < lines_.size(); ++i) {
      if(i) text += '\n';
      text += lines_[i].text;
    }
    return text;
  }

  void BindingsDocument::set_physical(std::size_t line, std::string_view physical) {
    auto &row = lines_.at(line);
    row = parse(row_text(row.action, row.device, physical));
  }

  std::size_t BindingsDocument::add(std::string_view action, sdk::InputDevice device, std::string_view physical) {
    // After the action's last row keeps an action's alternatives together; otherwise before the final empty line,
    // which is the file's trailing line feed.
    std::size_t at = lines_.size() - (lines_.back().text.empty() ? 1 : 0);
    for(std::size_t i = lines_.size(); i-- > 0;) {
      if(lines_[i].row() && lines_[i].action == action) {
        at = i + 1;
        break;
      }
    }
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(at), parse(row_text(action, device, physical)));
    // A file without a final line feed gains one, so the new row never runs into the next added row.
    if(lines_.back().row()) lines_.push_back(parse({}));
    return at;
  }

  void BindingsDocument::remove(std::size_t line) {
    lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(line));
    if(lines_.empty()) lines_.push_back(parse({}));
  }

  std::vector<ActionRow> action_rows(const BindingsDocument &document,
                                     const std::optional<std::vector<DeclaredAction>> &declared) {
    std::vector<ActionRow> rows;
    const auto find = [&](std::string_view name) {
      return std::find_if(rows.begin(), rows.end(), [&](const ActionRow &row) { return row.name == name; });
    };
    if(declared) {
      for(const auto &action : *declared) {
        if(find(action.name) != rows.end()) continue;
        ActionRow row;
        row.name = action.name;
        row.declared = true;
        row.fallback = action.fallback;
        rows.push_back(std::move(row));
      }
    }
    const auto &lines = document.lines();
    for(std::size_t i = 0; i < lines.size(); ++i) {
      if(!lines[i].row()) continue;
      auto row = find(lines[i].action);
      if(row == rows.end()) {
        rows.push_back({lines[i].action});
        row = rows.end() - 1;
      }
      row->bindings[device_index(lines[i].device)].push_back(i);
    }
    return rows;
  }

  std::vector<BindingIssue> validate_bindings(const BindingsDocument &document,
                                              const std::optional<std::vector<DeclaredAction>> &declared) {
    std::vector<BindingIssue> issues;
    const auto &lines = document.lines();
    std::vector<std::string> undeclared_seen;
    for(std::size_t i = 0; i < lines.size(); ++i) {
      const auto &line = lines[i];
      if(line.kind == sdk::BindingLineKind::BadSyntax) {
        issues.push_back({i, false, line_label(i) + line.error + " The game will not load this file."});
        continue;
      }
      if(!line.row()) continue;
      if(line.kind == sdk::BindingLineKind::UnknownName) {
        issues.push_back({i, false, line_label(i) + (line.device == sdk::InputDevice::Keyboard ? "Unknown key '" : "Unknown controller button '") +
                                        line.physical + "'. The game will not load this file."});
      }
      if(declared && std::none_of(declared->begin(), declared->end(), [&](const DeclaredAction &action) { return action.name == line.action; }) &&
         std::find(undeclared_seen.begin(), undeclared_seen.end(), line.action) == undeclared_seen.end()) {
        undeclared_seen.push_back(line.action);
        issues.push_back({i, true, line_label(i) + "The game does not declare '" + line.action + "', so it may never read it."});
      }
      if(line.kind != sdk::BindingLineKind::Binding) continue;
      for(std::size_t j = 0; j < i; ++j) {
        const auto &other = lines[j];
        if(other.kind != sdk::BindingLineKind::Binding || other.device != line.device || other.code != line.code) continue;
        if(other.action == line.action) {
          issues.push_back({i, true, line_label(i) + "Repeats line " + std::to_string(j + 1) + "."});
          break;
        }
        issues.push_back({i, true, line_label(i) + "'" + line.physical + "' also triggers '" + other.action + "' (line " +
                                       std::to_string(j + 1) + ")."});
        break;
      }
    }
    return issues;
  }
}
