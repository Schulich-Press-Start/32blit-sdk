#include "audio_alsa.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>
#include <system_error>

namespace blit_linux {
namespace {

// The engine already clips its unsigned output to the full 16-bit range.
int16_t mixed_sample() {
  return static_cast<int16_t>(int32_t(blit::get_audio_frame()) - 0x8000);
}

unsigned clamp(unsigned value, unsigned minimum, unsigned maximum) {
  return std::max(minimum, std::min(value, maximum));
}

}

AudioALSA::~AudioALSA() {
  shutdown();
}

bool AudioALSA::open_device(unsigned card, unsigned device) {
  constexpr unsigned flags = PCM_OUT | PCM_NONBLOCK | PCM_NORESTART;
  std::unique_ptr<pcm_params, decltype(&pcm_params_free)> params(
      pcm_params_get(card, device, flags), pcm_params_free);
  if(!params || !pcm_params_format_test(params.get(), PCM_FORMAT_S16_LE))
    return false;

  const unsigned min_rate = pcm_params_get_min(params.get(), PCM_PARAM_RATE);
  const unsigned max_rate = pcm_params_get_max(params.get(), PCM_PARAM_RATE);
  const unsigned min_channels = pcm_params_get_min(params.get(), PCM_PARAM_CHANNELS);
  const unsigned max_channels = pcm_params_get_max(params.get(), PCM_PARAM_CHANNELS);
  const unsigned min_size = pcm_params_get_min(params.get(), PCM_PARAM_PERIOD_SIZE);
  const unsigned max_size = pcm_params_get_max(params.get(), PCM_PARAM_PERIOD_SIZE);
  const unsigned min_periods = pcm_params_get_min(params.get(), PCM_PARAM_PERIODS);
  const unsigned max_periods = pcm_params_get_max(params.get(), PCM_PARAM_PERIODS);
  if(!min_rate || !min_size || !min_periods)
    return false;

  const unsigned rates[] = {blit::sample_rate, 48000, 44100, min_rate, max_rate};
  const unsigned counts[] = {clamp(3, min_periods, max_periods), min_periods};
  for(unsigned r = 0; r < sizeof(rates) / sizeof(rates[0]); ++r) {
    const unsigned rate = rates[r];
    if(rate < min_rate || rate > max_rate)
      continue;
    bool duplicate = false;
    for(unsigned previous = 0; previous < r; ++previous)
      duplicate |= rates[previous] == rate;
    if(duplicate)
      continue;

    // Aim for roughly 10 ms periods, constrained by the hardware's limits.
    unsigned size = 1;
    while(size < rate / 100 && size <= max_size / 2)
      size *= 2;
    const unsigned sizes[] = {clamp(size, min_size, max_size), min_size};
    for(unsigned channels = 1; channels <= 2; ++channels) {
      if(channels < min_channels || channels > max_channels)
        continue;
      for(unsigned s = 0; s < 2; ++s) {
        if(s && sizes[s] == sizes[0])
          continue;
        for(unsigned c = 0; c < 2; ++c) {
          if(c && counts[c] == counts[0])
            continue;
          pcm_config config{};
          config.channels = channels;
          config.rate = rate;
          config.format = PCM_FORMAT_S16_LE;
          config.period_size = sizes[s];
          config.period_count = counts[c];
          config.start_threshold = sizes[s] * counts[c];
          pcm *candidate = pcm_open(card, device, flags, &config);
          if(candidate && pcm_is_ready(candidate)) {
            pcm_ = candidate;
            pcm_cfg_ = *pcm_get_config(pcm_);
            std::fprintf(stderr, "ALSA: opened hw:%u,%u S16_LE %u Hz %u channel(s), %ux%u frames\n",
                card, device, pcm_cfg_.rate, pcm_cfg_.channels,
                pcm_cfg_.period_count, pcm_cfg_.period_size);
            return true;
          }
          if(candidate)
            pcm_close(candidate);
        }
      }
    }
  }
  std::fprintf(stderr, "ALSA: hw:%u,%u has no usable S16 mono/stereo configuration\n", card, device);
  return false;
}

bool AudioALSA::init() {
  shutdown();
  for(unsigned card = 0; card < 8 && !pcm_; ++card)
    for(unsigned device = 0; device < 4 && !pcm_; ++device)
      open_device(card, device);
  if(!pcm_)
    return false;
  if(pcm_prepare(pcm_) < 0) {
    std::fprintf(stderr, "ALSA: prepare failed: %s\n", pcm_get_error(pcm_));
    shutdown();
    return false;
  }

  periods_.resize(size_t(queue_size) * pcm_cfg_.period_size * pcm_cfg_.channels);
  output_.reset(pcm_cfg_.rate);
  read_ = write_ = queued_ = 0;
  underruns_ = 0;
  frames_written_ = 0;
  running_ = true;
  update();
  try {
    thread_ = std::thread(&AudioALSA::run, this);
  } catch(const std::system_error &error) {
    std::fprintf(stderr, "ALSA: cannot start output worker: %s\n", error.what());
    shutdown();
    return false;
  }
  return true;
}

void AudioALSA::update() {
  const size_t samples = size_t(pcm_cfg_.period_size) * pcm_cfg_.channels;
  for(unsigned produced = 0; running_ && produced < queue_size; ++produced) {
    unsigned slot;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if(queued_ == queue_size)
        return;
      slot = write_;
    }
    // Mixing can invoke game-supplied sample callbacks. Never hold the queue
    // mutex here; even exit() from a callback must be able to join the worker.
    output_.fill(periods_.data() + slot * samples, pcm_cfg_.period_size,
        pcm_cfg_.channels, mixed_sample);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if(!running_)
        return;
      write_ = (write_ + 1) % queue_size;
      ++queued_;
    }
    ready_.notify_one();
  }
}

