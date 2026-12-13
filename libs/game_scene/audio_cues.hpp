#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace sdk {
  class GameScene;
  class ProjectAssets;

  /// @brief Short, preloaded WAV cues. Preparation and playback use the game thread.
  class AudioCues {
  public:
    /// @brief Create an empty set of cues; load() fills it.
    AudioCues();
    /// @brief Stop this object's cue and release the decoded samples.
    ~AudioCues();

    /// @brief Load a project-relative .audio.json after GameScene::open().
    ///
    /// Each key is a cue ID, each value a project-relative WAV. A failed load leaves the previous cues
    /// available, logs one error and keeps the reason in last_error().
    /// @param project_relative Path of the descriptor inside the project, using '/'.
    /// @param game Open scene whose project supplies the descriptor and WAVs.
    /// @return True if every cue loaded.
    bool load(std::string_view project_relative, const GameScene &game);
    /// @brief Prepare against transactional scene assets before GameScene publishes them. Does not log.
    /// @param path Project-relative descriptor path.
    /// @param assets Project assets being prepared.
    /// @return True if every cue loaded; otherwise last_error() holds the reason.
    bool load(const std::string &path, const std::shared_ptr<ProjectAssets> &assets);

    /// @brief Native backend: call after opening output, and with false before closing it.
    /// Defaults to false. Serialize with playback and engine PCM generation.
    /// SDL manages its own availability; this setter has no effect there.
    /// @param available true while native output is open.
    static void set_native_output_available(bool available) noexcept;

    /// @brief Play once on a single shared cue channel, replacing the previous cue without
    /// interrupting the synth. WAVs are kept in memory as 22050 Hz signed mono PCM.
    /// Native accepts PCM8/PCM16LE mono/stereo at 8000 to 192000 Hz, averages stereo,
    /// and uses nearest-neighbour rate conversion during load, never during play.
    /// @param cue Cue ID from the descriptor.
    /// @return false for an unknown cue or unavailable output.
    bool play(std::string_view cue);

    /// @brief Most recent failure.
    /// @return The message; empty after a successful call.
    const std::string &last_error() const { return last_error_; }
    /// @brief Bytes of decoded PCM held, for cache budgets.
    /// @return Sample storage in bytes.
    size_t byte_cost() const;

  private:
    struct Player;
    std::unique_ptr<Player> player_;
    std::string last_error_;
  };
}
