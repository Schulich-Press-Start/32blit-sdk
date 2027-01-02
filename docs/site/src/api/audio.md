---
title: Audio
order: 40
summary: Audio channels, waveforms, envelopes and streamed WAV and MP3 playback.
---

The audio module is a small synthesiser with eight voices plus streaming of WAV and MP3 files. Include `32blit.hpp`. Everything runs at 22050 samples per second ([[sample_rate]]). The eight channels and the cues are mixed to mono. Sounds placed in a 3D scene are added on top, in stereo where the device supports it, as the desktop build does. See [Spatial sound](../start/3d-scenes.md#spatial-sound).

Editor projects usually play sound effects through `.audio.json` cue files with [[sdk::AudioCues]] (see the [Game scene](game_scene.md) module), which uses one extra voice and leaves the eight channels free for music.

## Channels

[[channels]] is an array of eight [[AudioChannel]] voices. Each channel has:

- `waveforms`: one or more [[Waveform]] bits (square, saw, triangle, sine, noise). Several bits are mixed.
- `frequency`: pitch in Hz.
- `volume`: 0 to 0xffff.
- An envelope: `attack_ms`, `decay_ms`, `sustain` (a level from 0 to 0xffff) and `release_ms`.

Start a note with [[AudioChannel::trigger_attack]]. The envelope then rises, decays to the sustain level and holds it until [[AudioChannel::trigger_release]] lets it fade out.

```cpp
void setup_beep_channel() {
  blit::channels[0].waveforms = blit::Waveform::SQUARE;
  blit::channels[0].attack_ms = 5;
  blit::channels[0].decay_ms = 80;
  blit::channels[0].sustain = 0;
  blit::channels[0].release_ms = 20;
}

void play_beep(uint16_t frequency) {
  blit::channels[0].frequency = frequency;
  blit::channels[0].trigger_attack();
}
```

With `sustain` set to 0 the note ends by itself after the decay, which suits short effects. For a held note, keep a sustain level and call `trigger_release()` when the note should end.

> Note: An `attack_ms`, `decay_ms` or `release_ms` of 0 skips that phase: the level jumps straight to full volume, to the sustain level or to silence.

[[volume]] is the master volume for all eight channels. [[is_audio_playing]] reports whether anything is still sounding.

## Streaming music

[[WavStream]] and [[MP3Stream]] play a file through one channel, reading or decoding a little at a time. Load the file, call `play` with a channel number, and call `update` every game update so the stream can refill its buffers.

```cpp
blit::MP3Stream music;

void start_music() {
  if (music.load("music/theme.mp3")) {
    music.play(1, blit::MP3Stream::loop);
  } else {
    blit::log(blit::LogLevel::Warning, "music file missing");
  }
}

void update_music() {
  music.update();
}
```

| | WavStream | MP3Stream |
| --- | --- | --- |
| Accepted input | Uncompressed mono PCM at 22050 or 11025 Hz | MP3; other rates and stereo are converted while decoding |
| Duration | Always known after `load` | Only when `load(path, true)` measured it |

Both streams take over the channel's waveform while playing. Keep the stream object alive (a global or a long-lived member) for as long as it plays.

## Custom sample sources

Set a channel's waveform to `Waveform::WAVE` and provide `wave_buffer_callback` to feed it your own samples, 64 at a time. [[set_audio_mix_source]] attaches one auxiliary voice that is mixed after the eight channels; the SDK's audio cues use it. Both callbacks run on the audio thread and must not allocate or block.

[[set_spatial_pcm_source]] attaches a second source that fills the left and right output separately. `GameScene3D` uses it for `AudioEmitter3D`, so leave it alone in a game with 3D scenes. A port reads the finished mix with [[get_stereo_audio_frame]], or with [[get_audio_frame]] when its output is mono.
