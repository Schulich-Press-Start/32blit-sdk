#include "update_hooks.hpp"

#include <array>

namespace blit {
  namespace {
    struct Entry {
      UpdateObserver observer{};
      uint32_t generation = 0;
      bool active = false;
    };
    // Fixed slots, not a list: attaching never allocates. Sixteen covers the SDK's own observers
    // (scene interpolation, 3D clock) with room for game code.
    std::array<Entry, max_update_observers> entries{};
    // A snapshot of the observers live when an update starts, kept apart from `entries`, so attaching or
    // detaching inside a callback cannot change which observers this update visits.
    std::array<UpdateObserverHandle, max_update_observers> current{};
    uint8_t active_count = 0, current_count = 0;
    uint32_t completed_time = 0, interval_ms = 0;

    bool live(UpdateObserverHandle handle) noexcept {
      return handle && handle.slot < entries.size() && entries[handle.slot].active &&
             entries[handle.slot].generation == handle.generation;
    }
  }

  UpdateObserverHandle add_update_observer(const UpdateObserver &observer) noexcept {
    if(!observer.before && !observer.after) return {};
    for(uint8_t i = 0; i < entries.size(); ++i) {
      auto &entry = entries[i];
      // Retire exhausted slots rather than making an old handle valid again.
      if(entry.active || entry.generation == UINT32_MAX) continue;
      entry.observer = observer;
      ++entry.generation;
      entry.active = true;
      ++active_count;
      return {entry.generation, i};
    }
    return {};
  }

  bool remove_update_observer(UpdateObserverHandle handle) noexcept {
    if(!live(handle)) return false;
    entries[handle.slot].active = false;
    entries[handle.slot].observer = {};
    --active_count;
    return true;
  }

  float fixed_update_alpha(uint32_t render_time) noexcept {
    if(!interval_ms) return 1.0f;
    const uint32_t elapsed = render_time - completed_time;
    return elapsed < interval_ms ? static_cast<float>(elapsed) / interval_ms : 1.0f;
  }

  namespace detail {
    void begin_fixed_update(uint32_t interval_start, uint32_t step_ms) {
      current_count = 0;
      if(!active_count) return;
      // Snapshot handles, not contexts: removal/replacement inside callbacks is safe.
      for(uint8_t i = 0; i < entries.size(); ++i)
        if(entries[i].active) current[current_count++] = {entries[i].generation, i};
      for(uint8_t i = 0; i < current_count; ++i) {
        const auto handle = current[i];
        if(!live(handle)) continue;
        const auto observer = entries[handle.slot].observer;
        if(observer.before) observer.before(observer.context, interval_start, step_ms);
      }
    }

    void end_fixed_update(uint32_t interval_start, uint32_t step_ms) {
      completed_time = interval_start + step_ms;
      interval_ms = step_ms;
      for(uint8_t i = 0; i < current_count; ++i) {
        const auto handle = current[i];
        if(!live(handle)) continue;
        const auto observer = entries[handle.slot].observer;
        if(observer.after) observer.after(observer.context, interval_start, step_ms);
      }
      current_count = 0;
    }

    void reset_fixed_update_clock() noexcept {
      interval_ms = 0;
    }
  }
}
