#include "audio_cues.hpp"
#include "game_scene.hpp"

#ifdef BLIT_SCENE_SDL_AUDIO
#include "Audio.hpp"
#include "project_assets.hpp"
#include "../world/audio_descriptor.hpp"

#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>
#endif
#ifndef BLIT_SCENE_SDL_AUDIO
#include "native_wav.hpp"
#include "../world/audio_descriptor.hpp"
#include <map>
#endif

namespace sdk {
  bool AudioCues::load(std::string_view project_relative, const GameScene &game) {
    if(load(std::string(project_relative), game.project_assets())) return true;
    blit::log(blit::LogLevel::Error, "%s", last_error_.c_str());
    return false;
  }

#ifdef BLIT_SCENE_SDL_AUDIO
  namespace {
    namespace fs = std::filesystem;

    void free_wav(Uint8 *data) { SDL_FreeWAV(data); }
    void free_converted(Uint8 *data) { SDL_free(data); }
    using Buffer = std::unique_ptr<Uint8, void (*)(Uint8 *)>;

    struct Clip {
      Buffer data{nullptr, free_wav};
      Uint32 size = 0;
      size_t capacity = 0;
    };

    Clip load_wav(ProjectAssets &assets, std::string_view path) {
      if(path.size() < 4) throw std::runtime_error("Expected a .wav path.");
      const auto suffix = path.substr(path.size() - 4);
      if(suffix[0] != '.' || (suffix[1] != 'w' && suffix[1] != 'W') ||
         (suffix[2] != 'a' && suffix[2] != 'A') || (suffix[3] != 'v' && suffix[3] != 'V')) {
        throw std::runtime_error("Expected a .wav path.");
      }
      const auto &resolved = assets.path(path);
      if(!fs::is_regular_file(resolved)) throw std::runtime_error("File is missing or is not a regular file.");
      SDL_AudioSpec source{};
      Uint8 *samples = nullptr;
      Uint32 size = 0;
      const auto filename = resolved.u8string();
      if(!SDL_LoadWAV(filename.c_str(), &source, &samples, &size)) {
        throw std::runtime_error(std::string("Cannot decode WAV: ") + SDL_GetError());
      }
      Clip clip{Buffer{samples, free_wav}, size, size};
      if(!samples || !size) throw std::runtime_error("WAV contains no samples.");

      SDL_AudioCVT conversion{};
      const auto needed = SDL_BuildAudioCVT(&conversion, source.format, source.channels, source.freq,
                                            Audio::format, Audio::channels, Audio::sample_rate);
      if(needed < 0) throw std::runtime_error(std::string("Unsupported WAV format: ") + SDL_GetError());
      if(needed) {
        if(conversion.len_mult < 1 || size > static_cast<Uint32>(std::numeric_limits<int>::max() / conversion.len_mult)) {
          throw std::runtime_error("WAV is too large to convert with SDL.");
        }
        if(conversion.len_mult > 1) {
          const auto capacity = static_cast<std::size_t>(size) * conversion.len_mult;
          Buffer converted{static_cast<Uint8 *>(SDL_malloc(capacity)), free_converted};
          if(!converted) throw std::runtime_error("Cannot allocate audio conversion buffer.");
          std::memcpy(converted.get(), samples, size);
          clip.data = std::move(converted);
          clip.capacity = capacity;
        }
        conversion.buf = clip.data.get();
        conversion.len = static_cast<int>(size);
        if(SDL_ConvertAudio(&conversion) < 0) {
          throw std::runtime_error(std::string("Cannot convert WAV: ") + SDL_GetError());
        }
        if(conversion.len_cvt <= 0) throw std::runtime_error("WAV is too short to convert to simulator audio.");
        clip.size = static_cast<Uint32>(conversion.len_cvt);
      }
      if(clip.size % sizeof(Sint16)) throw std::runtime_error("WAV has an incomplete sample.");
      return clip;
    }
  }

  struct AudioCues::Player {
    std::map<std::string, Clip, std::less<>> clips;
  };

  AudioCues::AudioCues() = default;

  void AudioCues::set_native_output_available(bool) noexcept {}

  AudioCues::~AudioCues() {
    if(player_) Audio::stop_cue(this);
  }

  bool AudioCues::load(const std::string &path, const std::shared_ptr<ProjectAssets> &assets) {
    const auto fail = [&](std::string_view reason) {
      last_error_ = path.empty() ? "<empty audio descriptor path>" : path;
      last_error_ += ": ";
      last_error_.append(reason);
      return false;
    };

    auto next = std::make_unique<Player>();
    try {
      if(!assets) return fail("No project is open.");
      const auto text = assets->text(path);
      const auto json = parse_audio_descriptor(*text);
      for(auto item = json.begin(); item != json.end(); ++item) {
        const auto &id = item.key();
        const auto &wav = audio_cue_path(id, *item);
        try {
          auto clip = load_wav(*assets, wav);
          next->clips.emplace(id, std::move(clip));
        } catch(const std::runtime_error &error) {
          return fail("Cue '" + id + "', '" + wav + "': " + error.what());
        }
      }
    } catch(const nlohmann::json::parse_error &) {
      return fail("Invalid audio descriptor JSON.");
    } catch(const std::exception &error) {
      return fail(error.what());
    }
    if(!next->clips.empty() && !Audio::cues_available()) return fail("SDL simulator audio output is unavailable.");

    if(player_) Audio::stop_cue(this);
    player_ = std::move(next);
    last_error_.clear();
    return true;
  }

