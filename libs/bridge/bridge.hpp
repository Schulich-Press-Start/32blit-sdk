#pragma once

#include <cstddef>
#include <cstdint>

namespace sdk {
  class World;
  class SceneRuntime;
  struct Result;

  /// @brief Attach the live World from game init, optionally with its SceneRuntime.
  /// Does nothing unless the native debug bridge was requested. The World and
  /// SceneRuntime must outlive the simulation. Without a SceneRuntime the
  /// snapshot workspace holds up to 4096 entities, 8192 components and 32768
  /// fields, reduced for smaller Worlds.
  /// @param world The live world.
  /// @param scenes Its scene runtime, for scene-aware snapshots; may be null.
  void bridge_attach(World &world, SceneRuntime *scenes = nullptr);

  /// @brief Let one attachment, such as GameScene3D, answer console commands of its own.
  /// Only builds with BLIT_DEV_BRIDGE have this function.
  /// @param context Passed unchanged to `run`; must outlive the registration.
  /// @param run Called with every console line before the built-in commands, and on the simulation thread
  /// between updates like them. It returns false for a line that is not its own, and otherwise sets
  /// `result`. Null removes the registration, but only when it is still the one of `context`.
  void bridge_console(void *context, bool (*run)(void *context, const char *line, Result &result));

  namespace dev_bridge {
    /// @brief What a client asked the simulation to do this tick: run normally, hold, or run one update.
    enum class Tick { Run, Pause, Step };

    /// @brief Status the engine reports to clients each poll.
    struct Info {
      /// @brief Game title.
      const char *title;
      /// @brief Screen width in pixels.
      int width;
      /// @brief Screen height in pixels.
      int height;
      /// @brief Screen pixel format.
      unsigned format;
      /// @brief Time of the last update in microseconds.
      unsigned update_us;
      /// @brief Time of the last render in microseconds.
      unsigned render_us;
      /// @brief The simulator caps game memory.
      bool memory_capped = false;
      /// @brief Current game heap use in bytes.
      std::size_t live_bytes = 0;
      /// @brief Highest game heap use in bytes.
      std::size_t peak_bytes = 0;
    };

    /// @brief Engine hooks. Start before simulation threads; stop after joining them.
    /// Address must be 127.0.0.1:PORT; restore without an address is rejected.
    /// Two concurrent clients; UTF-8 JSON Lines frames up to 1 MiB including LF.
    /// @param address "127.0.0.1:PORT", or null to leave the bridge off.
    /// @param restore_path Snapshot to restore after init, or null.
    /// @return false when the arguments are invalid or the listener cannot open.
    bool start(const char *address, const char *restore_path);
    /// @brief Test whether the bridge is listening.
    /// @return true after a successful start() with an address, until stop().
    bool enabled();
    /// @brief Simulation-thread startup: restore (if requested) before listening.
    /// @return false when attaching or the startup restore failed; true when the bridge is off.
    bool after_init();
    /// @brief Simulation-thread poll. Replace the sampled SDL button state only if an override is active.
    /// @param info Status to publish.
    /// @param buttons The sampled button state; replaced while a client overrides input.
    /// @return Whether to run, hold or single-step this tick.
    Tick poll(const Info &info, uint32_t &buttons);
    /// @brief Simulation thread only. Logs are limited to 4096 bytes; clients with
    /// pending output (or a reply being written) may miss log events.
    /// @param message Terminated log line.
    void log(const char *message);
    /// @brief Disconnect clients and close the listener. Safe to call when not started.
    void stop();
  }
}
