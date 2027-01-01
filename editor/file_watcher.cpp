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

    // Reports whether a ReadDirectoryChangesW result names a file the editor shows.
    bool relevant(const BYTE *bytes) {
      for(;;) {
        const auto &entry = *reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(bytes);
        if(!ignored(std::wstring_view(entry.FileName, entry.FileNameLength / sizeof(WCHAR)))) return true;
        if(!entry.NextEntryOffset) return false;
        bytes += entry.NextEntryOffset;
      }
    }
  }

  struct FileWatcher::State {
    HANDLE folder = INVALID_HANDLE_VALUE, stop = nullptr, ready = nullptr;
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

    void run(void (*wake)()) {
      // A burst (a save, a checkout) is collected by Windows between reads and reported once per interval.
      constexpr DWORD burst_ms = 50;
      constexpr DWORD changes = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
      alignas(DWORD) BYTE buffer[16 * 1024];
      do {
        OVERLAPPED overlapped{};
        overlapped.hEvent = ready;
        if(!ReadDirectoryChangesW(folder, buffer, sizeof(buffer), TRUE, changes, nullptr, &overlapped, nullptr)) return;
        const HANDLE events[] = {stop, ready};
        DWORD size = 0;
        if(WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
          CancelIoEx(folder, &overlapped);
          GetOverlappedResult(folder, &overlapped, &size, TRUE);
          return;
        }
        if(!GetOverlappedResult(folder, &overlapped, &size, TRUE)) return;
        // No bytes means too many changes to list.
        if(!size || relevant(buffer)) {
          ++project_files_changed;
          wake();
        }
      } while(WaitForSingleObject(stop, burst_ms) == WAIT_TIMEOUT);
    }
  };

  FileWatcher::FileWatcher(const std::filesystem::path &root, void (*wake)()) : state_(std::make_unique<State>()) {
    auto &s = *state_;
    s.folder = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    s.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    s.ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if(s.folder != INVALID_HANDLE_VALUE && s.stop && s.ready) s.thread = std::thread([&s, wake] { s.run(wake); });
  }
#else
  struct FileWatcher::State {};
  FileWatcher::FileWatcher(const std::filesystem::path &, void (*)()) {}
#endif
  FileWatcher::~FileWatcher() = default;
}
