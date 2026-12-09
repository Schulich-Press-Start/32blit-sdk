#include "audio_cues.hpp"
#include "project_assets.hpp"
#include "vfx.hpp"
#include "audio/audio.hpp"
#include "engine/api_private.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <vector>

namespace {
  size_t allocations = 0;
  void *allocate(size_t size) { ++allocations; if(auto p = std::malloc(size ? size : 1)) return p; throw std::bad_alloc(); }
  [[noreturn]] void fail(const char *text, int line) { std::fprintf(stderr, "native_audio_cues_test.cpp:%d: %s\n", line, text); std::exit(1); }
#define CHECK(x) do { if(!(x)) fail(#x, __LINE__); } while(false)
  blit::AudioChannel engine_channels[CHANNEL_COUNT];
  const blit::APIConst graphics_api = [] { blit::APIConst value{}; value.channels = engine_channels; return value; }();
  blit::APIData input_data;
}
namespace blit { const APIConst &api = graphics_api; APIData &api_data = input_data; }
void *operator new(size_t size) { return allocate(size); }
void *operator new[](size_t size) { return allocate(size); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, size_t) noexcept { std::free(p); }
void operator delete[](void *p, size_t) noexcept { std::free(p); }

namespace {
  using sdk::AudioCues;
  struct Project {
    std::filesystem::path root;
    Project() {
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      for(unsigned i = 0;; ++i) {
        root = std::filesystem::temp_directory_path() / ("blit-native-cue-" + std::to_string(stamp) + "-" + std::to_string(i));
        if(std::filesystem::create_directory(root)) break;
      }
    }
    ~Project() { std::error_code e; std::filesystem::remove_all(root, e); }
    void put(const char *path, const std::string &bytes) {
      std::ofstream out(root / path, std::ios::binary);
      CHECK(bool(out.write(bytes.data(), std::streamsize(bytes.size()))));
    }
  };
  void le(std::string &out, uint32_t n, int bytes) { for(int i = 0; i < bytes; ++i) out += char(n >> (8 * i)); }
  std::string wav(const std::vector<int16_t> &samples, unsigned channels = 1, unsigned bits = 16, unsigned rate = 22050, bool chunks = false) {
    std::string body = "WAVE";
    if(chunks) { body += "JUNK"; le(body, 3, 4); body += "abc"; body += '\0'; }
    body += "fmt "; le(body, chunks ? 18 : 16, 4);
    le(body, 1, 2); le(body, channels, 2); le(body, rate, 4);
    le(body, rate * channels * bits / 8, 4); le(body, channels * bits / 8, 2); le(body, bits, 2);
    if(chunks) le(body, 0, 2);
    body += "data"; le(body, unsigned(samples.size()) * bits / 8, 4);
    for(auto sample : samples) le(body, bits == 8 ? unsigned(sample / 256 + 128) : uint16_t(sample), bits / 8);
    if((samples.size() * bits / 8) & 1) body += '\0';
    std::string out = "RIFF"; le(out, unsigned(body.size()), 4); return out + body;
  }
  int pcm() { return int(blit::get_audio_frame()) - 32768; }
  void silence() {
    for(unsigned i = 0; i < CHANNEL_COUNT; ++i) blit::channels[i] = {};
    blit::volume = 0;
    AudioCues::set_native_output_available(false);
    blit::set_audio_mix_source(nullptr);
  }
  void expect(AudioCues &audio, const std::vector<int16_t> &samples) {
    CHECK(audio.play("hit")); CHECK(blit::is_audio_playing());
    for(auto sample : samples) CHECK(pcm() == sample);
    CHECK(!blit::is_audio_playing()); CHECK(pcm() == 0);
    CHECK(blit::audio_mix_source() == nullptr);
  }
  void native_availability_preload_and_allocation_free() {
    silence(); Project project;
    const std::vector<int16_t> expected{0, 15000, -12000, 32767, -32768, 42};
    project.put("hit.wav", wav(expected, 1, 16, 22050, true));
    project.put("hit.audio.json", R"({"hit":"hit.wav"})");
    auto assets = std::make_shared<sdk::ProjectAssets>(project.root);
    AudioCues audio; CHECK(audio.byte_cost() == 0);
    CHECK(audio.load("hit.audio.json", assets)); CHECK(audio.byte_cost() >= expected.size() * 2);
    CHECK(!blit::is_audio_playing()); CHECK(!audio.play("hit"));
    CHECK(audio.last_error().find("set_native_output_available(true)") != std::string::npos);
    AudioCues::set_native_output_available(true);
    const auto reads = assets->stats().read_count;
    std::filesystem::remove(project.root / "hit.wav");
    std::filesystem::remove(project.root / "hit.audio.json");
    const auto before = allocations;
    for(unsigned repeat = 0; repeat < 32; ++repeat) expect(audio, expected);
    CHECK(allocations == before); CHECK(assets->stats().read_count == reads);
    CHECK(audio.play("hit")); AudioCues::set_native_output_available(false);
    CHECK(pcm() == 0 && !blit::is_audio_playing());
  }
  void formats_rates_and_failures() {
    silence(); AudioCues::set_native_output_available(true); Project project;
    project.put("hit.audio.json", R"({"hit":"hit.wav"})");
    auto assets = std::make_shared<sdk::ProjectAssets>(project.root); AudioCues audio;
    const auto valid = [&](const std::string &bytes, const std::vector<int16_t> &expected) {
      project.put("hit.wav", bytes); CHECK(audio.load("hit.audio.json", assets)); expect(audio, expected);
    };
    valid(wav({-32768, 0, 32512}, 1, 8), {-32768, 0, 32512});
    valid(wav({-32768, 32767, 12000, 4000}, 2), {0, 8000});
    valid(wav({-32768, 32512, 0, 0}, 2, 8), {-128, 0});
    valid(wav({100, 200}, 1, 16, 11025), {100, 100, 200, 200});
    valid(wav({100, 200, 300, 400}, 1, 16, 44100), {100, 300});
    auto reordered = wav({99});
    reordered = reordered.substr(0, 12) + reordered.substr(36) + reordered.substr(12, 24);
    valid(reordered, {99}); // data can precede fmt
    valid(wav({100}, 1, 16, 48000), {100});
    const auto bad = [&](std::string bytes) {
      project.put("hit.wav", bytes); CHECK(audio.play("hit"));
      CHECK(!audio.load("hit.audio.json", assets)); CHECK(!audio.last_error().empty());
      CHECK(pcm() == 100); CHECK(!blit::is_audio_playing());
      expect(audio, {100});
    };
    bad(""); bad("RIFF"); bad(wav({})); bad(wav({1}, 3));
    bad(wav({1}, 1, 16, 0)); bad(wav({1}, 1, 16, 7999)); bad(wav({1}, 1, 16, 192001));
    auto malformed = wav({1}); malformed.pop_back(); bad(malformed);
    malformed = wav({1}); malformed[20] = 3; bad(malformed); // IEEE float tag
    malformed = wav({1}); malformed[34] = 24; bad(malformed);
    malformed = wav({1}); malformed[32] = 1; bad(malformed);
    malformed = wav({1}); malformed[28] = 0; bad(malformed);
    malformed = wav({1}); malformed[40] = 1; bad(malformed); // incomplete PCM16 frame
    malformed = wav({1}, 1, 16, 22050, true); malformed.erase(23, 1); bad(malformed); // missing odd chunk pad
    malformed = wav({1}); malformed[40] = char(255); bad(malformed); // oversize chunk
    malformed = wav({1}); malformed.replace(12, 4, "JUNK"); bad(malformed); // missing format
    malformed = wav({1}); malformed.replace(36, 4, "JUNK"); bad(malformed); // missing data
    malformed = wav({1}); malformed[16] = 15; bad(malformed); // short format
    malformed = wav({1}); malformed[4] = 4; malformed[5] = 0; bad(malformed); // invalid RIFF size
    malformed = wav({1}); malformed += malformed.substr(12, 24);
    malformed.replace(4, 4, std::string{}); std::string size; le(size, unsigned(malformed.size() - 4), 4);
    malformed.insert(4, size); bad(malformed); // duplicate format
    bad(wav(std::vector<int16_t>(3100000), 1, 16, 8000)); // bounded converted PCM
    {
      std::ofstream out(project.root / "hit.wav", std::ios::binary);
      out.seekp(sdk::ProjectAssets::asset_limit); out.put('\0'); CHECK(bool(out));
    }
    CHECK(!audio.load("hit.audio.json", assets)); expect(audio, {100});
    project.put("hit.wav", wav(std::vector<int16_t>(1700000), 1, 16, 8000));
    project.put("bad.audio.json", R"({"a":"hit.wav","b":"hit.wav"})");
    CHECK(!audio.load("bad.audio.json", assets)); expect(audio, {100}); // aggregate PCM bound
    project.put("bad.audio.json", R"({"hit":"hit.wav","hit":"hit.wav"})");
    CHECK(!audio.load("bad.audio.json", assets)); expect(audio, {100});
    project.put("bad.audio.json", R"({"hit":"../hit.wav"})");
    CHECK(!audio.load("bad.audio.json", assets)); expect(audio, {100});
    project.put("bad.audio.json", "["); CHECK(!audio.load("bad.audio.json", assets)); expect(audio, {100});
    CHECK(!audio.load("hit.audio.json", std::shared_ptr<sdk::ProjectAssets>{})); expect(audio, {100});
  }
  int16_t foreign_sample() { return 77; }
  bool foreign_playing() { return true; }
  const blit::AudioMixSource foreign{foreign_sample, foreign_playing};
  void replacement_reload_owner_and_foreign_lifetimes() {
    silence(); AudioCues::set_native_output_available(true); Project project;
    project.put("hit.wav", wav({11, 22, 33})); project.put("other.wav", wav({44, 55}));
    project.put("hit.audio.json", R"({"hit":"hit.wav"})"); project.put("other.audio.json", R"({"hit":"other.wav"})");
    auto assets = std::make_shared<sdk::ProjectAssets>(project.root);
    auto a = std::make_unique<AudioCues>(); AudioCues b;
    CHECK(a->load("hit.audio.json", assets)); CHECK(b.load("other.audio.json", assets));
    CHECK(a->play("hit")); CHECK(pcm() == 11); CHECK(b.play("hit"));
    CHECK(a->load("hit.audio.json", assets)); // Reloading a former owner cannot stop b.
    a.reset(); CHECK(pcm() == 44); CHECK(pcm() == 55); CHECK(pcm() == 0);
    CHECK(b.play("hit")); CHECK(b.load("hit.audio.json", assets)); CHECK(pcm() == 0);
    CHECK(b.play("hit")); CHECK(!b.play("missing")); CHECK(pcm() == 11);
    CHECK(!b.load("absent.audio.json", assets)); CHECK(pcm() == 22); CHECK(pcm() == 33);
    { AudioCues owner; CHECK(owner.load("hit.audio.json", assets)); CHECK(owner.play("hit")); }
    CHECK(pcm() == 0); CHECK(blit::audio_mix_source() == nullptr);
    CHECK(b.play("hit")); blit::set_audio_mix_source(&foreign);
    CHECK(!b.play("hit")); CHECK(blit::audio_mix_source() == &foreign);
    CHECK(b.load("other.audio.json", assets)); CHECK(blit::audio_mix_source() == &foreign);
    AudioCues::set_native_output_available(false); CHECK(blit::audio_mix_source() == &foreign);
    CHECK(pcm() == 77); blit::set_audio_mix_source(nullptr);
    AudioCues::set_native_output_available(true); expect(b, {44,55});
    project.put("empty.audio.json", "{}"); CHECK(b.play("hit"));
    CHECK(b.load("empty.audio.json", assets)); CHECK(pcm() == 0); CHECK(!b.play("hit"));
  }
  void synth_coexistence() {
    silence(); AudioCues::set_native_output_available(true); Project project;
    project.put("hit.wav", wav({500, -500})); project.put("hit.audio.json", R"({"hit":"hit.wav"})");
    auto assets = std::make_shared<sdk::ProjectAssets>(project.root); AudioCues audio;
    CHECK(audio.load("hit.audio.json", assets));
    auto &channel = blit::channels[0]; channel.waveforms = blit::Waveform::SQUARE; channel.frequency = 0;
    channel.trigger_sustain(); blit::volume = 65535;
    const auto saved = channel; const auto baseline = pcm(); channel = saved;
    CHECK(audio.play("hit")); CHECK(pcm() == std::clamp(baseline + 500, -32768, 32767));
    channel = saved; CHECK(pcm() == std::clamp(baseline - 500, -32768, 32767));
    channel = saved; CHECK(pcm() == baseline); silence();
  }
  void prepared_vfx_timed_pcm() {
    silence(); Project project;
    project.put("hit.wav", wav({1234, -2345, 0}));
    project.put("hit.audio.json", R"({"impact":"hit.wav"})");
    project.put("hit.vfx.json", R"({"name":"Impact","duration_ms":100,"audio":"hit.audio.json","cues":[{"cue":"impact","at_ms":10}]})");
    auto assets = std::make_shared<sdk::ProjectAssets>(project.root); std::string error;
    auto prepared = sdk::Vfx::prepare("hit.vfx.json", assets, error);
    CHECK(prepared && error.empty()); CHECK(!blit::is_audio_playing());
    sdk::Vfx effect; CHECK(effect.reserve({prepared})); CHECK(effect.load(prepared));
    AudioCues::set_native_output_available(true);
    const auto before = allocations, reads = assets->stats().read_count;
    CHECK(effect.start(1000)); effect.update(1009); CHECK(pcm() == 0);
    effect.update(1010); CHECK(pcm() == 1234); effect.stop();
    CHECK(pcm() == -2345); CHECK(pcm() == 0); CHECK(!blit::is_audio_playing());
    CHECK(allocations == before && assets->stats().read_count == reads);
  }

