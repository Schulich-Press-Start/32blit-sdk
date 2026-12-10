#include "../bindings_document.hpp"
#include "check.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
  using Json = nlohmann::json;
  using editor::BindingsDocument;
  using sdk::InputDevice;

  bool has_issue(const std::vector<editor::BindingIssue> &issues, std::size_t line, bool warning, const char *text) {
    return std::any_of(issues.begin(), issues.end(), [&](const editor::BindingIssue &issue) {
      return issue.line == line && issue.warning == warning && issue.message.find(text) != std::string::npos;
    });
  }

  void edits_keep_comments_unknown_lines_and_spacing_byte_for_byte() {
    const std::string text = "# player\n\njump\tkeyboard   Space\n  # indented\nnot a binding row at all\njump gamepad a\nmenu keyboard Escape";
    BindingsDocument document(text);
    CHECK(document.text() == text);

    document.set_physical(5, "b");
    CHECK(document.text() == "# player\n\njump\tkeyboard   Space\n  # indented\nnot a binding row at all\njump gamepad b\nmenu keyboard Escape");
    // A new row follows the action's last row; a file without a final line feed gains one only at the end.
    CHECK(document.add("jump", InputDevice::Keyboard, "Left Shift") == 6);
    CHECK(document.add("roll", InputDevice::Gamepad, "x") == 8);
    CHECK(document.text() == "# player\n\njump\tkeyboard   Space\n  # indented\nnot a binding row at all\njump gamepad b\n"
                             "jump keyboard Left Shift\nmenu keyboard Escape\nroll gamepad x\n");
    document.remove(2);
    CHECK(document.text() == "# player\n\n  # indented\nnot a binding row at all\njump gamepad b\n"
                             "jump keyboard Left Shift\nmenu keyboard Escape\nroll gamepad x\n");
    CHECK(BindingsDocument(document.text()).text() == document.text());
  }

  void adding_to_an_empty_file_ends_it_with_a_line_feed() {
    BindingsDocument empty;
    empty.add("jump", InputDevice::Keyboard, "Space");
    CHECK(empty.text() == "jump keyboard Space\n");
    BindingsDocument with_feed("# only a comment\n");
    with_feed.add("jump", InputDevice::Gamepad, "a");
    CHECK(with_feed.text() == "# only a comment\njump gamepad a\n");
    with_feed.remove(1);
    with_feed.remove(0);
    CHECK(with_feed.text().empty());
  }

  void rows_list_declared_actions_first_with_fallbacks_then_file_only_actions() {
    const BindingsDocument document("dash keyboard X\njump keyboard Space\njump gamepad a\n");
    const std::vector<editor::DeclaredAction> declared{{"jump", "A"}, {"pause", "MENU"}, {"photo", ""}};
    const auto rows = editor::action_rows(document, declared);
    CHECK(rows.size() == 4);
    CHECK(rows[0].name == "jump" && rows[0].declared && rows[0].fallback == "A");
    CHECK(rows[0].bindings[0] == std::vector<std::size_t>{1} && rows[0].bindings[1] == std::vector<std::size_t>{2});
    CHECK(rows[1].name == "pause" && rows[1].bindings[0].empty() && rows[1].bindings[1].empty());
    CHECK(rows[2].name == "photo" && rows[2].declared && rows[2].fallback.empty());
    CHECK(rows[3].name == "dash" && !rows[3].declared && rows[3].bindings[0] == std::vector<std::size_t>{0});
    CHECK(editor::action_rows(document, std::nullopt).size() == 2);
  }

  void validation_reports_errors_and_warnings_on_their_lines() {
    const BindingsDocument document(
      "jump keyboard Space\n"
      "jump keyboard space\n"
      "dash keyboard Space\n"
      "jump gamepad Space\n"
      "jump mouse Left\n"
      "roll keyboard Z\n");
    const std::vector<editor::DeclaredAction> declared{{"jump", "A"}, {"dash", ""}};
    const auto issues = editor::validate_bindings(document, declared);
    CHECK(has_issue(issues, 1, true, "Repeats line 1"));
    CHECK(has_issue(issues, 2, true, "also triggers 'jump'"));
    CHECK(has_issue(issues, 3, false, "Unknown controller button 'Space'"));
    CHECK(has_issue(issues, 4, false, "Expected device"));
    CHECK(has_issue(issues, 5, true, "does not declare 'roll'"));
    CHECK(issues.size() == 5);
    // Without declarations there is nothing to compare actions with.
    CHECK(!has_issue(editor::validate_bindings(document, std::nullopt), 5, true, "does not declare"));
    CHECK(editor::validate_bindings(BindingsDocument("# fine\njump keyboard Space\njump gamepad a\n"), declared).empty());
  }

  void declared_actions_come_from_the_registry_actions_array() {
    CHECK(!editor::read_declared_actions(Json{{"version", 1}, {"components", Json::object()}}));
    CHECK(!editor::read_declared_actions(Json{{"actions", Json::array()}}));
    const auto actions = editor::read_declared_actions(Json::parse(
      R"({"actions": [{"name": "jump", "fallback": "A"}, {"name": "photo", "fallback": null}]})"));
    CHECK(actions && actions->size() == 2);
    CHECK((*actions)[0].name == "jump" && (*actions)[0].fallback == "A");
    CHECK((*actions)[1].name == "photo" && (*actions)[1].fallback.empty());
    for(const char *bad : {R"({"actions": {}})", R"({"actions": [{"name": "jump"}]})", R"({"actions": [{"name": "", "fallback": null}]})",
                           R"({"actions": [{"name": "jump", "fallback": "TRIGGER"}]})"})
      CHECK(editor::test::throws<std::runtime_error>([&] { editor::read_declared_actions(Json::parse(bad)); }));
  }
}

int main() {
  edits_keep_comments_unknown_lines_and_spacing_byte_for_byte();
  adding_to_an_empty_file_ends_it_with_a_line_feed();
  rows_list_declared_actions_first_with_fallbacks_then_file_only_actions();
  validation_reports_errors_and_warnings_on_their_lines();
  declared_actions_come_from_the_registry_actions_array();
  std::puts("Input bindings document tests passed");
  return EXIT_SUCCESS;
}
