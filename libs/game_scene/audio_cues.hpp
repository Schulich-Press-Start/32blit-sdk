#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace sdk {
  class GameScene;
  class ProjectAssets;

  /// Short, preloaded WAV cues. Preparation and playback use the game thread.
  class AudioCues {
  public:
    AudioCues();
    ~AudioCues();

    /// Load a project-relative .audio.json after GameScene::open(). Each key is a cue ID,
    /// each value a project-relative WAV. Failure leaves previous cues available.
    bool load(const std::string &path, const GameScene &game);
    /// Prepare against transactional scene assets before GameScene publishes them.
    bool load(const std::string &path, const std::shared_ptr<ProjectAssets> &assets);

    /// Native backend: call after opening output, and with false before closing it.
    /// Defaults to false. Serialize with playback and engine PCM generation.
    /// SDL manages its own availability; this setter has no effect there.
    static void set_native_output_available(bool available) noexcept;

    /// Play once on a single shared cue channel, replacing the previous cue without
    /// interrupting the synth. WAVs are kept in memory as 22050 Hz signed mono PCM.
    /// Native accepts PCM8/PCM16LE mono/stereo at 8000–192000 Hz, averages stereo,
    /// and uses nearest-neighbour rate conversion during load, never during play.
    bool play(std::string_view cue);

    /// Most recent failure; empty after a successful call.
    const std::string &last_error() const { return last_error_; }
    size_t byte_cost() const;

  private:
    struct Player;
    std::unique_ptr<Player> player_;
    std::string last_error_;
  };
}
