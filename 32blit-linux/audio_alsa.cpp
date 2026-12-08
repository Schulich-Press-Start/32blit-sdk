#include "audio_alsa.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "engine/api_private.hpp"

namespace blit_linux {

// Linear-interpolating sample rate converter.
// Preserves fractional position across periods for continuity.
class SampleRateConverter {
public:
  SampleRateConverter(double in_rate, double out_rate)
      : phase_(0.0), ratio_(out_rate / in_rate), prev_(0), next_(0) {}

  /// Convert one input sample, producing 0 or more output samples.
  /// Returns the number of output samples written to out.
  int process(int16_t input, int16_t *out, int max_out) {
    prev_ = next_;
    next_ = input;
    int produced = 0;

    // phase_ is the next output time in input-sample units.
    // Produce outputs at phase_ while it falls within the current input sample.
    while (produced < max_out) {
      if (phase_ >= 1.0)
        break; // need the next input sample before we can interpolate further
      double frac = phase_;
      double sample = prev_ * (1.0 - frac) + next_ * frac;
      out[produced++] = static_cast<int16_t>(sample);
      phase_ += 1.0 / ratio_; // advance to next output time
    }
    phase_ -= 1.0; // wrap back into [0, 1)
    return produced;
  }

private:
  double phase_;
  double ratio_;
  int16_t prev_;
  int16_t next_;
};

// Mono-to-stereo duplicator.
class StereoDuplicator {
public:
  int process(const int16_t *mono, int16_t *stereo, int mono_count,
              int max_stereo_frames) {
    int frames = mono_count < max_stereo_frames ? mono_count : max_stereo_frames;
    for (int i = 0; i < frames; i++) {
      stereo[2 * i] = mono[i];
      stereo[2 * i + 1] = mono[i];
    }
    return frames;
  }
};

AudioALSA::AudioALSA() {
  pcm_cfg_ = {};
  pcm_cfg_.channels = 1;
  pcm_cfg_.rate = blit::sample_rate;        // 22050 Hz (requested)
  pcm_cfg_.format = PCM_FORMAT_S16_LE;
  pcm_cfg_.period_size = 256;               // 256 frames per period (~11.6 ms)
  pcm_cfg_.period_count = 3;                // 3 periods in the ring buffer
  pcm_cfg_.start_threshold = 256;
  pcm_cfg_.stop_threshold = 0;              // use driver default
  pcm_cfg_.silence_threshold = 0;           // use driver default
}

AudioALSA::~AudioALSA() {
  shutdown();
}

bool AudioALSA::init() {
  // Auto-probe for the first available playback PCM device.
  // Try cards 0-7, and for each card try subdevices 0-3.
  // This handles cases where hw:0,0 is busy (e.g., owned by PulseAudio/PipeWire)
  // but a subdevice like hw:0,1 is free.
  for (unsigned int card = 0; card < 8; card++) {
    for (unsigned int device = 0; device < 4; device++) {
      pcm_ = pcm_open(card, device, PCM_OUT, &pcm_cfg_);
      if (pcm_ && pcm_is_ready(pcm_)) {
        fprintf(stderr, "ALSA: opened hw:%u,%u\n", card, device);
        goto device_found;
      }
      if (pcm_) {
        const char *err = pcm_get_error(pcm_);
        // Don't spam for EBUSY on device 0 if we'll try subdevices
        if (device > 0 || (err && std::strstr(err, "EBUSY") == nullptr)) {
          fprintf(stderr, "ALSA: card %u device %u failed: %s\n", card, device, err);
        }
        pcm_close(pcm_);
        pcm_ = nullptr;
      }
    }
  }

  if (!pcm_ || !pcm_is_ready(pcm_)) {
    fprintf(stderr, "ALSA: cannot open any PCM playback device (tried cards 0-7, devices 0-3)\n");
    fprintf(stderr, "       If a sound server (PulseAudio/PipeWire) is running, it may own hw:0,0.\n");
    fprintf(stderr, "       Try: pasuspender -- %s\n", "your_game_binary");
    return false;
  }

device_found:

  // Prime the stream so the first write doesn't trip an underrun just
  // because the device was freshly opened and idle.
  if (pcm_prepare(pcm_) < 0) {
    fprintf(stderr, "ALSA: pcm_prepare failed: %s\n", pcm_get_error(pcm_));
    pcm_close(pcm_);
    pcm_ = nullptr;
    return false;
  }

  running_ = true;
  thread_ = std::thread([this] { run(); });
  return true;
}

void AudioALSA::shutdown() {
  if (!running_)
    return;

  running_ = false;
  if (thread_.joinable())
    thread_.join();

  unsigned int total = underruns_.load();
  if (total > 0)
    fprintf(stderr, "ALSA: %u underrun(s) total\n", total);

  if (pcm_) {
    pcm_drain(pcm_);
    pcm_close(pcm_);
    pcm_ = nullptr;
  }
}

void AudioALSA::run() {
  const unsigned int period_frames = pcm_cfg_.period_size;
  const unsigned int hw_channels = pcm_cfg_.channels;
  const unsigned int hw_rate = pcm_cfg_.rate;

  // Engine produces mono @ 22050 Hz.
  const unsigned int engine_rate = blit::sample_rate;

  // Resampler: engine_rate -> hw_rate
  SampleRateConverter resampler(engine_rate, hw_rate);

  // Stereo duplicator: mono -> hw_channels (if hw_channels == 2)
  StereoDuplicator duplicator;

  // Input buffer: engine samples (mono)
  std::vector<int16_t> engine_buffer(period_frames * 2);  // extra headroom

  // Resampled buffer: hw_rate mono
  std::vector<int16_t> resampled_buffer(period_frames * 2);

  // Output buffer: hw_channels interleaved
  std::vector<int16_t> out_buffer(period_frames * hw_channels * 2);

  while (running_) {
    // Fill engine_buffer from get_audio_frame().
    size_t frames_read = 0;
    for (unsigned int f = 0; f < period_frames * 2 && frames_read < period_frames * 2; f++) {
      int32_t sample = static_cast<int32_t>(blit::get_audio_frame()) - 0x8000;
      if (sample > 32767)
        sample = 32767;
      if (sample < -32768)
        sample = -32768;
      engine_buffer[frames_read++] = static_cast<int16_t>(sample);
    }

    // Resample engine_rate -> hw_rate (mono to mono)
    int resampled_count = 0;
    for (size_t i = 0; i < frames_read; i++) {
      resampled_count += resampler.process(engine_buffer[i],
                                           &resampled_buffer[resampled_count],
                                           period_frames * 2 - resampled_count);
    }

    // Duplicate mono -> hw_channels if needed
    int out_frames = 0;
    if (hw_channels == 1) {
      out_frames = resampled_count;
      std::memcpy(out_buffer.data(), resampled_buffer.data(),
                  resampled_count * sizeof(int16_t));
    } else {
      out_frames = duplicator.process(resampled_buffer.data(),
                                      out_buffer.data(), resampled_count,
                                      period_frames * hw_channels);
    }

    // Write frames to PCM (hw_frames, not samples)
    unsigned int hw_frames = static_cast<unsigned int>(out_frames / hw_channels);
    if (hw_frames == 0)
      continue;

    int written = pcm_writei(pcm_, out_buffer.data(), hw_frames);
    if (written < 0) {
      // Underrun (EPIPE) or other error; recover via pcm_prepare().
      unsigned int count = underruns_.fetch_add(1) + 1;
      fprintf(stderr, "ALSA: underrun #%u\n", count);
      if (pcm_prepare(pcm_) < 0) {
        fprintf(stderr, "ALSA: pcm_prepare failed\n");
        break;
      }
      // Retry the write after prepare.
      written = pcm_writei(pcm_, out_buffer.data(), hw_frames);
      if (written < 0) {
        fprintf(stderr, "ALSA: pcm_writei failed: %s\n", pcm_get_error(pcm_));
        break;
      }
    }
  }
}

} // namespace blit_linux