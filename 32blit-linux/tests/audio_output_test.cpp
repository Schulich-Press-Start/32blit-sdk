#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "audio_output.hpp"

namespace {
  using blit_linux::AudioOutput;

  uint64_t source_position = 0;

  int16_t sample_at(uint64_t position) {
    const uint32_t value = uint32_t(position) * 1103515245u + 12345u;
    return static_cast<int16_t>(int(value >> 16) - 32768);
  }

  int16_t full_scale_at(uint64_t position) {
    return position % 2 == 0 ? -32768 : 32767;
  }

  int16_t next_sample() {
    return sample_at(source_position++);
  }

  int16_t next_full_scale_sample() {
    return full_scale_at(source_position++);
  }

  // Calculate each absolute source position independently of converter state.
  int16_t reference_sample(uint64_t frame, unsigned rate,
                           int16_t (*source)(uint64_t) = sample_at) {
    const uint64_t position = frame * blit::sample_rate;
    const uint64_t left = position / rate;
    const int64_t fraction = position % rate;
    const int64_t weighted = int64_t(source(left)) * (rate - fraction)
        + int64_t(source(left + 1)) * fraction;
    return static_cast<int16_t>(weighted / rate);
  }

  uint64_t expected_source_count(uint64_t frames, unsigned rate) {
    if(frames == 0 || rate == blit::sample_rate)
      return frames;
    return (frames - 1) * blit::sample_rate / rate + 2;
  }

  TEST(AudioOutput, DirectMonoIsBitExactWithoutLookahead) {
    AudioOutput converter;
    converter.reset(blit::sample_rate);
    source_position = 0;
    std::array<int16_t, 19> output;
    output.fill(1234);

    converter.fill(output.data() + 1, 1, 1, next_sample);
    ASSERT_EQ(source_position, 1u);
    converter.fill(output.data() + 2, 16, 1, next_sample);

    EXPECT_EQ(source_position, 17u);
    EXPECT_EQ(output.front(), 1234);
    EXPECT_EQ(output.back(), 1234);
    for(unsigned frame = 0; frame < 17; ++frame)
      EXPECT_EQ(output[frame + 1], sample_at(frame)) << "frame " << frame;
  }

  TEST(AudioOutput, DirectStereoDuplicatesEachInputExactlyOnce) {
    AudioOutput converter;
    converter.reset(blit::sample_rate);
    source_position = 0;
    std::array<int16_t, 68> output;
    output.fill(1234);

    converter.fill(output.data() + 1, 1, 2, next_sample);
    ASSERT_EQ(source_position, 1u);
    converter.fill(output.data() + 3, 32, 2, next_sample);

    EXPECT_EQ(source_position, 33u);
    EXPECT_EQ(output.front(), 1234);
    EXPECT_EQ(output.back(), 1234);
    for(unsigned frame = 0; frame < 33; ++frame) {
      EXPECT_EQ(output[frame * 2 + 1], sample_at(frame)) << "frame " << frame;
      EXPECT_EQ(output[frame * 2 + 2], sample_at(frame)) << "frame " << frame;
    }
  }

  TEST(AudioOutput, FullScaleMidpointsRoundTheInterpolatedValueTowardZero) {
    AudioOutput converter;
    converter.reset(44100);
    source_position = 0;
    std::array<int16_t, 9> output;
    const std::array<int16_t, 9> expected = {
      -32768, 0, 32767, 0, -32768, 0, 32767, 0, -32768
    };

    converter.fill(output.data(), output.size(), 1, next_full_scale_sample);

    EXPECT_EQ(output, expected);
  }

  TEST(AudioOutput, ResetDiscardsFractionalPhaseAndBufferedHistory) {
    AudioOutput converter;
    const unsigned rates[] = {48000, 48000, 8000, 44100, blit::sample_rate, 48000};
    for(unsigned rate : rates) {
      SCOPED_TRACE(rate);
      converter.reset(rate);
      source_position = 0;
      std::array<int16_t, 17> output;

      converter.fill(output.data(), output.size(), 1, next_sample);

      for(unsigned frame = 0; frame < output.size(); ++frame)
        ASSERT_EQ(output[frame], reference_sample(frame, rate)) << "frame " << frame;
      EXPECT_EQ(source_position, expected_source_count(output.size(), rate));
    }
  }

  class AudioOutputRateTest : public testing::TestWithParam<unsigned> {};

