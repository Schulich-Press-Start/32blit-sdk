#include <gtest/gtest.h>

#include "audio_alsa.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

struct pcm_params {};
struct pcm {
  pcm_config config{};
};

namespace {
using Clock = std::chrono::steady_clock;

// Model the PCM boundary, not the mixer/queue code being tested.
struct Device {
  std::mutex mutex;
  std::condition_variable changed;
  pcm handle;
  pcm_params params;
  unsigned rate = blit::sample_rate;
  unsigned channels = 1;
  unsigned min_rate = 8000;
  unsigned max_rate = 48000;
  bool available = true;
  bool s16 = true;
  bool blocked = false;
  bool wrong_mixer_thread = false;
  unsigned source_frames = 0;
  unsigned prepares = 0;
  unsigned closes = 0;
  unsigned waits = 0;
  unsigned failures = 0;
  size_t script_position = 0;
  std::vector<int> writes;
  std::vector<int16_t> submitted;
  std::thread::id owner = std::this_thread::get_id();
};
Device *device;

class AudioBackend : public testing::Test {
protected:
  void SetUp() override { device = &state; }

  bool wait_for_frames(unsigned frames) {
    std::unique_lock<std::mutex> lock(state.mutex);
    const auto deadline = Clock::now() + std::chrono::seconds(1);
    while(state.submitted.size() < size_t(frames) * state.channels)
      if(state.changed.wait_until(lock, deadline) == std::cv_status::timeout)
        return false;
    return true;
  }

  bool pump_until(blit_linux::AudioALSA &audio, unsigned frames) {
    const auto deadline = Clock::now() + std::chrono::seconds(1);
    while(Clock::now() < deadline) {
      {
        std::lock_guard<std::mutex> lock(state.mutex);
        if(state.submitted.size() >= size_t(frames) * state.channels)
          return true;
      }
      audio.update();
      std::this_thread::yield();
    }
    return false;
  }

  bool wait_for_io(bool failure) {
    std::unique_lock<std::mutex> lock(state.mutex);
    const auto deadline = Clock::now() + std::chrono::seconds(1);
    while((failure && state.failures == 0) || (!failure && state.waits == 0))
      if(state.changed.wait_until(lock, deadline) == std::cv_status::timeout)
        return false;
    return true;
  }

  Device state;
};
}

namespace blit {
uint16_t get_audio_frame() {
  std::lock_guard<std::mutex> lock(device->mutex);
  device->wrong_mixer_thread |= std::this_thread::get_id() != device->owner;
  return uint16_t(0x8000 + (device->source_frames++ % 2048));
}
}

extern "C" {
struct pcm_params *pcm_params_get(unsigned card, unsigned index, unsigned) {
  if(!device->available || card != 0 || index != 0) {
    errno = EBUSY;
    return nullptr;
  }
  return &device->params;
}
void pcm_params_free(struct pcm_params *) {}
int pcm_params_format_test(struct pcm_params *, enum pcm_format format) {
  return device->s16 && format == PCM_FORMAT_S16_LE;
}
unsigned pcm_params_get_min(const struct pcm_params *, enum pcm_param param) {
  switch(param) {
    case PCM_PARAM_RATE: return device->min_rate;
    case PCM_PARAM_CHANNELS: return 1;
    case PCM_PARAM_PERIOD_SIZE: return 16;
    case PCM_PARAM_PERIODS: return 2;
    default: return 0;
  }
}
unsigned pcm_params_get_max(const struct pcm_params *, enum pcm_param param) {
  switch(param) {
    case PCM_PARAM_RATE: return device->max_rate;
    case PCM_PARAM_CHANNELS: return 2;
    case PCM_PARAM_PERIOD_SIZE: return 16;
    case PCM_PARAM_PERIODS: return 2;
    default: return 0;
  }
}
struct pcm *pcm_open(unsigned, unsigned, unsigned flags, const struct pcm_config *config) {
  if(config->rate != device->rate || config->channels != device->channels
      || config->period_size != 16 || config->period_count != 2
      || !(flags & PCM_NONBLOCK) || !(flags & PCM_NORESTART)) {
    errno = EINVAL;
    return nullptr;
  }
  device->handle.config = *config;
  return &device->handle;
}
int pcm_is_ready(const struct pcm *handle) { return handle != nullptr; }
const struct pcm_config *pcm_get_config(const struct pcm *handle) { return &handle->config; }
const char *pcm_get_error(const struct pcm *) { return "simulated PCM error"; }
int pcm_prepare(struct pcm *) {
  std::lock_guard<std::mutex> lock(device->mutex);
  ++device->prepares;
  return 0;
}
int pcm_stop(struct pcm *) { return 0; }
int pcm_close(struct pcm *) {
  std::lock_guard<std::mutex> lock(device->mutex);
  ++device->closes;
  return 0;
}
int pcm_writei(struct pcm *handle, const void *data, unsigned frames) {
  std::lock_guard<std::mutex> lock(device->mutex);
  int result = int(frames);
  if(device->blocked)
    result = -EAGAIN;
  else if(device->script_position < device->writes.size())
    result = device->writes[device->script_position++];
  if(result < 0) {
    errno = -result;
    if(errno == EIO)
      ++device->failures;
    device->changed.notify_all();
    return -1;
  }
  const unsigned accepted = std::min(frames, unsigned(result));
  const auto *samples = static_cast<const int16_t *>(data);
  device->submitted.insert(device->submitted.end(), samples,
      samples + size_t(accepted) * handle->config.channels);
  device->changed.notify_all();
  return int(accepted);
}
int pcm_wait(struct pcm *, int timeout) {
  std::unique_lock<std::mutex> lock(device->mutex);
  ++device->waits;
  device->changed.notify_all();
  if(device->blocked)
    device->changed.wait_for(lock, std::chrono::milliseconds(timeout));
  return 0;
}
}

