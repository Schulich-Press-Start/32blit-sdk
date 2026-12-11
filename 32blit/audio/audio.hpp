#pragma once

#include <cstdint>

namespace blit {

  // The duration a note is played is determined by the amount of attack,
  // decay, and release, combined with the length of the note as defined by
  // the user.
  //
  // - Attack:  number of milliseconds it takes for a note to hit full volume
  // - Decay:   number of milliseconds it takes for a note to settle to sustain volume
  // - Sustain: percentage of full volume that the note sustains at (duration implied by other factors)
  // - Release: number of milliseconds it takes for a note to reduce to zero volume after it has ended
  //
  // Attack (750ms) - Decay (500ms) -------- Sustain ----- Release (250ms)
  //
  //                +         +                                  +    +
  //                |         |                                  |    |
  //                |         |                                  |    |
  //                |         |                                  |    |
  //                v         v                                  v    v
  // 0ms               1000ms              2000ms              3000ms              4000ms
  //
  // |              XXXX |                   |                   |                   |
  // |             X    X|XX                 |                   |                   |
  // |            X      |  XXX              |                   |                   |
  // |           X       |     XXXXXXXXXXXXXX|XXXXXXXXXXXXXXXXXXX|                   |
  // |          X        |                   |                   |X                  |
  // |         X         |                   |                   |X                  |
  // |        X          |                   |                   | X                 |
  // |       X           |                   |                   | X                 |
  // |      X            |                   |                   |  X                |
  // |     X             |                   |                   |  X                |
  // |    X              |                   |                   |   X               |
  // |   X               |                   |                   |   X               |
  // |  X +    +    +    |    +    +    +    |    +    +    +    |    +    +    +    |    +
  // | X  |    |    |    |    |    |    |    |    |    |    |    |    |    |    |    |    |
  // |X   |    |    |    |    |    |    |    |    |    |    |    |    |    |    |    |    |
  // +----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+----+--->

  #define CHANNEL_COUNT 8

  /// @brief Output sample rate of the synthesiser in samples per second.
  const uint32_t sample_rate = 22050;
  /// @brief Master volume for the synth channels, 0 to 0xffff.
  extern uint16_t volume;

  /// @brief Waveform bits for AudioChannel::waveforms. Several bits can be combined; their outputs are mixed.
  enum Waveform {
    /// White noise.
    NOISE     = 128,
    /// Square (pulse) wave; see AudioChannel::pulse_width.
    SQUARE    = 64,
    /// Sawtooth wave.
    SAW       = 32,
    /// Triangle wave.
    TRIANGLE  = 16,
    /// Sine wave.
    SINE      = 8,
    /// Samples supplied by AudioChannel::wave_buffer_callback (used by WavStream and MP3Stream).
    WAVE      = 1
  };

  /// @brief Stage of a channel's volume envelope.
  enum class ADSRPhase : uint8_t {
    ATTACK,
    DECAY,
    SUSTAIN,
    RELEASE,
    OFF
  };

  /// @brief One of the CHANNEL_COUNT (8) synthesiser voices, reached through blit::channels.
  ///
  /// Set the waveforms, frequency and envelope, then call trigger_attack() to start a note and
  /// trigger_release() to end it. The envelope moves from attack to decay to sustain by itself.
  struct AudioChannel {
      /// @brief Waveform bits that are enabled.
      uint8_t   waveforms     = 0;      // bitmask for enabled waveforms (see AudioWaveform enum for values)
      /// @brief Pitch in Hz.
      uint16_t  frequency     = 660;    // frequency of the voice (Hz)
      /// @brief Channel volume, 0 to 0xffff.
      uint16_t  volume        = 0xffff; // channel volume (default 50%)

      /// @brief Time to rise from silence to full volume, in milliseconds; 0 starts at full volume.
      uint16_t  attack_ms     = 2;      // attack period
      /// @brief Time to fall from full volume to the sustain level, in milliseconds; 0 jumps straight to sustain.
      uint16_t  decay_ms      = 6;      // decay period
      /// @brief Volume held after the decay until release, 0 to 0xffff.
      uint16_t  sustain       = 0xffff; // sustain volume
      /// @brief Time to fall to silence after trigger_release(), in milliseconds; 0 silences the note at once.
      uint16_t  release_ms    = 1;      // release period
      /// @brief Duty cycle of the square wave, 0 to 0xffff (0x7fff is 50%).
      uint16_t  pulse_width   = 0x7fff; // duty cycle of square wave (default 50%)
      /// @brief Synthesiser state: the current noise value.
      int16_t   noise         = 0;      // current noise value

      /// @brief Synthesiser state: position in the waveform cycle.
      uint32_t  waveform_offset  = 0;   // voice offset (Q8)