bool AudioALSA::recover(int error) {
  if(error != EPIPE && error != ESTRPIPE) {
    std::fprintf(stderr, "ALSA: output failed: %s\n", std::strerror(error));
    return false;
  }
  if(error == EPIPE)
    ++underruns_;
  if(pcm_prepare(pcm_) < 0) {
    std::fprintf(stderr, "ALSA: recovery failed: %s\n", pcm_get_error(pcm_));
    return false;
  }
  return true;
}

bool AudioALSA::write_period(const int16_t *samples) {
  unsigned offset = 0;
  while(running_ && offset < pcm_cfg_.period_size) {
    const int written = pcm_writei(pcm_, samples + size_t(offset) * pcm_cfg_.channels,
        pcm_cfg_.period_size - offset);
    if(written > 0) {
      offset += unsigned(written);
      frames_written_ += unsigned(written);
      continue;
    }
    const int error = errno;
    if(written < 0 && error == EINTR)
      continue;
    if(written == 0 || error == EAGAIN) {
      // Nonblocking writes and a bounded readiness wait keep shutdown finite.
      if(pcm_wait(pcm_, 20) >= 0)
        continue;
      if(errno == EINTR)
        continue;
      if(!recover(errno))
        return false;
    } else if(!recover(error)) {
      return false;
    }
  }
  return running_;
}

void AudioALSA::run() {
  const size_t samples = size_t(pcm_cfg_.period_size) * pcm_cfg_.channels;
  while(running_) {
    std::unique_lock<std::mutex> lock(mutex_);
    while(running_ && queued_ == 0)
      ready_.wait(lock);
    if(!running_)
      return;
    const int16_t *period = periods_.data() + read_ * samples;
    lock.unlock();
    if(!write_period(period)) {
      running_ = false;
      return;
    }
    lock.lock();
    read_ = (read_ + 1) % queue_size;
    --queued_;
  }
}

void AudioALSA::shutdown() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
  }
  ready_.notify_one();
  if(thread_.joinable())
    thread_.join();
  if(pcm_) {
    pcm_stop(pcm_);
    pcm_close(pcm_);
    pcm_ = nullptr;
    std::fprintf(stderr, "ALSA: stopped frames=%llu underruns=%u\n",
        static_cast<unsigned long long>(frames_written_), underruns_.load());
  }
}

}