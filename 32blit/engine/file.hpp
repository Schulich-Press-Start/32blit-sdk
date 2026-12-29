#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

/** 32blit namespace */
namespace blit {

  /// @brief Flags for File::open(). Combine with `|`, for example `OpenMode::read | OpenMode::cached`.
  enum OpenMode {
    /// Open file for reading
    read  = 1 << 0,
    /// Open file for writing
    write = 1 << 1,
    /// Copy file to the temp area in flash for faster access
    cached = 1 << 2
  };

  /// @brief Bits of FileInfo::flags.
  enum FileFlags {
    /// Is a directory
    directory = 1
  };

  /// @brief One entry returned by list_files().
  struct FileInfo {
    /// Name of the file
    std::string name;
    /// Flags (see ::FileFlags)
    int flags;
    /// Size of the file
    uint32_t size;
  };

  bool is_storage_available();

  std::vector<FileInfo> list_files(const std::string &path, std::function<bool(const FileInfo &)> filter = nullptr);
  bool file_exists(const std::string &path);
  bool directory_exists(const std::string &path);

  bool create_directory(const std::string &path);

  bool rename_file(const std::string &old_name, const std::string &new_name);
  bool remove_file(const std::string &path);

  /**
   * Class for accessing files on the SD card (device), the game directory (SDL) or in memory.
   */
  class File final {
  public:
    /// @brief A closed file. Call open() before reading.
    File() = default;
    /// @brief Open a file by path; check is_open() for the result.
    /// @param filename Path relative to the game's data root.
    /// @param mode OpenMode flags.
    File(const std::string &filename, int mode = OpenMode::read) {open(filename, mode);}
    /// @brief Read from a block of memory as if it were a file. The memory is not copied and must outlive the File.
    /// @param buf Start of the data.
    /// @param buf_len Length of the data in bytes.
    File(const uint8_t *buf, uint32_t buf_len) {open(buf, buf_len);}
    File(const File &) = delete;
    /// @brief Take over another File's open handle; `other` is left closed.
    File(File &&other) noexcept {
      *this = std::move(other);
    }

    /// @brief Close the file.
    ~File() {
      close();
    }

    File &operator=(const File &) = delete;

    /// @brief Close this file, then take over `other`'s open handle.
    File &operator=(File &&other) noexcept {
      if (this != &other) {
        close();
        std::swap(fh, other.fh);
        std::swap(buf, other.buf);
        std::swap(buf_len, other.buf_len);
      }
      return *this;
    }

    bool open(const std::string &file, int mode = OpenMode::read);
    /// @brief Read from a block of memory as if it were a file. The memory is not copied and must outlive the File.
    /// @param buf Start of the data.
    /// @param buf_len Length of the data in bytes.
    /// @return Always true.
    bool open(const uint8_t *buf, uint32_t buf_len);
    int32_t read(uint32_t offset, uint32_t length, char *buffer);
    int32_t write(uint32_t offset, uint32_t length, const char *buffer);
    void close();
    uint32_t get_length();

    /** \returns `true` if file is open */
    bool is_open() const {
      return buf != nullptr || fh != nullptr;
    }

    /** \returns pointer to data for in-memory files */
    const uint8_t *get_ptr() const {
      return buf;
    }

    static void add_buffer_file(std::string path, const uint8_t *ptr, uint32_t len);

  private:
      void *fh = nullptr;

      // buffer "files"
      const uint8_t *buf = nullptr;
      uint32_t buf_len;
      bool is_cached = false;
  };
}
