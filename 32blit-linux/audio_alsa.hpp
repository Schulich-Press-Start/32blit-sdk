#pragma once

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "audio/audio.hpp"
#include "tinyalsa/include/tinyalsa/pcm.h"

namespace blit_linux {

/// ALSA audio output for the 32blit-linux port.
///
/// Opens the codec's PCM device, negotiates hardware parameters
/// (format, rate, channels), and plays the engine's mixed audio
/// stream on a dedicated thread so the game loop never blocks.
///
/// Format: negotiated from the kernel (prefers mono s16le 22050 Hz,
/// falls back to hardware capabilities with resampling/conversion).
/// Buffering: configurable period size/count.
/// Underrun recovery via pcm_prepare(), counted, non-fatal.
/// Thread: Dedicated \c std::thread; game thread never blocks.
class AudioALSA {
public:
  AudioALSA();
  ~AudioALSA();

  /// Open the PCM device, negotiate hardware parameters, and start
  /// the audio thread. Returns false if the device cannot be opened
  /// (the game still runs, just silently).
  bool init();

  /// Stop the audio thread and close the PCM device. Deadlock-safe:
  /// no mutex is held while joining the thread.
  void shutdown();

  /// Number of underruns since init() (for diagnostics / acceptance testing).
  unsigned int underruns() const { return underruns_.load(); }

private:
  void run();

  struct pcm_config pcm_cfg_;
  struct pcm *pcm_ = nullptr;
  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<unsigned int> underruns_{0};
};

} // namespace blit_linux