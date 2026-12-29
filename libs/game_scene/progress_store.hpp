#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace sdk {
  /// @brief Outcome of reading a save file.
  enum class ProgressReadResult {
    /// @brief The file was read.
    loaded,
    /// @brief No save file exists yet.
    missing,
    /// @brief The file exists but could not be used; the reason is reported.
    error
  };

  /// @brief Native scene games store opaque bytes in the HAL's save directory. The filename
  /// must be a single Windows-compatible UTF-8 leaf, not a path or device name.
  /// On missing or error, payload is cleared; error is set only on failure.
  /// @param filename Single file name in the save directory.
  /// @param max_bytes Largest file accepted; larger files are an error.
  /// @param payload Receives the file's bytes.
  /// @param error Receives the reason on error.
  /// @return loaded, missing or error.
  ProgressReadResult read_progress(std::string_view filename, std::size_t max_bytes,
                                  std::string &payload, std::string &error);

  /// @brief Stage and close the complete payload before replacing the previous file.
  /// This preserves the previous save on write failure, but does not guarantee
  /// persistence across power loss. Error is cleared on success.
  /// @param filename Single file name in the save directory.
  /// @param payload Bytes to store.
  /// @param error Receives the reason on failure.
  /// @return true when the file was replaced.
  bool write_progress(std::string_view filename, std::string_view payload, std::string &error);

  /// @brief Named text values saved under a game id and version. Values may contain any text, including spaces,
  /// quotes and new lines.
  ///
  /// Use read_record() and write_record() to keep it in the save directory. Set and read values outside the
  /// per-frame path: each call may allocate.
  class SaveRecord {
  public:
    /// @brief Create an empty record for one game.
    /// @param game_id Name that marks the file as this game's save; no spaces or line breaks.
    /// @param version Version the game writes. read_record() refuses files saved by a newer version.
    SaveRecord(std::string_view game_id, int version);

    /// @brief Name that marks the file as this game's save.
    /// @return The game id given to the constructor.
    const std::string &game_id() const { return game_id_; }
    /// @brief Version the game writes, and the newest version it reads.
    /// @return The version given to the constructor.
    int version() const { return version_; }
    /// @brief Version of the file read by the last successful read_record(), so older saves can be migrated.
    /// @return 1..version(), or 0 if nothing has been read.
    int saved_version() const { return saved_version_; }

    /// @brief Store a text value, replacing any value with the same key.
    /// @param key Non-empty name without '=' or line breaks.
    /// @param value Any text.
    /// @return False, leaving the record unchanged, if the key is invalid.
    bool set(std::string_view key, std::string_view value);
    /// @brief Store a whole number, replacing any value with the same key.
    /// @param key Non-empty name without '=' or line breaks.
    /// @param value Number to store as text.
    /// @return False, leaving the record unchanged, if the key is invalid.
    bool set(std::string_view key, int value);
    /// @brief Read a stored text value.
    /// @param key Name given to set().
    /// @return The text, valid until this record changes; empty if the key is missing.
    std::string_view text(std::string_view key) const;
    /// @brief Read a stored whole number.
    /// @param key Name given to set().
    /// @param value Receives the number; unchanged on failure.
    /// @return False if the key is missing or its text is not a whole number.
    bool number(std::string_view key, int &value) const;
    /// @brief Remove every value. The game id and version stay.
    void clear();

  private:
    friend ProgressReadResult read_record(std::string_view filename, SaveRecord &record);
    friend bool write_record(std::string_view filename, const SaveRecord &record);

    struct Value {
      std::string key;
      std::string text;
    };

    std::string game_id_;
    int version_ = 0;
    int saved_version_ = 0;
    std::vector<Value> values_;
  };

  /// @brief Read a record written by write_record(). On failure the reason is logged once.
  ///
  /// A file with another game id, a version newer than record.version(), or damaged contents is an error.
  /// Only a loaded file replaces the record's values and sets saved_version().
  /// @param filename Single file name in the save directory, as for read_progress().
  /// @param record Record whose game id and version the file must match.
  /// @return loaded, missing (no save yet), or error.
  ProgressReadResult read_record(std::string_view filename, SaveRecord &record);

  /// @brief Save a record, keeping the previous file if writing fails. On failure the reason is logged once.
  /// @param filename Single file name in the save directory, as for write_progress().
  /// @param record Values to save under its game id and version.
  /// @return True if the file was replaced.
  bool write_record(std::string_view filename, const SaveRecord &record);
}
