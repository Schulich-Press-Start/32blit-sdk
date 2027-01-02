#pragma once

#include "safety_copy.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace editor {
  /// @brief A file that one process holds while it lives. The system releases it when the process ends in any way.
  class SessionLock {
  public:
    /// @brief Takes the lock without waiting.
    /// @param file Lock file, created when missing and removed on release.
    /// @return The lock, or nothing when another holder has it or the file cannot be created.
    static std::optional<SessionLock> take(const std::filesystem::path &file);
    SessionLock(SessionLock &&other) noexcept;
    SessionLock &operator=(SessionLock &&) = delete;
    ~SessionLock();

  private:
    SessionLock() = default;
#ifdef _WIN32
    void *handle_ = nullptr;
#else
    int handle_ = -1;
    std::filesystem::path file_;
#endif
  };

  /// @brief Writes copies of unsaved documents to the user's own folder, and finds those a crashed editor left behind.
  ///
  /// The copies live outside the project, in `<folder>/<project>/<session>/`, so no game, build, file list or Git sees
  /// them. Each editor has its own session, held by a SessionLock: a session without a holder belongs to an editor that
  /// ended without cleaning up. Files are read and written on one worker thread. Call everything from the UI thread.
  class SafetyCopies {
  public:
    /// @brief How the real file compares with the version the copy was made from.
    enum class Disk : uint8_t {
      /// Unchanged.
      Same,
      /// Changed since, by another program or a later save.
      Changed,
      /// No longer there.
      Missing,
      /// It was never saved, and still does not exist.
      NeverSaved
    };
    /// @brief A copy left by an editor that did not close normally.
    struct Leftover {
      /// Absolute path of the copy.
      std::filesystem::path file;
      /// The document's UnsavedFile::kind and UnsavedFile::path, and the copy's SafetyContent::note.
      std::string kind, path, note;
      /// When the copy was made, and when the real file was last written; 0 when it does not exist.
      std::time_t saved = 0, disk_saved = 0;
      /// State of the real file.
      Disk disk = Disk::Same;
    };
    /// @brief How much is kept of copies nobody restored or discarded.
    struct Limits {
      /// Older copies are deleted.
      std::chrono::hours age{24 * 30};
      /// Above this total for all projects, the oldest copies are deleted.
      uintmax_t bytes = 256 * 1024 * 1024;
    };
    /// Time after the last edit at which a document is copied.
    static constexpr double pause_ms = 3000;

    /// @brief Starts the worker, which first deletes outdated copies and then looks for leftovers.
    /// @param folder Folder for the copies of every project; created with the first copy.
    /// @param root Canonical project root.
    /// @param wake Called on the worker's thread when it has something for the UI thread.
    /// @param limits Limits for old copies.
    SafetyCopies(std::filesystem::path folder, std::filesystem::path root, void (*wake)(), Limits limits);
    /// @brief Waits for the running write, and deletes this session's copies only after remove_on_close(true).
    ~SafetyCopies();
    SafetyCopies(const SafetyCopies &) = delete;
    SafetyCopies &operator=(const SafetyCopies &) = delete;

    /// @brief Sets the longest time between copies while the user keeps editing.
    /// @param seconds Interval; 0 stops copying and deletes this session's copies with the next update().
    void set_interval(int seconds) { interval_ms_ = seconds * 1000.0; }
    /// @brief Copies what is due and deletes the copies of documents that are saved, reverted or closed.
    /// @param files Every document with unsaved edits.
    /// @param now frame_clock_ms().
    void update(const std::vector<UnsavedFile> &files, double now);
    /// @brief Chooses what happens to this session's copies when the editor closes.
    /// @param remove True once the user saved or gave up the edits; false keeps them for the next start.
    void remove_on_close(bool remove) { remove_ = remove; }

    /// @brief Takes the leftovers found at the start, once.
    /// @return The copies, oldest first; nothing while the worker still looks.
    std::optional<std::vector<Leftover>> take_leftovers();
    /// @brief Reads a leftover's content.
    /// @param copy Leftover to read.
    /// @return The content; SafetyFile::base is not filled in.
    /// @throws std::runtime_error When the copy is missing or damaged.
    static SafetyContent read(const Leftover &copy);
    /// @brief Deletes a leftover.
    /// @param copy Leftover the user discarded.
    void discard(const Leftover &copy);
    /// @brief Keeps a restored leftover as this session's copy, until the document is copied again or saved.
    /// @param copy Leftover whose content is now open as an unsaved edit.
    /// @param now frame_clock_ms().
    void adopt(const Leftover &copy, double now);

    /// @brief When the last copy was written.
    /// @return Time, or 0 when this session wrote none.
    std::time_t last_copy() const { return last_copy_; }
    /// @brief Why a document could not be copied.
    /// @return One message, with the document's path; empty while copies work.
    const std::string &problem() const { return problem_; }
    /// @brief Waits until the worker has nothing left to do.
    void wait();

  private:
    struct Entry {
      // The revision last seen, and the one last handed to the worker.
      std::optional<uint64_t> seen, copied;
      // When the document last changed, and when its first change since the last copy was seen.
      double changed = 0, waiting = 0;
      // Not before this time, after a failure.
      double retry = 0;
      bool writing = false;
      // Why the last attempt failed.
      std::string problem;
    };
    struct Result {
      std::string key, error;
      std::time_t time = 0;
    };

    void work();
    void post(std::function<void()> job);
    // The rest runs on the worker.
    void find_leftovers();
    void delete_outdated() const;
    std::filesystem::path session();
    void write(const std::string &kind, const std::string &path, const SafetyContent &content);

    const std::filesystem::path folder_, root_, project_;
    const std::string id_;
    void (*wake_)();
    const Limits limits_;
    double interval_ms_ = 60000;
    bool remove_ = false;
    std::map<std::string, Entry> entries_;
    std::time_t last_copy_ = 0;
    std::string problem_;

    // Used by the worker, and by the destructor after the worker ended.
    std::optional<SessionLock> lock_;
    std::map<std::filesystem::path, SessionLock> claims_;
    std::map<std::filesystem::path, uint64_t> written_;

    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::function<void()>> jobs_;
    bool busy_ = false, stop_ = false;
    std::vector<Result> results_;
    std::optional<std::vector<Leftover>> leftovers_;
    std::thread thread_;
  };
}