TEST_F(AudioBackend, NativeFormatUsesGameThreadAndPreservesSamples) {
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_frames(32));
  audio.shutdown();
  EXPECT_FALSE(state.wrong_mixer_thread);
  ASSERT_EQ(state.submitted.size(), 32u);
  for(size_t i = 0; i < state.submitted.size(); ++i)
    EXPECT_EQ(state.submitted[i], int16_t(i));
}

TEST_F(AudioBackend, NegotiatesStereoAndRetainsShortWriteTailsThroughRecovery) {
  state.channels = 2;
  state.writes = {7, -EINTR, -EAGAIN, 0, 3, -EPIPE, 2, 1024};
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_frames(32));
  audio.shutdown();
  EXPECT_EQ(audio.underruns(), 1u);
  EXPECT_EQ(state.prepares, 2u);
  ASSERT_EQ(state.submitted.size(), 64u);
  for(unsigned frame = 0; frame < 32; ++frame) {
    EXPECT_EQ(state.submitted[frame * 2], int16_t(frame));
    EXPECT_EQ(state.submitted[frame * 2 + 1], int16_t(frame));
  }
}

TEST_F(AudioBackend, SelectsSupportedHardwareRateAndDuplicatesStereoFrames) {
  state.rate = 48000;
  state.channels = 2;
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_frames(32));
  audio.shutdown();
  ASSERT_EQ(state.submitted.size(), 64u);
  for(unsigned frame = 0; frame < 32; ++frame) {
    const int16_t expected = int16_t(uint64_t(frame) * blit::sample_rate / 48000);
    EXPECT_EQ(state.submitted[frame * 2], expected);
    EXPECT_EQ(state.submitted[frame * 2 + 1], expected);
  }
}

TEST_F(AudioBackend, UsesCapabilityBoundaryWhenStandardRatesAreUnavailable) {
  state.rate = state.min_rate = state.max_rate = 32000;
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_frames(32));
  audio.shutdown();
  EXPECT_EQ(state.handle.config.rate, 32000u);
}

TEST_F(AudioBackend, MainThreadCanRefillPeriodsWithoutConcurrentMixing) {
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_frames(32));
  ASSERT_TRUE(pump_until(audio, 64));
  audio.shutdown();
  EXPECT_FALSE(state.wrong_mixer_thread);
  ASSERT_GE(state.submitted.size(), 64u);
  for(size_t i = 0; i < state.submitted.size(); ++i)
    EXPECT_EQ(state.submitted[i], int16_t(i));
}

TEST_F(AudioBackend, ShutdownWakesWorkerWaitingForGameSamples) {
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_frames(32));
  const auto before = Clock::now();
  audio.shutdown();
  EXPECT_LT(Clock::now() - before, std::chrono::milliseconds(250));
  EXPECT_EQ(state.closes, 1u);
}

TEST_F(AudioBackend, ShutdownCancelsFullDeviceWithoutDraining) {
  state.blocked = true;
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_io(false));
  const auto before = Clock::now();
  audio.shutdown();
  EXPECT_LT(Clock::now() - before, std::chrono::milliseconds(250));
  EXPECT_EQ(state.closes, 1u);
}

TEST_F(AudioBackend, FatalOutputStillJoinsAndClosesDevice) {
  state.writes = {-EIO};
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_io(true));
  audio.shutdown();
  EXPECT_EQ(state.closes, 1u);
}

TEST_F(AudioBackend, BusyOrUnsupportedDevicesDoNotStartTheMixer) {
  blit_linux::AudioALSA audio;
  state.available = false;
  EXPECT_FALSE(audio.init());
  state.available = true;
  state.s16 = false;
  EXPECT_FALSE(audio.init());
  audio.update();
  EXPECT_EQ(state.source_frames, 0u);
  EXPECT_EQ(state.closes, 0u);
}

TEST_F(AudioBackend, ReinitializationReleasesThePreviousStream) {
  blit_linux::AudioALSA audio;
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_frames(32));
  ASSERT_TRUE(audio.init());
  ASSERT_TRUE(wait_for_frames(64));
  audio.shutdown();
  audio.shutdown();
  EXPECT_EQ(state.closes, 2u);
}
