#pragma once

#include "types/point.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include <vector>
namespace blit { struct Surface; }

namespace sdk {
  class GameScene;
  class ProjectAssets;
  class VfxAsset;

  /// @brief One loaded one-shot effect, independent of scene reloads. Use on the game thread.
  class Vfx {
  public:
    /// @brief Create an empty effect; nothing plays until a successful load.
    Vfx();
    /// @brief Release the effect, its art and its playback state.
    ~Vfx();

    /// @brief Preload a project-relative .vfx.json, its art and any authored audio cues after GameScene::open().
    ///
    /// A failed load leaves the previous effect and its playback intact, logs one error and keeps the reason
    /// in last_error().
    /// @param project_relative Path of the effect inside the project, using '/'.
    /// @param game Open scene whose project supplies the effect.
    /// @return True if the effect loaded.
    bool load(std::string_view project_relative, const GameScene &game);
    /// @brief Prepare immutable art/descriptor/audio once for many independent players.
    /// No playback is triggered while preparing transactional scene assets.
    /// @param path Project-relative .vfx.json path.
    /// @param assets Asset service of the project.
    /// @param error Receives the reason on failure.
    /// @return The shared asset, or null on failure.
    static std::shared_ptr<const VfxAsset> prepare(std::string_view path,
      const std::shared_ptr<ProjectAssets> &assets, std::string &error);
    /// @brief Play a prepared asset with this player, stopping the current effect.
    /// @param asset From prepare().
    /// @return false, keeping the previous effect and setting last_error(), when the asset is null or
    ///   does not fit a reserved slot.
    bool load(std::shared_ptr<const VfxAsset> asset);
    /// @brief Stage one bounded playback slot for this catalogue. Subsequent load(asset)
    /// reuses its pools without allocating when the asset fits. Stops playback.
    /// @param catalogue Every asset the slot may play.
    /// @return false, with the reason in last_error(), when reserving fails (for example a null entry).
    bool reserve(const std::vector<std::shared_ptr<const VfxAsset>> &catalogue);
    /// @brief Requested retained slot bytes, before allocating pools. Throws for null entries.
    /// @param catalogue Every asset the slot may play.
    /// @return Bytes reserve() would allocate.
    static size_t reserve_byte_cost(const std::vector<std::shared_ptr<const VfxAsset>> &catalogue);
    /// @brief Allocation-free preflight for rebinding a reserved active playback slot.
    /// @param asset Candidate asset.
    /// @return true when load(asset) would succeed without allocating.
    bool can_load(const std::shared_ptr<const VfxAsset> &asset) const;
    /// @brief Bytes one prepared asset holds (descriptor, art and audio), for cache budgets.
    /// @param asset The asset, or null.
    /// @return Its size; 0 for null.
    static size_t asset_byte_cost(const std::shared_ptr<const VfxAsset> &asset);
    /// @brief Bytes this player's particle pools hold.
    /// @return Pool storage in bytes.
    size_t playback_byte_cost() const;

    /// @brief Start (or restart) at a world pixel, firing zero-offset cues immediately.
    /// Pass the engine's monotonic millisecond timestamp, not a wall clock.
    /// @param now Engine time in milliseconds.
    /// @param position World pixel of the effect's origin.
    /// @param seed Random seed; the same seed and times replay the same effect.
    /// @return false if no effect is loaded.
    bool start(uint32_t now, blit::Point position = {}, uint32_t seed = 1);
    /// @brief Advance emitters and fire due cues; does nothing once the effect has finished.
    /// @param now Engine time in milliseconds, on the clock passed to start().
    void update(uint32_t now);
    /// @brief Moving an effect moves future births, never previously born particles.
    /// @param position New origin in world pixels.
    void set_origin(blit::Point position);
    /// @brief Cancel future births (including delayed layers), allowing live particles to drain.
    void stop_emitting();

    /// @brief Draw at the most recent update time. view_origin is the world point at (0, 0).
    /// Call after drawing the world for a foreground effect.
    /// @param target The surface to draw on.
    /// @param view_origin World pixel at the surface's (0, 0).
    void draw(blit::Surface &target, blit::Point view_origin = {}) const;

    /// @brief Cancel remaining events and drawing. A one-shot cue already fired can finish.
    void stop();
    /// @brief Test whether anything is left to draw, emit or fire.
    /// @return true from start() until every layer and particle has finished.
    bool playing() const;
    /// @brief Allocation-free endpoint preflight at a proposed engine timestamp.
    /// Does not advance clocks, emit particles, or fire cues; stale times match update().
    /// @param now Proposed engine time in milliseconds.
    /// @return true if the effect would still be playing at `now`.
    bool playing_at(uint32_t now) const;
    /// @brief The loaded effect's descriptor name.
    /// @return The name, or empty when nothing is loaded; valid until the next load.
    std::string_view name() const;
    /// @brief Reason for the most recent failure.
    /// @return The message; empty after a successful call.
    const std::string &last_error() const { return last_error_; }

  private:
    struct Player;
    std::unique_ptr<Player> player_;
    std::string last_error_;
  };
}
