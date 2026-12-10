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

  /// One loaded one-shot effect, independent of scene reloads. Use on the game thread.
  class Vfx {
  public:
    Vfx();
    ~Vfx();

    /// @brief Preload a project-relative .vfx.json, its art and any authored audio cues after GameScene::open().
    ///
    /// A failed load leaves the previous effect and its playback intact, logs one error and keeps the reason
    /// in last_error().
    /// @param project_relative Path of the effect inside the project, using '/'.
    /// @param game Open scene whose project supplies the effect.
    /// @return True if the effect loaded.
    bool load(std::string_view project_relative, const GameScene &game);
    /// Prepare immutable art/descriptor/audio once for many independent players.
    /// No playback is triggered while preparing transactional scene assets.
    static std::shared_ptr<const VfxAsset> prepare(std::string_view path,
      const std::shared_ptr<ProjectAssets> &assets, std::string &error);
    bool load(std::shared_ptr<const VfxAsset> asset);
    /// Stage one bounded playback slot for this catalogue. Subsequent load(asset)
    /// reuses its pools without allocating when the asset fits. Stops playback.
    bool reserve(const std::vector<std::shared_ptr<const VfxAsset>> &catalogue);
    /// Requested retained slot bytes, before allocating pools. Throws for null entries.
    static size_t reserve_byte_cost(const std::vector<std::shared_ptr<const VfxAsset>> &catalogue);
    /// Allocation-free preflight for rebinding a reserved active playback slot.
    bool can_load(const std::shared_ptr<const VfxAsset> &asset) const;
    static size_t asset_byte_cost(const std::shared_ptr<const VfxAsset> &asset);
    size_t playback_byte_cost() const;

    /// Start (or restart) at a world pixel, firing zero-offset cues immediately.
    /// Pass the engine's monotonic millisecond timestamp, not a wall clock.
    /// Returns false if no effect is loaded.
    bool start(uint32_t now, blit::Point position = {}, uint32_t seed = 1);
    void update(uint32_t now);
    /// Moving an effect moves future births, never previously born particles.
    void set_origin(blit::Point position);
    /// Cancel future births (including delayed layers), allowing live particles to drain.
    void stop_emitting();

    /// Draw at the most recent update time. view_origin is the world point at (0, 0).
    /// Call after drawing the world for a foreground effect.
    void draw(blit::Surface &target, blit::Point view_origin = {}) const;

    /// Cancel remaining events and drawing. A one-shot cue already fired can finish.
    void stop();
    bool playing() const;
    /// Allocation-free endpoint preflight at a proposed engine timestamp.
    /// Does not advance clocks, emit particles, or fire cues; stale times match update().
    bool playing_at(uint32_t now) const;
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
