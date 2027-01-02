#include "../bindings_document.hpp"
#include "check.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
  using Json = nlohmann::json;
  using editor::BindingsDocument;
  using Level = editor::BindingIssue::Level;
  using sdk::InputDevice;

  bool has_issue(const std::vector<editor::BindingIssue> &issues, std::size_t line, Level level, const char *text) {
    return std::any_of(issues.begin(), issues.end(), [&](const editor::BindingIssue &issue) {
      return issue.line == line && issue.level == level && issue.message.find(text) != std::string::npos;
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

  void actions_are_added_renamed_and_deleted_through_their_rows() {
    BindingsDocument document("# moves\n  jump\tkeyboard  Space # not a comment\nmenu keyboard Escape\njump gamepad a\n");
    // A new action is a fallback row at the end; a fallback for an existing action goes before its first row.
    CHECK(document.set_fallback("dash", "X") == 4);
    CHECK(document.set_fallback("jump", "A") == 1);
    CHECK(document.text() == "# moves\njump fallback A\n  jump\tkeyboard  Space # not a comment\nmenu keyboard Escape\n"
                             "jump gamepad a\ndash fallback X\n");
    CHECK(document.lines()[1].kind == sdk::BindingLineKind::Fallback && document.lines()[1].fallback());
    // An existing fallback row is rewritten in place.
    CHECK(document.set_fallback("jump", "none") == 1);
    CHECK(document.lines()[1].text == "jump fallback none");
    document.set_physical(5, "DPAD_UP");
    CHECK(document.lines()[5].text == "dash fallback DPAD_UP");

    // Renaming keeps indentation and the rest of every row byte for byte, and leaves other actions alone.
    document.rename_action("jump", "hop");
    CHECK(document.text() == "# moves\nhop fallback none\n  hop\tkeyboard  Space # not a comment\nmenu keyboard Escape\n"
                             "hop gamepad a\ndash fallback DPAD_UP\n");
    CHECK(BindingsDocument(document.text()).text() == document.text());
    const auto rows = editor::action_rows(document, std::nullopt);
    CHECK(rows.size() == 3 && rows[0].name == "hop" && rows[0].fallback_line == std::optional<std::size_t>(1));
    CHECK(rows[0].bindings[0] == std::vector<std::size_t>{2} && rows[0].bindings[1] == std::vector<std::size_t>{4});

    document.remove_action("hop");
    CHECK(document.text() == "# moves\nmenu keyboard Escape\ndash fallback DPAD_UP\n");
    document.remove_action("menu");
    document.remove_action("dash");
    CHECK(document.text() == "# moves\n");
    BindingsDocument only("solo fallback A");
    only.remove_action("solo");
    CHECK(only.text().empty());
    // Adding to a file without a final line feed ends it with one.
    BindingsDocument unterminated("menu keyboard Escape");
    unterminated.set_fallback("dash", "B");
    CHECK(unterminated.text() == "menu keyboard Escape\ndash fallback B\n");
  }

  void shoulder_buttons_round_trip_as_fallback_rows() {
    BindingsDocument document("");
    for(const char *name : {"L", "R", "L2", "R2"}) document.set_fallback(std::string("act_") + name, name);
    CHECK(document.text() == "act_L fallback L\nact_R fallback R\nact_L2 fallback L2\nact_R2 fallback R2\n");
    const BindingsDocument loaded(document.text());
    CHECK(loaded.text() == document.text());
    for(std::size_t i = 0; i < 4; ++i) CHECK(loaded.lines()[i].kind == sdk::BindingLineKind::Fallback);
    CHECK(editor::validate_bindings(loaded, std::nullopt).empty());
  }

  void action_names_are_one_unique_word() {
    const std::vector<editor::ActionRow> rows{{"jump"}, {"menu"}};
    CHECK(editor::action_name_problem("dash", rows).empty());
    CHECK(editor::action_name_problem("ui.accept-2_b", rows).empty());
    CHECK(!editor::action_name_problem("", rows).empty());
    for(const char *bad : {"two words", "tab\tname", "#comment", "caf\xc3\xa9", "a/b"})
      CHECK(editor::action_name_problem(bad, rows).find("Use only") == 0);
    CHECK(editor::action_name_problem("jump", rows).find("already") != std::string::npos);
    // Renaming may keep the current name but not take another action's.
    CHECK(editor::action_name_problem("jump", rows, "jump").empty());
    CHECK(!editor::action_name_problem("menu", rows, "jump").empty());
  }

  void rows_list_declared_actions_first_with_both_fallback_sources_then_file_only_actions() {
    const BindingsDocument document("dash keyboard X\njump keyboard Space\njump gamepad a\njump fallback B\nlook fallback Y\n");
    const std::vector<editor::DeclaredAction> declared{{"jump", "A"}, {"pause", "MENU"}, {"photo", ""}};
    const auto rows = editor::action_rows(document, declared);
    CHECK(rows.size() == 5);
    CHECK(rows[0].name == "jump" && rows[0].declared && rows[0].code_fallback == "A" && rows[0].fallback_line == std::optional<std::size_t>(3));
    CHECK(rows[0].bindings[0] == std::vector<std::size_t>{1} && rows[0].bindings[1] == std::vector<std::size_t>{2});
    CHECK(rows[1].name == "pause" && rows[1].bindings[0].empty() && rows[1].bindings[1].empty() && !rows[1].fallback_line);
    CHECK(rows[2].name == "photo" && rows[2].declared && rows[2].code_fallback.empty());
    CHECK(rows[3].name == "dash" && !rows[3].declared && rows[3].bindings[0] == std::vector<std::size_t>{0});
    CHECK(rows[4].name == "look" && !rows[4].declared && rows[4].fallback_line == std::optional<std::size_t>(4));
    CHECK(editor::action_rows(document, std::nullopt).size() == 3);
  }

  void validation_reports_errors_warnings_and_notes_on_their_lines() {
    const BindingsDocument document(
      "jump keyboard Space\n"
      "jump keyboard space\n"
      "dash keyboard Space\n"
      "jump gamepad Space\n"
      "jump mouse Left\n"
      "roll keyboard Z\n"
      "jump fallback TRIGGER\n"
      "jump fallback B\n"
      "dash fallback X\n"
      "look fallback A\n"
      "look keyboard L\n"
      "photo fallback none\n");
    const std::vector<editor::DeclaredAction> declared{{"jump", "A"}, {"dash", ""}, {"photo", ""}};
    const auto issues = editor::validate_bindings(document, declared);
    CHECK(has_issue(issues, 1, Level::Warning, "Repeats line 1"));
    CHECK(has_issue(issues, 2, Level::Warning, "also triggers 'jump'"));
    CHECK(has_issue(issues, 3, Level::Error, "Unknown controller button 'Space'"));
    CHECK(has_issue(issues, 4, Level::Error, "Expected 'keyboard', 'gamepad' or 'fallback'"));
    CHECK(has_issue(issues, 5, Level::Warning, "declares 'roll'"));
    CHECK(has_issue(issues, 6, Level::Error, "Unknown fallback button 'TRIGGER'"));
    CHECK(has_issue(issues, 7, Level::Error, "Second fallback row for 'jump' (the first is line 7)"));
    CHECK(has_issue(issues, 8, Level::Info, "fallback X for 'dash' replaces the code fallback none"));
    // 'look' is declared by its fallback row, and 'photo' repeats its code fallback.
    CHECK(issues.size() == 8);
    // Without declarations there is nothing to compare actions with.
    const auto alone = editor::validate_bindings(document, std::nullopt);
    CHECK(!has_issue(alone, 5, Level::Warning, "declares") && !has_issue(alone, 8, Level::Info, "replaces"));
    CHECK(editor::validate_bindings(BindingsDocument("# fine\njump fallback A\njump keyboard Space\njump gamepad a\n"), declared).empty());
  }

  void declared_actions_come_from_the_registry_actions_array() {
    CHECK(!editor::read_declared_actions(Json{{"version", 1}, {"components", Json::object()}}));
    CHECK(!editor::read_declared_actions(Json{{"actions", Json::array()}}));
    const auto shoulders = editor::read_declared_actions(Json::parse(
      R"({"actions": [{"name": "aim", "fallback": "L"}, {"name": "map", "fallback": "R2"}]})"));
    CHECK(shoulders && (*shoulders)[0].fallback == "L" && (*shoulders)[1].fallback == "R2");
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
  actions_are_added_renamed_and_deleted_through_their_rows();
  shoulder_buttons_round_trip_as_fallback_rows();
  action_names_are_one_unique_word();
  rows_list_declared_actions_first_with_both_fallback_sources_then_file_only_actions();
  validation_reports_errors_warnings_and_notes_on_their_lines();
  declared_actions_come_from_the_registry_actions_array();
  std::puts("Input bindings document tests passed");
  return EXIT_SUCCESS;
}