  TEST_P(AudioOutputRateTest, ProducesExactlyTheRequestedFramesAtExactSourcePositions) {
    const unsigned rate = GetParam();
    constexpr unsigned frames = 4097;
    for(unsigned channels : {1u, 2u}) {
      SCOPED_TRACE(channels);
      AudioOutput converter;
      converter.reset(rate);
      source_position = 0;
      std::vector<int16_t> output(frames * channels + 2, 1234);

      converter.fill(output.data() + 1, frames, channels, next_sample);

      EXPECT_EQ(output.front(), 1234);
      EXPECT_EQ(output.back(), 1234);
      EXPECT_EQ(source_position, expected_source_count(frames, rate));
      for(unsigned frame = 0; frame < frames; ++frame) {
        const int16_t expected = reference_sample(frame, rate);
        for(unsigned channel = 0; channel < channels; ++channel)
          ASSERT_EQ(output[1 + frame * channels + channel], expected)
              << "frame " << frame << ", channel " << channel;
      }
    }
  }

  TEST_P(AudioOutputRateTest, FullScaleTransitionsUseWideSignedArithmetic) {
    const unsigned rate = GetParam();
    AudioOutput converter;
    converter.reset(rate);
    source_position = 0;
    std::array<int16_t, 194> output;

    converter.fill(output.data(), output.size() / 2, 2, next_full_scale_sample);

    for(unsigned frame = 0; frame < output.size() / 2; ++frame) {
      const int16_t expected = reference_sample(frame, rate, full_scale_at);
      ASSERT_EQ(output[frame * 2], expected) << "frame " << frame;
      ASSERT_EQ(output[frame * 2 + 1], expected) << "frame " << frame;
    }
  }

  TEST_P(AudioOutputRateTest, ZeroFramesNeitherFetchInputNorAdvancePhase) {
    const unsigned rate = GetParam();
    AudioOutput converter;
    converter.reset(rate);
    source_position = 0;

    converter.fill(nullptr, 0, 2, next_sample);
    EXPECT_EQ(source_position, 0u);
    int16_t output[2];
    converter.fill(output, 1, 2, next_sample);
    const uint64_t fetched = source_position;
    converter.fill(nullptr, 0, 1, next_sample);
    EXPECT_EQ(source_position, fetched);
    converter.fill(output, 1, 2, next_sample);

    EXPECT_EQ(output[0], reference_sample(1, rate));
    EXPECT_EQ(output[1], reference_sample(1, rate));
    EXPECT_EQ(source_position, expected_source_count(2, rate));
  }

  TEST_P(AudioOutputRateTest, IrregularPartitionsMatchContiguousOutputAndInputConsumption) {
    const unsigned rate = GetParam();
    constexpr unsigned frames = 8197;
    const unsigned chunks[] = {1, 7, 0, 113, 2, 511, 3, 1024, 5, 64};
    for(unsigned channels : {1u, 2u}) {
      SCOPED_TRACE(channels);
      AudioOutput converter;
      converter.reset(rate);
      source_position = 0;
      std::vector<int16_t> contiguous(frames * channels);
      converter.fill(contiguous.data(), frames, channels, next_sample);
      const uint64_t contiguous_source_count = source_position;

      converter.reset(rate);
      source_position = 0;
      std::vector<int16_t> partitioned(frames * channels);
      unsigned frame = 0;
      unsigned chunk = 0;
      while(frame < frames) {
        const unsigned count = std::min(chunks[chunk % 10], frames - frame);
        converter.fill(partitioned.data() + frame * channels, count, channels, next_sample);
        frame += count;
        ++chunk;
      }

      EXPECT_EQ(partitioned, contiguous);
      EXPECT_EQ(source_position, contiguous_source_count);
    }
  }

  TEST_P(AudioOutputRateTest, LongRunPreservesExactRateAndFractionalPhase) {
    const unsigned rate = GetParam();
    const unsigned frames = rate * 7 + 137;
    AudioOutput converter;
    converter.reset(rate);
    source_position = 0;
    std::array<int16_t, 257> output;
    unsigned frame = 0;
    while(frame < frames) {
      const unsigned count = std::min(unsigned(output.size()), frames - frame);
      converter.fill(output.data(), count, 1, next_sample);
      for(unsigned offset = 0; offset < count; ++offset)
        ASSERT_EQ(output[offset], reference_sample(uint64_t(frame) + offset, rate))
            << "frame " << frame + offset;
      frame += count;
      ASSERT_EQ(source_position, expected_source_count(frame, rate)) << "frame " << frame;
    }
  }

  std::string rate_name(const testing::TestParamInfo<unsigned> &info) {
    return "Hz" + std::to_string(info.param);
  }

  INSTANTIATE_TEST_SUITE_P(OutputRates, AudioOutputRateTest,
      testing::Values(blit::sample_rate, 48000u, 44100u, 8000u), rate_name);
}
