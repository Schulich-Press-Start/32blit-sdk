#pragma once
#include <string>
#include <string_view>

/// @file text_file.hpp
/// Byte-exact text round trips for the Documents editor. The editor edits LF-only text; the file's BOM and line ending
/// are remembered so a save writes them back unchanged.

namespace editor {
  /// @brief UTF-8 byte-order mark kept or written at the start of a text file.
  constexpr std::string_view utf8_bom = "\xef\xbb\xbf";

  /// @brief Checks that bytes are strict UTF-8 text the editor can show and save back unchanged.
  /// @param text Bytes to check.
  /// @return False for NUL bytes, truncated or stray continuation bytes, overlong encodings, UTF-16 surrogates
  /// (U+D800–U+DFFF) and code points above U+10FFFF.
  inline bool is_utf8_text(std::string_view text) {
    for(size_t i = 0; i < text.size();) {
      const auto ch = static_cast<unsigned char>(text[i++]);
      if(ch == 0) return false;
      if(ch < 0x80) continue;
      // C0 and C1 only start overlong two-byte forms of ASCII; F5 and above would start code points past U+10FFFF.
      if(ch < 0xc2 || ch > 0xf4) return false;
      const size_t tail = ch < 0xe0 ? 1 : ch < 0xf0 ? 2 : 3;
      if(tail > text.size() - i) return false;
      const auto next = static_cast<unsigned char>(text[i]);
      // The second byte bounds what the lead byte alone cannot: E0 below A0 and F0 below 90 are overlong, ED from A0
      // encodes a surrogate, and F4 from 90 is above U+10FFFF.
      if((ch == 0xe0 && next < 0xa0) || (ch == 0xed && next >= 0xa0) ||
         (ch == 0xf0 && next < 0x90) || (ch == 0xf4 && next >= 0x90)) return false;
      for(size_t n = 0; n < tail; ++n)
        if((static_cast<unsigned char>(text[i++]) & 0xc0) != 0x80) return false;
    }
    return true;
  }

  /// @brief Length of the line break starting at `pos`.
  /// @param text Text holding a '\r' or '\n' at `pos`.
  /// @param pos Index of the break.
  /// @return 2 for CRLF, otherwise 1.
  inline size_t newline_size(std::string_view text, size_t pos) {
    return text[pos] == '\r' && pos + 1 < text.size() && text[pos + 1] == '\n' ? 2 : 1;
  }

  /// @brief Compares file text with LF-only editor text, treating CRLF and lone CR in `original` as LF.
  /// @param original Text as read from disk, without its BOM.
  /// @param content Editor text, using LF only.
  /// @return True when saving `content` with the file's line ending would reproduce `original`.
  inline bool same_text(std::string_view original, std::string_view content) {
    // The editor uses LF internally; compare without allocating a second normalized snapshot.
    for(auto pos = original.find('\r'); pos != original.npos; pos = original.find('\r')) {
      if(pos >= content.size() || content[pos] != '\n' || content.substr(0, pos) != original.substr(0, pos)) return false;
      content.remove_prefix(pos + 1);
      original.remove_prefix(pos + newline_size(original, pos));
    }
    return original == content;
  }

  /// @brief Converts file bytes to LF-only editor text.
  /// @param file Bytes read from disk.
  /// @param bom Set when `file` starts with a UTF-8 BOM, which is removed from the result.
  /// @param line_ending Set to the file's first line break ("\r\n", "\r" or "\n"); used for every line on save. Views a
  ///   string literal, so it stays valid for the program's lifetime.
  /// @return The text with every line break replaced by LF.
  inline std::string decode_text(std::string_view file, bool &bom, std::string_view &line_ending) {
    bom = file.substr(0, utf8_bom.size()) == utf8_bom;
    if(bom) file.remove_prefix(utf8_bom.size());
    line_ending = "\n";
    if(const auto pos = file.find_first_of("\r\n"); pos != file.npos && file[pos] == '\r')
      line_ending = newline_size(file, pos) == 2 ? "\r\n" : "\r";
    std::string content;
    content.reserve(file.size());
    for(auto pos = file.find('\r'); pos != file.npos; pos = file.find('\r')) {
      content.append(file.substr(0, pos));
      content += '\n';
      file.remove_prefix(pos + newline_size(file, pos));
    }
    content.append(file);
    return content;
  }

  /// @brief Converts editor text back to file bytes; the inverse of decode_text().
  /// @param content LF-only editor text.
  /// @param bom Whether to write a UTF-8 BOM first.
  /// @param line_ending Line break written for each LF.
  /// @return Bytes to write to disk.
  inline std::string encode_text(std::string_view content, bool bom, std::string_view line_ending) {
    std::string output;
    output.reserve(utf8_bom.size() + content.size());
    if(bom) output.append(utf8_bom);
    if(line_ending == "\n") output.append(content);
    else {
      for(auto pos = content.find('\n'); pos != content.npos; pos = content.find('\n')) {
        output.append(content.substr(0, pos));
        output.append(line_ending);
        content.remove_prefix(pos + 1);
      }
      output.append(content);
    }
    return output;
  }
}