  size_t AudioCues::byte_cost() const {
    if(!player_) return 0;
    size_t bytes = sizeof(Player);
    for(const auto &[name, clip] : player_->clips)
      bytes += sizeof(decltype(player_->clips)::value_type) + 5 * sizeof(void *) + name.capacity() + 1 + clip.capacity;
    return bytes;
  }

  bool AudioCues::play(std::string_view cue) {
    if(!player_) {
      last_error_ = "No audio descriptor is loaded.";
      return false;
    }
    const auto clip = player_->clips.find(cue);
    if(clip == player_->clips.end()) {
      last_error_ = "Unknown audio cue ID: ";
      last_error_.append(cue);
      return false;
    }
    if(!Audio::play_cue(this, clip->second.data.get(), clip->second.size)) {
      last_error_ = "SDL simulator audio output is unavailable.";
      return false;
    }
    last_error_.clear();
    return true;
  }
#else
  namespace {
    // The native output prepares PCM on the game thread, not its writer thread.
    // Registration, owner changes and borrowed samples are caller-serialized.
    struct Voice {
      const AudioCues *owner = nullptr;
      const int16_t *data = nullptr;
      size_t remaining = 0;
    } voice;
    bool output_available = false;
    extern const blit::AudioMixSource cue_source;
    int16_t cue_sample() {
      if(!voice.remaining) return 0;
      const auto sample = *voice.data++;
      if(!--voice.remaining) {
        voice = {};
        if(blit::audio_mix_source() == &cue_source) blit::set_audio_mix_source(nullptr);
      }
      return sample;
    }
    bool cue_playing() { return voice.remaining != 0; }
    const blit::AudioMixSource cue_source{cue_sample, cue_playing};

    void stop_cue(const AudioCues *owner) noexcept {
      if(voice.owner != owner) return;
      voice = {};
      if(blit::audio_mix_source() == &cue_source) blit::set_audio_mix_source(nullptr);
    }
  }

  struct AudioCues::Player { std::map<std::string, detail::NativeCueClip, std::less<>> clips; };
  AudioCues::AudioCues() = default;
  AudioCues::~AudioCues() { stop_cue(this); }

  void AudioCues::set_native_output_available(bool available) noexcept {
    output_available = available;
    if(!available) {
      voice = {};
      if(blit::audio_mix_source() == &cue_source) blit::set_audio_mix_source(nullptr);
    }
  }

  size_t AudioCues::byte_cost() const {
    if(!player_) return 0;
    size_t bytes = sizeof(Player);
    for(const auto &[name, clip] : player_->clips)
      bytes += sizeof(decltype(player_->clips)::value_type) + 5 * sizeof(void *) + name.capacity() + 1 + clip.samples.capacity() * sizeof(int16_t);
    return bytes;
  }

  bool AudioCues::load(const std::string &path, const std::shared_ptr<ProjectAssets> &assets) {
    const auto fail = [&](std::string_view reason) {
      last_error_ = path.empty() ? "<empty audio descriptor path>" : path;
      last_error_ += ": ";
      last_error_.append(reason);
      return false;
    };
    auto next = std::make_unique<Player>();
    try {
      if(!assets) return fail("No project is open.");
      const auto text = assets->text(path);
      const auto json = parse_audio_descriptor(*text);
      size_t pcm_bytes = 0;
      for(auto item = json.begin(); item != json.end(); ++item) {
        const auto &id = item.key();
        const auto &wav = audio_cue_path(id, *item);
        try {
          auto clip = detail::load_native_wav(*assets, wav);
          const auto bytes = clip.samples.size() * sizeof(int16_t);
          if(bytes > detail::native_cue_pcm_limit - pcm_bytes)
            throw std::runtime_error("Audio descriptor exceeds the PCM size limit.");
          pcm_bytes += bytes;
          next->clips.emplace(id, std::move(clip));
        } catch(const std::runtime_error &error) {
          return fail("Cue '" + id + "', '" + wav + "': " + error.what());
        }
      }
    } catch(const nlohmann::json::parse_error &) {
      return fail("Invalid audio descriptor JSON.");
    } catch(const std::exception &error) {
      return fail(error.what());
    }
    stop_cue(this);
    player_ = std::move(next);
    last_error_.clear();
    return true;
  }

  bool AudioCues::play(std::string_view cue) {
    if(!player_) { last_error_ = "No audio descriptor is loaded."; return false; }
    const auto clip = player_->clips.find(cue);
    if(clip == player_->clips.end()) {
      last_error_ = "Unknown audio cue ID: "; last_error_.append(cue); return false;
    }
    if(!output_available) {
      last_error_ = "Native audio output is unavailable; initialize output and call AudioCues::set_native_output_available(true).";
      return false;
    }
    const auto source = blit::audio_mix_source();
    if(source && source != &cue_source) {
      last_error_ = "Native audio output already has another auxiliary mix source.";
      return false;
    }
    voice = {this, clip->second.samples.data(), clip->second.samples.size()};
    if(!source) blit::set_audio_mix_source(&cue_source);
    last_error_.clear();
    return true;
  }
#endif
}
