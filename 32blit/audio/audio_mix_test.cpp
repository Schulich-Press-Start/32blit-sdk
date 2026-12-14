#include "audio/audio.hpp"
#include "engine/api_private.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdlib>
#include <new>

namespace {
  bool count_allocations = false;
  size_t allocation_count = 0;
}

// Count only the explicitly measured engine calls, not GoogleTest's allocations.
void *operator new(size_t size) {
  if(count_allocations) ++allocation_count;
  if(void *p = std::malloc(size ? size : 1)) return p;
  throw std::bad_alloc();
}
void *operator new[](size_t size) { return ::operator new(size); }
void *operator new(size_t size, const std::nothrow_t &) noexcept {
  if(count_allocations) ++allocation_count;
  return std::malloc(size ? size : 1);
}
void *operator new[](size_t size, const std::nothrow_t &tag) noexcept {
  return ::operator new(size, tag);
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, size_t) noexcept { std::free(p); }
void operator delete[](void *p, size_t) noexcept { std::free(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { std::free(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { std::free(p); }

namespace {
  blit::AudioChannel engine_channels[CHANNEL_COUNT];
  const blit::APIConst mixer_api = [] {
    blit::APIConst api{};
    api.channels = engine_channels;
    return api;
  }();
  blit::APIData mixer_data;

  // Descriptors outlive all attachments. Only caller-serialized borrowed state
  // changes; the descriptor and callback addresses never do.
  const int16_t *cue_data = nullptr;
  size_t cue_size = 0, cue_cursor = 0;
  unsigned sample_calls = 0, playing_calls = 0, replacement_calls = 0;
  unsigned wave_refills = 0;

  int16_t cue_sample() {
    ++sample_calls;
    return cue_cursor < cue_size ? cue_data[cue_cursor++] : 0;
  }
  bool cue_playing() {
    ++playing_calls;
    return cue_cursor < cue_size;
  }
  int16_t replacement_sample() {
    ++replacement_calls;
    return -321;
  }
  bool replacement_playing() { return true; }
  const blit::AudioMixSource cue_source{cue_sample, cue_playing};
  const blit::AudioMixSource replacement_source{replacement_sample, replacement_playing};

  void refill_wave(blit::AudioChannel &channel) {
    ++wave_refills;
    for(auto &sample : channel.wave_buffer) sample = 1234;
  }

  int pcm() { return int(blit::get_audio_frame()) - 0x8000; }
  int clip(int sample) { return sample < -32768 ? -32768 : (sample > 32767 ? 32767 : sample); }
  int scaled(int sample, uint16_t volume) { return (int64_t(sample) * volume) >> 16; }

  class AudioMix : public testing::Test {
  protected:
    void SetUp() override {
      blit::set_audio_mix_source(nullptr);
      for(auto &channel : engine_channels) channel = blit::AudioChannel{};
      blit::volume = 0xffff;
      cue_data = nullptr;
      cue_size = cue_cursor = 0;
      sample_calls = playing_calls = replacement_calls = wave_refills = 0;
    }
    void TearDown() override {
      // Detach before releasing any borrowed PCM state.
      blit::set_audio_mix_source(nullptr);
      cue_data = nullptr;
      cue_size = cue_cursor = 0;
      count_allocations = false;
    }
    void synth(int16_t sample, unsigned count = 1, uint16_t volume = 0xffff) {
      for(unsigned i = 0; i < count; ++i) {
        auto &channel = engine_channels[i];
        channel.waveforms = blit::Waveform::WAVE;
        channel.frequency = 0;
        channel.volume = volume;
        channel.trigger_sustain();
        for(auto &value : channel.wave_buffer) value = sample;
      }
    }
    template<size_t N> void attach(const int16_t (&data)[N]) {
      cue_data = data;
      cue_size = N;
      cue_cursor = 0;
      blit::set_audio_mix_source(&cue_source);
    }
  };
}

namespace blit {
  const APIConst &api = mixer_api;
  APIData &api_data = mixer_data;
}

TEST_F(AudioMix, NullSourcePreservesEightSynthChannelsAndVolumePCM) {
  const int16_t levels[] = {-32768, -20000, -1, 0, 1, 12345, 32767};
  const uint16_t master_volumes[] = {0, 1, 16384, 32768, 65535};
  for(const auto level : levels) {
    for(const auto master : master_volumes) {
      synth(level, CHANNEL_COUNT, 50000);
      blit::volume = master;
      const int channel_sample = scaled(scaled(level, 65535), 50000);
      const int expected = clip(scaled(channel_sample * CHANNEL_COUNT, master));
      EXPECT_EQ(pcm(), expected);
    }
  }
  EXPECT_EQ(blit::audio_mix_source(), nullptr);
  EXPECT_EQ(sample_calls, 0u);
  EXPECT_EQ(playing_calls, 0u);
}

TEST_F(AudioMix, AuxiliaryAdditionFollowsSynthClippingAndSaturatesBothSigns) {
  static const int16_t positive_cue[] = {10000, -1000};
  synth(10000, CHANNEL_COUNT);
  attach(positive_cue);
  EXPECT_EQ(pcm(), 32767);
  // Moving away from a clipped synth peak must not clip the pre-synth sum.
  EXPECT_EQ(pcm(), 31767);

  static const int16_t negative_cue[] = {-10000, 1000};
  synth(-10000, CHANNEL_COUNT);
  attach(negative_cue);
  EXPECT_EQ(pcm(), -32768);
  EXPECT_EQ(pcm(), -31768);
  EXPECT_EQ(sample_calls, 4u);
}

TEST_F(AudioMix, AuxiliaryPCMBypassesMasterVolumeAndKeepsMutedEngineActive) {
  static const int16_t data[] = {32767, -32768, 1200, -2000};
  synth(14000, CHANNEL_COUNT);
  blit::volume = 0;
  attach(data);
  for(const auto expected : data) {
    EXPECT_TRUE(blit::is_audio_playing());
    EXPECT_EQ(pcm(), expected);
  }
  EXPECT_FALSE(blit::is_audio_playing());
  EXPECT_EQ(pcm(), 0);
  EXPECT_EQ(sample_calls, 5u);
  EXPECT_EQ(playing_calls, 5u);
}

TEST_F(AudioMix, ActivityProbesNeverConsumePCMAndFallBackToSynthActivity) {
  static const int16_t data[] = {1300};
  synth(4000);
  attach(data);
  EXPECT_TRUE(blit::is_audio_playing());
  EXPECT_TRUE(blit::is_audio_playing());
  EXPECT_EQ(cue_cursor, 0u);
  EXPECT_EQ(sample_calls, 0u);
  const int synth_sample = scaled(scaled(scaled(4000, 65535), 65535), 65535);
  EXPECT_EQ(pcm(), synth_sample + 1300);
  EXPECT_TRUE(blit::is_audio_playing());
  blit::volume = 0;
  EXPECT_FALSE(blit::is_audio_playing());
  blit::volume = 65535;
  engine_channels[0].off();
  EXPECT_FALSE(blit::is_audio_playing());
  EXPECT_EQ(playing_calls, 5u);
  EXPECT_EQ(sample_calls, 1u);
}

TEST_F(AudioMix, AttachReplacementAndDetachDoNotRetainBorrowedVoiceState) {
  static const int16_t first[] = {2200, 3300};
  synth(1000);
  const int synth_sample = scaled(scaled(scaled(1000, 65535), 65535), 65535);
  attach(first);
  EXPECT_EQ(pcm(), synth_sample + 2200);
  blit::set_audio_mix_source(&replacement_source);
  EXPECT_EQ(blit::audio_mix_source(), &replacement_source);
  EXPECT_EQ(pcm(), synth_sample - 321);
  EXPECT_EQ(sample_calls, 1u);
  EXPECT_EQ(replacement_calls, 1u);
  blit::set_audio_mix_source(nullptr);
  cue_data = nullptr;
  cue_size = cue_cursor = 0;
  EXPECT_EQ(pcm(), synth_sample);
  EXPECT_TRUE(blit::is_audio_playing());
  EXPECT_EQ(sample_calls, 1u);
  EXPECT_EQ(replacement_calls, 1u);
  // The same static descriptor is reusable after the old borrowed data is gone.
  static const int16_t second[] = {-1100};
  attach(second);
  EXPECT_EQ(blit::audio_mix_source(), &cue_source);
  EXPECT_EQ(pcm(), synth_sample - 1100);
  EXPECT_EQ(sample_calls, 2u);
}

TEST_F(AudioMix, SilentAuxiliaryPreservesRealSynthPCMAndChannelProgression) {
  synth(1234, CHANNEL_COUNT);
  engine_channels[1].waveforms = blit::Waveform::SQUARE | blit::Waveform::TRIANGLE;
  engine_channels[1].frequency = 330;
  engine_channels[2].waveforms = blit::Waveform::SINE;
  engine_channels[2].frequency = 440;
  engine_channels[0].wave_buffer_callback = refill_wave;
  blit::volume = 20000;
  std::array<blit::AudioChannel, CHANNEL_COUNT> initial;
  for(unsigned i = 0; i < CHANNEL_COUNT; ++i) initial[i] = engine_channels[i];
  std::array<int, 128> baseline;
  for(auto &sample : baseline) sample = pcm();
  std::array<blit::AudioChannel, CHANNEL_COUNT> final;
  for(unsigned i = 0; i < CHANNEL_COUNT; ++i) {
    final[i] = engine_channels[i];
    engine_channels[i] = initial[i];
  }
  ASSERT_EQ(wave_refills, 2u);
  wave_refills = 0;
  // Exhausted voice supplies zero PCM.
  blit::set_audio_mix_source(&cue_source);
  for(const auto expected : baseline) EXPECT_EQ(pcm(), expected);
  EXPECT_EQ(sample_calls, baseline.size());
  EXPECT_EQ(playing_calls, 0u);
  EXPECT_EQ(wave_refills, 2u);
  for(unsigned i = 0; i < CHANNEL_COUNT; ++i) {
    EXPECT_EQ(engine_channels[i].waveform_offset, final[i].waveform_offset);
    EXPECT_EQ(engine_channels[i].wave_buf_pos, final[i].wave_buf_pos);
    EXPECT_EQ(engine_channels[i].adsr_frame, final[i].adsr_frame);
    EXPECT_EQ(engine_channels[i].adsr, final[i].adsr);
    EXPECT_EQ(engine_channels[i].filter_last_sample, final[i].filter_last_sample);
  }
}

TEST_F(AudioMix, AttachmentMixingAndActivityProbingAllocateNothing) {
  static const int16_t data[] = {1500, -1500};
  synth(1234);
  engine_channels[0].wave_buffer_callback = refill_wave;
  cue_data = data;
  cue_size = 2;
  allocation_count = 0;
  int64_t sum = 0;
  unsigned active = 0;
  count_allocations = true;
  blit::set_audio_mix_source(&cue_source);
  for(unsigned i = 0; i < 128; ++i) {
    active += blit::is_audio_playing();
    sum += pcm();
  }
  const auto *attached = blit::audio_mix_source();
  blit::set_audio_mix_source(nullptr);
  count_allocations = false;
  EXPECT_EQ(allocation_count, 0u);
  EXPECT_EQ(attached, &cue_source);
  EXPECT_EQ(sum, 128 * scaled(scaled(scaled(1234, 65535), 65535), 65535));
  EXPECT_EQ(active, 128u);
  EXPECT_EQ(sample_calls, 128u);
  EXPECT_EQ(playing_calls, 128u);
  EXPECT_EQ(wave_refills, 2u);
}

TEST_F(AudioMix, ZeroLengthEnvelopePhasesJumpToTheirLevels) {
  auto &channel = engine_channels[0];
  channel.waveforms = blit::Waveform::SQUARE;
  channel.attack_ms = 0;
  channel.decay_ms = 0;
  channel.release_ms = 0;
  channel.sustain = 0x8000;

  channel.trigger_attack();
  EXPECT_EQ(channel.adsr_phase, blit::ADSRPhase::ATTACK);
  EXPECT_EQ(channel.adsr, 0xffffffu);
  EXPECT_EQ(channel.adsr_step, 0);

  pcm();
  EXPECT_EQ(channel.adsr_phase, blit::ADSRPhase::DECAY);
  EXPECT_EQ(channel.adsr, 0x800000u);
  pcm();
  EXPECT_EQ(channel.adsr_phase, blit::ADSRPhase::SUSTAIN);
  EXPECT_EQ(channel.adsr, 0x800000u);

  channel.trigger_release();
  EXPECT_EQ(channel.adsr, 0u);
  EXPECT_EQ(channel.adsr_step, 0);
  pcm();
  EXPECT_EQ(channel.adsr_phase, blit::ADSRPhase::OFF);
  EXPECT_FALSE(blit::is_audio_playing());
}

TEST_F(AudioMix, NonZeroEnvelopeStillRampsOverItsDuration) {
  auto &channel = engine_channels[0];
  channel.waveforms = blit::Waveform::SQUARE;
  channel.attack_ms = 10;
  channel.trigger_attack();
  const uint32_t frames = 10 * blit::sample_rate / 1000;
  EXPECT_EQ(channel.adsr_end_frame, frames);
  EXPECT_EQ(channel.adsr_step, int32_t(0xffffff / frames));
  pcm();
  EXPECT_EQ(channel.adsr, uint32_t(channel.adsr_step));
}
