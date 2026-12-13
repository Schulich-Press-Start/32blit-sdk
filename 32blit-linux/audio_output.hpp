#pragma once

#include <cstdint>

#include "audio/audio.hpp"

namespace blit_linux {

  class AudioOutput {
  public:
    void reset(unsigned output_rate) {
      output_rate_ = output_rate;
      phase_ = 0;
      have_samples_ = false;
    }

    // Produce hardware frames from the engine's mono stream. The caller supplies
    // a positive output rate and either one or two output channels.
    void fill(int16_t *output, unsigned frames, unsigned channels, int16_t (*next_sample)()) {
      if(output_rate_ == blit::sample_rate) {
        for(unsigned frame = 0; frame < frames; ++frame) {
          const int16_t sample = next_sample();
          *output++ = sample;
          if(channels == 2)
            *output++ = sample;
        }
        return;
      }

      if(frames == 0)
        return;

      if(!have_samples_) {
        left_ = next_sample();
        right_ = next_sample();
        have_samples_ = true;
      }

      for(unsigned frame = 0; frame < frames; ++frame) {
        // Advance only when another output frame needs the source samples.
        // Keeping this phase and pair across calls preserves period boundaries.
        while(phase_ >= output_rate_) {
          phase_ -= output_rate_;
          left_ = right_;
          right_ = next_sample();
        }

        const int64_t numerator = int64_t(left_) * output_rate_
            + (int64_t(right_) - left_) * int64_t(phase_);
        const int16_t sample = static_cast<int16_t>(numerator / output_rate_);
        *output++ = sample;
        if(channels == 2)
          *output++ = sample;

        phase_ += blit::sample_rate;
      }
    }

  private:
    unsigned output_rate_ = blit::sample_rate;
    uint64_t phase_ = 0;
    int16_t left_ = 0;
    int16_t right_ = 0;
    bool have_samples_ = false;
  };
}
