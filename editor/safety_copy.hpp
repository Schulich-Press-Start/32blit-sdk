#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace editor {
  /// @brief One project file inside a safety copy.
  struct SafetyFile {
    /// Project-relative path of the real file.
    std::string path;
    /// The real file's content when the editor loaded or last saved it; nothing for a file that was never saved.
    std::optional<std::string> base;
    /// The unsaved content, as Save would write it.
    std::string bytes;
  };

  /// @brief What a safety copy holds: a document's unsaved files.
  struct SafetyContent {
    /// The document's file, or a map and its sidecar.
    std::vector<SafetyFile> files;
    /// Typed input that is not in the files because the editor did not accept it; empty when nothing is missing.
    std::string note;
  };

  /// @brief A document with unsaved edits, as DocumentCommands::unsaved_files() lists it.
  struct UnsavedFile {
    /// The kind of document, which restores the copy again. Two kinds can hold the same path, such as a scene open as text.
    std::string kind;
    /// Project-relative path shown to the user.
    std::string path;
    /// Changes with every edit, also after a reload, so an unchanged document is not copied twice.
    uint64_t revision = 0;
    /// Takes a snapshot on the UI thread and returns the slow part, which runs on another thread and may throw.
    std::function<std::function<SafetyContent()>()> capture;
  };
}
