#pragma once

/// @file check.hpp
/// The editor tests' shared harness. Each test is a plain function named for the one behaviour it covers; CHECK stops
/// the whole test binary at the first failure, so ctest reports it with the file and line.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>
#include <exception>
#include <system_error>

namespace editor::test {
  /// @brief Reports a failed check and exits with a failure code.
  /// @param file Source file of the check.
  /// @param line Source line of the check.
  /// @param expression The expression that was false.
  [[noreturn]] inline void fail(const char *file, int line, const char *expression) {
    std::fprintf(stderr, "%s:%d: check failed: %s\n", file, line, expression);
    std::exit(EXIT_FAILURE);
  }

  /// @brief Runs `action` and reports whether it threw an exception of type `Exception`.
  /// @param action Code expected to throw.
  /// @return True when `Exception` (or a type derived from it) was thrown.
  template<class Exception = std::exception, class Action> bool throws(const Action &action) {
    try { action(); } catch(const Exception &) { return true; }
    return false;
  }

  /// @brief Makes a file read-only or writable again. Windows ignores a change to only some of the write permissions.
  /// @param file The file.
  /// @param read_only Whether to refuse changes.
  inline void set_read_only(const std::filesystem::path &file, bool read_only) {
    using std::filesystem::perms;
    std::filesystem::permissions(file, perms::owner_write | perms::group_write | perms::others_write,
      read_only ? std::filesystem::perm_options::remove : std::filesystem::perm_options::add);
  }

  /// @brief An empty folder in the system temp directory, removed with everything in it on destruction.
  ///
  /// The name mixes a random number, the clock and a per-process counter, so tests running in parallel under ctest
  /// never share a folder.
  struct TemporaryFolder {
    /// Canonical absolute path of the folder.
    std::filesystem::path root;
    /// @param prefix Readable start of the folder name, naming the test that owns it.
    explicit TemporaryFolder(const std::string &prefix = "blit-editor-test") {
      static std::atomic<unsigned> next{0};
      const auto unique = std::to_string(std::random_device{}()) + '-' +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + '-' + std::to_string(++next);
      root = std::filesystem::temp_directory_path() / (prefix + '-' + unique);
      if(!std::filesystem::create_directory(root)) fail(__FILE__, __LINE__, "temporary folder is new");
      root = std::filesystem::canonical(root);
    }
    ~TemporaryFolder() { std::error_code error; std::filesystem::remove_all(root, error); }
    TemporaryFolder(const TemporaryFolder &) = delete;
    TemporaryFolder &operator=(const TemporaryFolder &) = delete;
  };
}

/// @brief Fails the test binary unless `expression` is true.
#define CHECK(expression) do { if(!(expression)) ::editor::test::fail(__FILE__, __LINE__, #expression); } while(false)
