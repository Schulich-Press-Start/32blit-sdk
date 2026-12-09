#pragma once

#include "project_assets.hpp"
#include "audio/audio.hpp"
#include <cstring>
#include <stdexcept>
#include <vector>

namespace sdk::detail {
  struct NativeCueClip { std::vector<int16_t> samples; };
  constexpr size_t native_cue_pcm_limit = ProjectAssets::asset_limit;

  inline uint16_t wav_le16(const char *p) {
    return uint16_t(uint8_t(p[0])) | uint16_t(uint8_t(p[1])) << 8;
  }
  inline uint32_t wav_le32(const char *p) {
    return uint32_t(wav_le16(p)) | uint32_t(wav_le16(p + 2)) << 16;
  }

  inline NativeCueClip load_native_wav(ProjectAssets &assets, std::string_view path) {
    if(path.size() < 4) throw std::runtime_error("Expected a .wav path.");
    const auto suffix = path.substr(path.size() - 4);
    if(suffix[0] != '.' || (suffix[1] != 'w' && suffix[1] != 'W') ||
       (suffix[2] != 'a' && suffix[2] != 'A') || (suffix[3] != 'v' && suffix[3] != 'V'))
      throw std::runtime_error("Expected a .wav path.");
    const auto bytes = assets.text(path, native_cue_pcm_limit);
    if(bytes->size() < 12 || std::memcmp(bytes->data(), "RIFF", 4) ||
       std::memcmp(bytes->data() + 8, "WAVE", 4))
      throw std::runtime_error("Expected a RIFF/WAVE file.");
    const uint64_t end64 = uint64_t(wav_le32(bytes->data() + 4)) + 8;
    if(end64 < 12 || end64 > bytes->size()) throw std::runtime_error("Truncated RIFF/WAVE file.");
    const auto end = size_t(end64);
    const char *format = nullptr, *data = nullptr;
    size_t data_size = 0;
    for(size_t offset = 12; offset < end;) {
      if(end - offset < 8) throw std::runtime_error("Truncated WAV chunk header.");
      const char *chunk = bytes->data() + offset;
      const size_t size = wav_le32(chunk + 4);
      offset += 8;
      if(size > end - offset || (size & 1) > end - offset - size)
        throw std::runtime_error("Truncated WAV chunk or padding.");
      if(!std::memcmp(chunk, "fmt ", 4)) {
        if(format || size < 16) throw std::runtime_error("Invalid or duplicate WAV format chunk.");
        format = bytes->data() + offset;
      } else if(!std::memcmp(chunk, "data", 4)) {
        if(data) throw std::runtime_error("Duplicate WAV data chunk.");
        data = bytes->data() + offset;
        data_size = size;
      }
      offset += size + (size & 1);
    }
    if(!format || !data) throw std::runtime_error("WAV requires format and data chunks.");
    const auto channels = wav_le16(format + 2), bits = wav_le16(format + 14);
    const auto rate = wav_le32(format + 4);
    if(wav_le16(format) != 1 || (bits != 8 && bits != 16))
      throw std::runtime_error("Native WAV supports only unsigned PCM8 or signed PCM16LE.");
    if(channels != 1 && channels != 2) throw std::runtime_error("Native WAV supports only mono or stereo.");
    if(rate < 8000 || rate > 192000) throw std::runtime_error("Native WAV sample rate must be 8000–192000 Hz.");
    const size_t frame_size = channels * (bits / 8);
    if(wav_le16(format + 12) != frame_size || wav_le32(format + 8) != rate * frame_size)
      throw std::runtime_error("Invalid WAV block alignment or byte rate.");
    if(!data_size) throw std::runtime_error("WAV contains no samples.");
    if(data_size % frame_size) throw std::runtime_error("WAV has an incomplete sample frame.");
    const size_t frames = data_size / frame_size;
    const uint64_t count = (uint64_t(frames) * blit::sample_rate + rate - 1) / rate;
    if(count > native_cue_pcm_limit / sizeof(int16_t)) throw std::runtime_error("Converted WAV exceeds the PCM size limit.");
    NativeCueClip clip;
    clip.samples.resize(size_t(count));
    const auto sample = [&](const char *p) -> int32_t {
      if(bits == 8) return (int32_t(uint8_t(*p)) - 128) * 256;
      const auto value = wav_le16(p);
      return value < 32768 ? value : int32_t(value) - 65536;
    };
    for(size_t i = 0; i < clip.samples.size(); ++i) {
      const char *p = data + size_t(uint64_t(i) * rate / blit::sample_rate) * frame_size;
      int32_t value = sample(p);
      if(channels == 2) value = (value + sample(p + bits / 8)) / 2;
      clip.samples[i] = int16_t(value);
    }
    return clip;
  }
}
