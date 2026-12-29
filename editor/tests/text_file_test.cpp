#include "../text_file.hpp"
#include "check.hpp"

namespace {
  void crlf_file_with_bom_saves_byte_identical_after_edit_and_undo() {
    const std::string file = "\xef\xbb\xbfline one\r\nline two\r\n";
    bool bom = false;
    std::string_view line_ending;
    std::string content = editor::decode_text(file, bom, line_ending);
    CHECK(content == "line one\nline two\n");
    content.insert(4, "X");
    CHECK(!editor::same_text(std::string_view(file).substr(editor::utf8_bom.size()), content));
    CHECK(editor::encode_text(content, bom, line_ending) == "\xef\xbb\xbflineX one\r\nline two\r\n");
    content.erase(4, 1);
    CHECK(editor::same_text(std::string_view(file).substr(editor::utf8_bom.size()), content));
    CHECK(editor::encode_text(content, bom, line_ending) == file);
  }

  void same_text_treats_only_matching_line_breaks_as_equal() {
    CHECK(editor::same_text("a\r\nb", "a\nb"));
    CHECK(editor::same_text("a\rb", "a\nb"));
    CHECK(!editor::same_text("a\r\n", "a\n\n"));
    CHECK(!editor::same_text("a\r\nb", "a\nc"));
  }

  void utf8_check_rejects_overlong_surrogate_and_out_of_range_sequences() {
    CHECK(editor::is_utf8_text("plain \xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80 \xf4\x8f\xbf\xbf"));
    CHECK(!editor::is_utf8_text("\xc0\x80"));
    CHECK(!editor::is_utf8_text("\xe0\x80\x80"));
    CHECK(!editor::is_utf8_text("\xf0\x80\x80\x80"));
    CHECK(!editor::is_utf8_text("\xed\xa0\x80"));
    CHECK(!editor::is_utf8_text("\xf4\x90\x80\x80"));
    CHECK(!editor::is_utf8_text("\xe2\x82"));
    CHECK(!editor::is_utf8_text(std::string_view("a\0b", 3)));
  }
}

int main() {
  crlf_file_with_bom_saves_byte_identical_after_edit_and_undo();
  same_text_treats_only_matching_line_breaks_as_equal();
  utf8_check_rejects_overlong_surrogate_and_out_of_range_sequences();
  std::puts("Text file round-trip tests passed");
  return EXIT_SUCCESS;
}
