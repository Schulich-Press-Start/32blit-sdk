#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "audio_output.hpp"
#include "tinyalsa/include/tinyalsa/pcm.h"

namespace blit_linux {

/// Main-thread mixer with a bounded queue and a PCM-only output worker.
/// Prefers native 22050 Hz mono S16; converts to supported mono/stereo output.
class AudioALSA {
public:
  AudioALSA() = default;
  ~AudioALSA();

  /// Call after game initialization. Missing/unsupported hardware is nonfatal.
  bool init();

  /// Fill free periods on the game thread, outside any game callback lock.
  void update();

  /// Cancel output, join the worker, then release the PCM device.
  void shutdown();

  unsigned int underruns() const { return underruns_.load(); }

private:
  bool open_device(unsigned card, unsigned device);
  bool write_period(const int16_t *samples);
  bool recover(int error);
  void run();

  static constexpr unsigned queue_size = 2;
  pcm_config pcm_cfg_{};
  pcm *pcm_ = nullptr;
  AudioOutput output_;
  std::vector<int16_t> periods_;
  std::mutex mutex_;
  std::condition_variable ready_;
  unsigned read_ = 0;
  unsigned write_ = 0;
  unsigned queued_ = 0;
  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<unsigned> underruns_{0};
  uint64_t frames_written_ = 0;
};

}