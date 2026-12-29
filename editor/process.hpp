#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor {
  /// @brief A build or game process started by the editor, with its output read without blocking.
  ///
  /// The child runs in its own process group (a job object on Windows), so stopping it also stops anything it started.
  /// Its stdin is the null device; stdout and stderr share one pipe.
  class Process {
  public:
    Process();
    /// @brief Stops the process if it is still running.
    ~Process();
    /// @brief Reports whether a process was started and has not been stopped or reaped.
    /// @return True while the process is owned.
    bool active() const;
    /// @brief Stops any current process, then starts a new one.
    /// @param directory Working directory.
    /// @param args Program followed by its arguments; the program is looked up on PATH.
    /// @throws std::runtime_error When the pipe or the process cannot be created.
    void start(const std::filesystem::path &directory, const std::vector<std::string> &args);
    /// @brief Reads whatever output is ready, at most 8 KiB, so one frame never stalls on a chatty process.
    /// @return New output bytes, possibly ending mid-line or mid-character; empty when there is none.
    std::string read_log();
    /// @brief Checks whether the process has exited, and releases it if so.
    /// @return The exit code (128 + signal on POSIX), or nothing while it is still running or when none is active.
    std::optional<int> poll();
    /// @brief Kills the process and everything in its group. Does nothing when none is active.
    void stop();
  private:
    struct State;
    std::unique_ptr<State> state_;
  };
}
