#include "file_watcher.hpp"
#include "project_paths.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <string_view>
#include <thread>
#endif

namespace editor {
#ifdef _WIN32
  namespace {
    bool ignored(const std::filesystem::path &relative) {
      return std::any_of(relative.begin(), relative.end(), [](const auto &part) {
        const auto name = part.u8string();
        return name.front() == '.' || skip_directory(name);
      });
    }

    // What a ReadDirectoryChangesW result says about the files the editor shows.
    struct Changes { bool any = false, names = false; };
    Changes read_changes(const BYTE *bytes) {
      Changes changes;
      for(;;) {
        const auto &entry = *reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(bytes);
        if(!ignored(std::wstring_view(entry.FileName, entry.FileNameLength / sizeof(WCHAR)))) {
          changes.any = true;
          changes.names |= entry.Action != FILE_ACTION_MODIFIED;
        }
        if(!entry.NextEntryOffset) return changes;
        bytes += entry.NextEntryOffset;
      }
    }
  }

  struct FileWatcher::State {
    HANDLE folder = INVALID_HANDLE_VALUE, stop = nullptr, ready = nullptr;
    OVERLAPPED overlapped{};
    alignas(DWORD) BYTE buffer[16 * 1024];
    std::thread thread;

    ~State() {
      if(thread.joinable()) {
        SetEvent(stop);
        thread.join();
      }
      if(folder != INVALID_HANDLE_VALUE) CloseHandle(folder);
      if(stop) CloseHandle(stop);
      if(ready) CloseHandle(ready);
    }

    // Asks for the next changes. Windows records changes from the first call on, also between calls.
    bool read() {
      constexpr DWORD changes = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
      overlapped = {};
      overlapped.hEvent = ready;
      return ReadDirectoryChangesW(folder, buffer, sizeof(buffer), TRUE, changes, nullptr, &overlapped, nullptr) != 0;
    }

    void run(void (*wake)()) {
      // A burst (a save, a checkout) is collected by Windows between reads and reported once per interval, so a file
      // that a running game keeps writing wakes the editor at most 20 times a second.
      constexpr DWORD burst_ms = 50;
      do {
        const HANDLE events[] = {stop, ready};
        DWORD size = 0;
        if(WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
          CancelIoEx(folder, &overlapped);
          GetOverlappedResult(folder, &overlapped, &size, TRUE);
          return;
        }
        if(!GetOverlappedResult(folder, &overlapped, &size, TRUE)) return;
        // No bytes means too many changes to list.
        const auto seen = size ? read_changes(buffer) : Changes{true, true};
        if(seen.names) ++project_files_listed;
        if(seen.any) {
          ++project_files_changed;
          wake();
        }
      } while(WaitForSingleObject(stop, burst_ms) == WAIT_TIMEOUT && read());
    }
  };

  FileWatcher::FileWatcher(const std::filesystem::path &root, void (*wake)()) : state_(std::make_unique<State>()) {
    auto &s = *state_;
    s.folder = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    s.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    s.ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    // The first read starts here rather than on the thread, so no change after construction is missed.
    if(s.folder != INVALID_HANDLE_VALUE && s.stop && s.ready && s.read()) s.thread = std::thread([&s, wake] { s.run(wake); });
  }
#else
  struct FileWatcher::State {};
  FileWatcher::FileWatcher(const std::filesystem::path &, void (*)()) {}
#endif
  FileWatcher::~FileWatcher() = default;
}
