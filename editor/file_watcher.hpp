#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>

namespace editor {
  /// @brief Counts changes to the open project's files, so cached files are checked again at once.
  inline std::atomic<uint64_t> project_files_changed{0};
  /// @brief Counts only the changes that add, remove or rename files, which change the Project Files list.
  inline std::atomic<uint64_t> project_files_listed{0};

  /// @brief Watches a project folder and, when a file in it changes, counts it in project_files_changed or also
  /// project_files_listed, and wakes the editor.
  ///
  /// Hidden folders and build folders are ignored. Only Windows has a watcher; elsewhere the editor still checks
  /// files when it draws.
  class FileWatcher {
  public:
    /// @param root Project folder. A folder that cannot be watched is ignored.
    /// @param wake Called on the watcher's thread after each change.
    FileWatcher(const std::filesystem::path &root, void (*wake)());
    /// @brief Stops watching.
    ~FileWatcher();

  private:
    struct State;
    std::unique_ptr<State> state_;
  };
}