  void authored_impact(const std::filesystem::path &root) {
    silence(); auto assets = std::make_shared<sdk::ProjectAssets>(root);
    const auto bytes = assets->text("assets/audio/hit.wav");
    CHECK(bytes->size() >= 44 && bytes->compare(0, 4, "RIFF") == 0);
    // The authored fixture is standard PCM16LE mono at 22050 Hz.
    CHECK(uint8_t((*bytes)[22]) == 1 && uint8_t((*bytes)[34]) == 16);
    CHECK(uint8_t((*bytes)[24]) == 0x22 && uint8_t((*bytes)[25]) == 0x56);
    CHECK(bytes->size() == 44 + 2426 * 2);
    std::vector<int16_t> expected;
    for(size_t i = 44; i < bytes->size(); i += 2) {
      const unsigned value = unsigned(uint8_t((*bytes)[i])) | unsigned(uint8_t((*bytes)[i + 1])) << 8;
      expected.push_back(int16_t(value < 32768 ? int(value) : int(value) - 65536));
    }
    CHECK(std::any_of(expected.begin(), expected.end(), [](int16_t sample) { return sample != 0; }));
    std::string error; auto prepared = sdk::Vfx::prepare("assets/vfx/hit.vfx.json", assets, error);
    CHECK(prepared && error.empty()); CHECK(!blit::is_audio_playing());
    sdk::Vfx effect; CHECK(effect.reserve({prepared})); CHECK(effect.load(prepared));
    AudioCues::set_native_output_available(true);
    const auto before = allocations, reads = assets->stats().read_count;
    CHECK(effect.start(1000)); CHECK(blit::is_audio_playing());
    for(auto sample : expected) CHECK(pcm() == sample);
    CHECK(!blit::is_audio_playing() && pcm() == 0);
    CHECK(allocations == before && assets->stats().read_count == reads);
  }
}
int main(int argc, char **argv) {
  native_availability_preload_and_allocation_free(); formats_rates_and_failures();
  replacement_reload_owner_and_foreign_lifetimes(); synth_coexistence();
  prepared_vfx_timed_pcm();
  if(argc == 2) authored_impact(std::filesystem::u8path(argv[1]));
  std::puts("native_audio_cues_test: passed");
}
