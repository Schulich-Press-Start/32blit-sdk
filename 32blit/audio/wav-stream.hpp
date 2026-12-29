#pragma once

#include <string>

#include "audio/audio.hpp"
#include "engine/file.hpp"

namespace blit {

  /// @brief Plays a WAV file through one audio channel, reading it in small blocks as it plays.
  ///
  /// Only uncompressed mono PCM at 22050 or 11025 Hz is accepted. Call update() from the game's update() so the
  /// stream can refill its buffers. The stream must outlive playback on its channel.
  class WavStream final {
  public:

    /// @brief Options for play().
    enum PlayFlags {
      /// Restart from the beginning instead of resuming.
      from_start = (1 << 0),
      /// Start again when the end is reached.
      loop       = (1 << 1)
    };

    /// @brief An empty stream. Call load() before play().
    WavStream();
    /// @brief Free the file buffers.
    ~WavStream();

    /// @brief Open a WAV file and buffer its start. Stops any current playback.
    /// @param filename Path relative to the game's data root (or a buffer file added with File::add_buffer_file()).
    /// @return false when the file is missing or is not mono PCM at 22050 or 11025 Hz.
    bool load(std::string filename);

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

    /// @brief Refill the read buffers. Call once per game update while playing.
    void update();

    /// @brief Playback position.
    /// @return Samples played since the start. Only valid after play().
    unsigned int get_current_sample() const;
    /// @brief Length of the loaded file.
    /// @return Duration in milliseconds.
    int get_duration_ms() const;

  private:
    void read(int buffer);

    static void static_callback(AudioChannel &channel);
    void callback(AudioChannel &channel);

    // file io
    blit::File file;
    uint32_t file_offset = 0;
    // length of data from the header
    uint32_t file_data_len = 0;

    static const int file_buffer_size = 1024;
    uint8_t *file_buffers[2] = {nullptr, nullptr};
    int32_t file_buffer_filled[2] = {0, 0};

    int channel = -1;
    int play_flags = 0;

    // decoding
    const uint8_t *data_end, *current_sample;
    uint8_t bits_per_sample;
    uint16_t sample_rate;
    int cur_play_buf = 0;

    unsigned int buffered_samples = 0;
    int duration_ms = 0;
  };
}