      /// @brief Synthesiser state for the low-pass filter.
      int32_t   filter_last_sample = 0;
      /// @brief Enable the low-pass filter.
      bool      filter_enable = false;
      /// @brief Low-pass filter cutoff in Hz.
      uint16_t  filter_cutoff_frequency = 0;

      /// @brief Envelope state: samples into the current phase.
      uint32_t  adsr_frame    = 0;      // number of frames into the current ADSR phase
      /// @brief Envelope state: sample at which the phase ends.
      uint32_t  adsr_end_frame = 0;     // frame target at which the ADSR changes to the next phase
      /// @brief Envelope state: current envelope level.
      uint32_t  adsr          = 0;
      /// @brief Envelope state: level change per sample.
	    int32_t   adsr_step	    = 0;
      /// @brief Current envelope phase; OFF when the channel is silent.
      ADSRPhase adsr_phase    = ADSRPhase::OFF;

      /// @brief Read position in wave_buffer.
      uint8_t   wave_buf_pos  = 0;      //
      /// @brief Samples for the WAVE waveform, refilled by wave_buffer_callback.
      int16_t   wave_buffer[64];        // buffer for arbitrary waveforms. small as it's filled by user callback

      /// @brief Free for the owner of wave_buffer_callback.
      void *user_data = nullptr;
      /// @brief Called on the audio thread when wave_buffer needs 64 new samples.
      void (*wave_buffer_callback)(AudioChannel &channel);

      /// @brief Start a note: the envelope rises over attack_ms.
      void trigger_attack()  {
        begin_adsr_phase(ADSRPhase::ATTACK, attack_ms, int32_t(0xffffff));
	    }
      /// @brief Jump to the decay phase.
	    void trigger_decay() {
        begin_adsr_phase(ADSRPhase::DECAY, decay_ms, int32_t(sustain << 8));
	    }
      /// @brief Jump to the sustain level; a sustain of 0 turns the channel off.
      void trigger_sustain() {
        if(sustain == 0) {
          off();
          return;
        }
        adsr_frame = 0;
		    adsr_phase = ADSRPhase::SUSTAIN;
        adsr_end_frame = 0;
		    adsr_step = 0;
        adsr = int32_t(sustain << 8);
	    }
      /// @brief End a note: the envelope falls to silence over release_ms.
      void trigger_release() {
        begin_adsr_phase(ADSRPhase::RELEASE, release_ms, 0);
	    }
      /// @brief Silence the channel at once.
      void off() {
        adsr_frame = 0;
		    adsr_phase = ADSRPhase::OFF;
		    adsr_step = 0;
	    }

  private:
      // Move the envelope towards target over duration_ms. A phase shorter than one sample
      // sets the level at once; the mixer then moves on to the next phase.
      void begin_adsr_phase(ADSRPhase phase, uint16_t duration_ms, int32_t target) {
        adsr_frame = 0;
        adsr_phase = phase;
        adsr_end_frame = (duration_ms * sample_rate) / 1000;
        if(adsr_end_frame == 0) {
          adsr = uint32_t(target);
          adsr_step = 0;
          return;
        }
        adsr_step = (target - int32_t(adsr)) / int32_t(adsr_end_frame);
      }
  };

  /// @brief The CHANNEL_COUNT synthesiser channels, `channels[0]` to `channels[7]`.
  extern AudioChannel * const &channels;

  /// Optional single auxiliary voice, producing signed PCM at sample_rate.
  /// Both callbacks must be valid, allocation-free, and non-blocking; sample()
  /// advances one frame (returning silence when inactive), playing() only probes.
  /// The descriptor is immutable and must have static lifetime, even after detach.
  /// Callers serialize registration, callback execution, and any borrowed sample
  /// data/state changes, just as they serialize access to the synth channels.
  /// Atomic publication does not synchronize mutable callback state or its lifetime.
  /// The voice bypasses synth master volume and is mixed after synth clipping.
  struct AudioMixSource {
    /// @brief Produce the next sample (silence when inactive).
    int16_t (*sample)();
    /// @brief Report whether the source is producing sound.
    bool (*playing)();
  };

  /// @brief Attach the auxiliary voice. nullptr detaches the auxiliary voice without changing synth output.
  /// @param source A descriptor with static lifetime, or nullptr.
  void set_audio_mix_source(const AudioMixSource *source) noexcept;
  /// @brief The attached auxiliary voice.
  /// @return The descriptor, or nullptr when none is attached.
  const AudioMixSource *audio_mix_source() noexcept;

  /// @brief Mix the next output sample from all channels. Called by the port's audio driver, not by games.
  /// @return One unsigned 16-bit sample.
  uint16_t get_audio_frame();
  /// @brief Test whether any channel or the auxiliary voice is making sound.
  /// @return true while any envelope is not OFF or the auxiliary voice is playing.
  bool is_audio_playing();

}
