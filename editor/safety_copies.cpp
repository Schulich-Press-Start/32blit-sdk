#include "safety_copies.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <exception>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;
    // A copy is this line, a line of JSON that lists the files, and then the files' bytes one after the other.
    constexpr std::string_view signature = "32blit safety copy 1\n";
    constexpr std::string_view suffix = ".copy";
    constexpr size_t size_limit = 256 * 1024 * 1024;

    uint64_t hash(std::string_view bytes, uint64_t value = 0xcbf29ce484222325ull) {
      for(const unsigned char byte : bytes) value = (value ^ byte) * 0x100000001b3ull;
      return value;
    }

    std::string hex(uint64_t value) {
      char text[17];
      std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
      return text;
    }

    std::string new_session_id() {
      std::random_device random;
      return hex(uint64_t(random()) << 32 | random());
    }

    std::string document_key(const std::string &kind, const std::string &path) { return kind + '\n' + path; }
    fs::path copy_name(const std::string &kind, const std::string &path) { return hex(hash(document_key(kind, path))) + std::string(suffix); }

    fs::path lock_path(fs::path session) {
      session += ".lock";
      return session;
    }

    // Writes a file so that it is complete on the disk before it gets its name, also after a power cut.
    void replace_file(const fs::path &path, std::string_view head, const std::vector<SafetyFile> &files) {
      auto staged = path;
      staged += ".tmp";
#ifdef _WIN32
      auto *out = _wfopen(staged.c_str(), L"wb");
#else
      auto *out = std::fopen(staged.c_str(), "wb");
#endif
      if(!out) throw std::system_error(errno, std::generic_category());
      errno = 0;
      const auto put = [&](std::string_view bytes) { return std::fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size(); };
      bool written = put(signature) && put(head);
      for(const auto &file : files) written = written && put(file.bytes);
      written = written && std::fflush(out) == 0;
#ifdef _WIN32
      written = written && _commit(_fileno(out)) == 0;
#else
      written = written && fsync(fileno(out)) == 0;
#endif
      int reason = errno;
      if(std::fclose(out) != 0 && written) {
        written = false;
        reason = errno;
      }
      std::error_code error;
      if(written) fs::rename(staged, path, error);
      if(written && !error) return;
      if(!written) error = std::error_code(reason ? reason : EIO, std::generic_category());
      std::error_code ignored;
      fs::remove(staged, ignored);
      throw std::system_error(error);
    }

    struct Copy {
      Json head;
      std::string bytes;
    };

    // Reads a copy and checks that it is complete.
    Copy read_copy(const fs::path &path) {
      Copy copy;
      if(!read_file_limited(path, size_limit, copy.bytes)) throw std::runtime_error("The safety copy is missing or unreadable.");
      const auto end = copy.bytes.find('\n', signature.size());
      if(copy.bytes.compare(0, signature.size(), signature) != 0 || end == copy.bytes.npos)
        throw std::runtime_error("The safety copy is damaged.");
      copy.head = Json::parse(copy.bytes.begin() + signature.size(), copy.bytes.begin() + end);
      copy.bytes.erase(0, end + 1);
      size_t size = 0;
      for(const auto &file : copy.head.at("files")) size += file.at("size").get<size_t>();
      if(size != copy.bytes.size() || hash(copy.bytes) != copy.head.at("hash").get<uint64_t>())
        throw std::runtime_error("The safety copy is damaged.");
      return copy;
    }

    // Calls visit(entry, bytes) for each file in a copy.
    template<class Visit> void each_file(const Copy &copy, const Visit &visit) {
      size_t at = 0;
      for(const auto &file : copy.head.at("files")) {
        const auto size = file.at("size").get<size_t>();
        visit(file, std::string_view(copy.bytes).substr(at, size));
        at += size;
      }
    }

    std::time_t written_at(const fs::path &file) {
      std::error_code error;
      const auto time = fs::last_write_time(file, error);
      if(error) return 0;
      const auto age = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - time);
      return std::time(nullptr) - std::time_t(age.count());
    }

    // The leftover in a copy, or nothing when the real files already hold all of it.
    std::optional<SafetyCopies::Leftover> inspect(const fs::path &root, const fs::path &path) {
      using Disk = SafetyCopies::Disk;
      const auto copy = read_copy(path);
      SafetyCopies::Leftover found;
      found.file = path;
      found.kind = copy.head.at("kind").get<std::string>();
      found.path = copy.head.at("path").get<std::string>();
      found.note = copy.head.at("note").get<std::string>();
      found.saved = copy.head.at("saved").get<std::time_t>();
      bool same = true;
      each_file(copy, [&](const Json &file, std::string_view bytes) {
        const auto real = resolve_project_file(root, fs::u8path(file.at("path").get<std::string>()), false);
        if(real.empty()) throw std::runtime_error("The safety copy names a file outside the project.");
        const auto &base = file.at("base");
        std::string current;
        std::error_code error;
        auto disk = Disk::Same;
        if(!fs::exists(real, error)) disk = base.is_null() ? Disk::NeverSaved : Disk::Missing;
        else {
          found.disk_saved = std::max(found.disk_saved, written_at(real));
          const bool readable = read_file_limited(real, size_limit, current);
          if(!readable || base.is_null() || hash(current) != base.get<uint64_t>()) disk = Disk::Changed;
          same = same && readable && current == bytes;
        }
        if(disk == Disk::Missing || disk == Disk::NeverSaved) same = false;
        // For a map and its sidecar, the state that matters most.
        if(disk == Disk::Missing || found.disk == Disk::Same) found.disk = disk;
      });
      if(same) return std::nullopt;
      return found;
    }

    // Calls visit(path) for the entries of a folder that may not exist.
    template<class Visit> void each_entry(const fs::path &folder, const Visit &visit) {
      std::error_code error;
      std::vector<fs::path> entries;
      for(fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) entries.push_back(it->path());
      for(const auto &entry : entries) visit(entry);
    }

    void remove_session(const fs::path &session) {
      each_entry(session, [](const fs::path &file) {
        std::error_code error;
        fs::remove(file, error);
      });
      std::error_code error;
      fs::remove(session, error);
    }
  }

  std::optional<SessionLock> SessionLock::take(const fs::path &file) {
    SessionLock lock;
#ifdef _WIN32
    const auto handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if(handle == INVALID_HANDLE_VALUE) return std::nullopt;
    lock.handle_ = handle;
#else
    lock.handle_ = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    struct stat status;
    // A file without a name was removed by its last holder while this call opened it.
    if(lock.handle_ < 0 || flock(lock.handle_, LOCK_EX | LOCK_NB) != 0 || fstat(lock.handle_, &status) != 0 || !status.st_nlink)
      return std::nullopt;
    lock.file_ = file;
#endif
    return lock;
  }

  SessionLock::SessionLock(SessionLock &&other) noexcept {
    std::swap(handle_, other.handle_);
#ifndef _WIN32
    file_.swap(other.file_);
#endif
  }

  SessionLock::~SessionLock() {
#ifdef _WIN32
    if(handle_) CloseHandle(handle_);
#else
    std::error_code error;
    if(!file_.empty()) fs::remove(file_, error);
    if(handle_ >= 0) ::close(handle_);
#endif
  }

  SafetyCopies::SafetyCopies(fs::path folder, fs::path root, void (*wake)(), Limits limits)
    : folder_(std::move(folder)), root_(std::move(root)), project_(folder_ / hex(hash(root_.generic_u8string()))),
      id_(new_session_id()), wake_(wake), limits_(limits) {
    jobs_.push_back([this] {
      delete_outdated();
      find_leftovers();
    });
    thread_ = std::thread([this] { work(); });
  }

  SafetyCopies::~SafetyCopies() {
    {
      const std::lock_guard<std::mutex> guard(mutex_);
      stop_ = true;
    }
    changed_.notify_all();
    thread_.join();
    if(remove_ && lock_) remove_session(project_ / id_);
    std::error_code error;
    // Only folders that are empty go away: a session with undecided leftovers waits for the next start.
    for(const auto &[session, lock] : claims_) fs::remove(session, error);
    claims_.clear();
    lock_.reset();
    fs::remove(project_, error);
    fs::remove(folder_, error);
  }

  void SafetyCopies::work() {
    std::unique_lock<std::mutex> guard(mutex_);
    for(;;) {
      changed_.wait(guard, [this] { return stop_ || !jobs_.empty(); });
      // What was asked for before closing still runs.
      if(jobs_.empty()) return;
      auto job = std::move(jobs_.front());
      jobs_.pop_front();
      busy_ = true;
      guard.unlock();
      try { job(); }
      catch(const std::exception &) {}
      guard.lock();
      busy_ = false;
      changed_.notify_all();
    }
  }

  void SafetyCopies::post(std::function<void()> job) {
    {
      const std::lock_guard<std::mutex> guard(mutex_);
      jobs_.push_back(std::move(job));
    }
    changed_.notify_all();
  }

  void SafetyCopies::wait() {
    std::unique_lock<std::mutex> guard(mutex_);
    changed_.wait(guard, [this] { return jobs_.empty() && !busy_; });
  }

  void SafetyCopies::delete_outdated() const {
    struct Old {
      fs::path session, file;
      fs::file_time_type time;
      uintmax_t size;
    };
    std::vector<Old> copies;
    uintmax_t total = 0;
    each_entry(folder_, [&](const fs::path &project) {
      each_entry(project, [&](const fs::path &session) {
        // A power cut can leave a lock file, which goes away when its lock is released.
        if(session.extension() == ".lock") {
          SessionLock::take(session);
          return;
        }
        each_entry(session, [&](const fs::path &file) {
          std::error_code time_error, size_error;
          Old old{session, file, fs::last_write_time(file, time_error), fs::file_size(file, size_error)};
          if(time_error || size_error) return;
          total += old.size;
          copies.push_back(std::move(old));
        });
      });
    });
    std::sort(copies.begin(), copies.end(), [](const auto &a, const auto &b) { return a.time < b.time; });
    const auto oldest = fs::file_time_type::clock::now() - limits_.age;
    for(const auto &copy : copies) {
      if(copy.time >= oldest && total <= limits_.bytes) break;
      // A session in use keeps its copies.
      const auto lock = SessionLock::take(lock_path(copy.session));
      if(!lock) continue;
      std::error_code error;
      if(fs::remove(copy.file, error)) total -= copy.size;
      fs::remove(copy.session, error);
    }
    each_entry(folder_, [&](const fs::path &project) {
      std::error_code error;
      if(project != project_) fs::remove(project, error);
    });
  }

  void SafetyCopies::find_leftovers() {
    std::vector<Leftover> found;
    each_entry(project_, [&](const fs::path &session) {
      std::error_code error;
      if(!fs::is_directory(session, error)) return;
      auto lock = SessionLock::take(lock_path(session));
      if(!lock) return;
      each_entry(session, [&](const fs::path &file) {
        std::optional<Leftover> copy;
        if(file.extension() == suffix) {
          try { copy = inspect(root_, file); }
          // It may be readable the next time. Otherwise its age removes it.
          catch(const std::exception &) { return; }
        }
        if(copy) found.push_back(std::move(*copy));
        else fs::remove(file, error);
      });
      fs::remove(session, error);
      // Holding the session keeps another editor from offering the same copies.
      if(fs::exists(session, error)) claims_.emplace(session, std::move(*lock));
    });
    std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.saved < b.saved; });
    {
      const std::lock_guard<std::mutex> guard(mutex_);
      leftovers_ = std::move(found);
    }
    if(wake_) wake_();
  }

  std::optional<std::vector<SafetyCopies::Leftover>> SafetyCopies::take_leftovers() {
    const std::lock_guard<std::mutex> guard(mutex_);
    return std::exchange(leftovers_, std::nullopt);
  }

  SafetyContent SafetyCopies::read(const Leftover &copy) {
    const auto stored = read_copy(copy.file);
    SafetyContent content;
    content.note = copy.note;
    each_file(stored, [&](const Json &file, std::string_view bytes) {
      content.files.push_back({file.at("path").get<std::string>(), std::nullopt, std::string(bytes)});
    });
    return content;
  }

  void SafetyCopies::discard(const Leftover &copy) {
    post([file = copy.file] {
      std::error_code error;
      fs::remove(file, error);
    });
  }

  void SafetyCopies::adopt(const Leftover &copy, double now) {
    // The entry makes update() delete the copy again once the document is saved or reverted.
    auto &entry = entries_[document_key(copy.kind, copy.path)];
    entry = {};
    entry.waiting = entry.changed = now;
    post([this, file = copy.file, name = copy_name(copy.kind, copy.path)] { fs::rename(file, session() / name); });
  }

  // This session's folder. Its lock comes first, so another editor never sees the folder without one.
  fs::path SafetyCopies::session() {
    const auto folder = project_ / id_;
    fs::create_directories(project_);
    if(!lock_) {
      if(auto lock = SessionLock::take(lock_path(folder))) lock_.emplace(std::move(*lock));
      else throw std::runtime_error("The folder for safety copies cannot be used: " + folder_.u8string());
    }
    fs::create_directory(folder);
    return folder;
  }

  void SafetyCopies::write(const std::string &kind, const std::string &path, const SafetyContent &content) {
    const auto name = copy_name(kind, path);
    if(std::all_of(content.files.begin(), content.files.end(), [](const auto &file) { return file.base && *file.base == file.bytes; })) {
      // Undone back to the file on disk.
      written_.erase(name);
      std::error_code error;
      fs::remove(project_ / id_ / name, error);
      return;
    }
    auto files = Json::array();
    uint64_t all = hash({});
    for(const auto &file : content.files) {
      all = hash(file.bytes, all);
      files.push_back({{"path", file.path}, {"size", file.bytes.size()}, {"base", file.base ? Json(hash(*file.base)) : Json()}});
    }
    const Json head{{"kind", kind}, {"path", path}, {"note", content.note}, {"saved", std::time(nullptr)}, {"hash", all},
                    {"files", std::move(files)}};
    const auto same = hash(content.note, all);
    const auto known = written_.find(name);
    if(known != written_.end() && known->second == same) return;
    // The note can hold any typed bytes.
    replace_file(session() / name, head.dump(-1, ' ', false, Json::error_handler_t::replace) + '\n', content.files);
    written_[name] = same;
  }

  void SafetyCopies::update(const std::vector<UnsavedFile> &files, double now) {
    std::vector<Result> results;
    {
      const std::lock_guard<std::mutex> guard(mutex_);
      results.swap(results_);
    }
    for(auto &result : results) {
      if(result.error.empty()) last_copy_ = result.time;
      const auto entry = entries_.find(result.key);
      if(entry == entries_.end()) continue;
      entry->second.writing = false;
      entry->second.problem = std::move(result.error);
      if(entry->second.problem.empty()) continue;
      entry->second.copied.reset();
      entry->second.retry = now + std::max(interval_ms_, pause_ms);
    }

    std::set<std::string> unsaved;
    if(interval_ms_ > 0) for(const auto &file : files) {
      auto key = document_key(file.kind, file.path);
      auto &entry = entries_[key];
      unsaved.insert(key);
      if(entry.seen != file.revision) {
        if(entry.seen == entry.copied) entry.waiting = now;
        entry.seen = file.revision;
        entry.changed = now;
      }
      if(entry.writing || entry.copied == entry.seen || now < entry.retry) continue;
      if(now - entry.changed < pause_ms && now - entry.waiting < interval_ms_) continue;
      entry.copied = entry.seen;
      entry.writing = true;
      const auto finish = [this, key](std::string error) {
        {
          const std::lock_guard<std::mutex> guard(mutex_);
          results_.push_back({key, std::move(error), std::time(nullptr)});
        }
        if(wake_) wake_();
      };
      try {
        post([this, kind = file.kind, path = file.path, finish, content = file.capture()] {
          {
            const std::lock_guard<std::mutex> guard(mutex_);
            if(stop_ && remove_) return;
          }
          try {
            write(kind, path, content());
            finish({});
          } catch(const std::exception &error) { finish(path + ": " + error.what()); }
        });
      } catch(const std::exception &error) { finish(file.path + ": " + error.what()); }
    }
    for(auto it = entries_.begin(); it != entries_.end();) {
      if(unsaved.count(it->first)) { ++it; continue; }
      const auto split = it->first.find('\n');
      post([this, name = copy_name(it->first.substr(0, split), it->first.substr(split + 1))] {
        written_.erase(name);
        std::error_code error;
        fs::remove(project_ / id_ / name, error);
      });
      it = entries_.erase(it);
    }
    const auto failed = std::find_if(entries_.begin(), entries_.end(), [](const auto &entry) { return !entry.second.problem.empty(); });
    problem_ = failed == entries_.end() ? std::string() : failed->second.problem;
  }
}
