#pragma once

#include <string>

#include "audio/audio.hpp"
#include "engine/file.hpp"

namespace blit {

  /// @brief Plays an MP3 file through one audio channel, decoding it as it plays.
  ///
  /// Files that are not mono at 22050 Hz are converted while decoding. Call update() from the game's update()
  /// so the stream can decode ahead. The stream must outlive playback on its channel.
  class MP3Stream final {
  public:

    /// @brief Options for play().
    enum PlayFlags {
      /// Restart from the beginning instead of resuming.
      from_start = (1 << 0),
      /// Start again when the end is reached.
      loop       = (1 << 1)
    };

    /// @brief An empty stream. Call load() before play().
    MP3Stream();
    /// @brief Free the decoder and the file buffer.
    ~MP3Stream();

    /// @brief Open an MP3 file and buffer its start. Stops any current playback.
    /// @param filename Path relative to the game's data root (or a buffer file added with File::add_buffer_file()).
    /// @param do_duration_calc Decode the whole file once to measure its length for get_duration_ms(). Slow for long files.
    /// @return false when the file is missing or empty.
    bool load(std::string filename, bool do_duration_calc = false);

    /// @brief Start or resume playback on a channel. Does nothing before a successful load().
    /// @param channel Index into blit::channels, 0 to 7. The stream takes over that channel's waveform.
    /// @param flags PlayFlags.
    void play(int channel, int flags = 0);
    /// @brief Stop playback, keeping the position for the next play().
    void pause();
    /// @brief Go back to the start, continuing to play if it was playing.
    void restart();

    /// @brief Test whether the stream is playing.
    /// @return true while its channel is sounding.
    bool get_playing() const;
    /// @brief The flags passed to the last play().
    /// @return PlayFlags bits.
    int get_play_flags() const;

    /// @brief Decode ahead into the play buffers. Call once per game update while playing.
    void update();

    /// @brief Playback position.
    /// @return Samples played since the start. Only valid after play().
    unsigned int get_current_sample() const;
    /// @brief Length of the loaded file.
    /// @return Duration in milliseconds, or 0 unless load() was asked to measure it.
    int get_duration_ms() const;

  private:
    void decode(int buf_index);
    int calc_duration();

    void read(int32_t len);

    static void static_callback(AudioChannel &channel);
    void callback(AudioChannel &channel);

    // file io
    blit::File file;
    uint32_t file_offset = 0;

    static const int file_buffer_size = 1024 * 4;
    uint8_t *file_buffer = nullptr;
    int32_t file_buffer_filled = 0;

    int channel = -1;
    int play_flags = 0;

    // decoding
    void *mp3dec = nullptr;
    bool need_convert = false;

    static const int audio_buf_size = 1152;
    int16_t audio_buf[2][audio_buf_size];
    int16_t *current_sample = nullptr, *end_sample = nullptr;
    int data_size[2]{};
    int cur_audio_buf = 0;

    unsigned int buffered_samples = 0;
    int duration_ms = 0;
  };
}
