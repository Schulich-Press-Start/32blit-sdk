#pragma once

#include "scene_3d.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace sdk {
  /// @brief How Reprojection3D produces frames.
  enum class ReprojectionMode3D : uint8_t {
    /// Every frame is rendered on the calling thread, exactly as Scene3D::render().
    Off,
    /// Native rendering while it keeps up; warped frames while the native render time is too long.
    Adaptive,
    /// Warp whenever usable; refresh natively when the quality gate rejects a warped frame.
    Always,
    /// Never warp: one frame is rendered while the game prepares the next, and shown one frame later.
    Overlap
  };

  /// @brief The mode's lower-case name, for logs and HUDs.
  /// @param mode A mode.
  /// @return "off", "adaptive", "always" or "overlap".
  inline const char *reprojection_mode_name(ReprojectionMode3D mode) noexcept {
    switch(mode) {
      case ReprojectionMode3D::Adaptive: return "adaptive";
      case ReprojectionMode3D::Always: return "always";
      case ReprojectionMode3D::Overlap: return "overlap";
      default: return "off";
    }
  }

  /// @brief The flat ground of the current scene, in world units. Past it the renderer shows only
  /// the background, so warped holes on a screen edge that look past it get the background colour
  /// instead of the ground stretched into them.
  struct ReprojectionGround3D {
    /// @brief Height of the ground plane.
    float y = 0;
    /// @brief Smallest x the ground covers.
    float min_x = 0;
    /// @brief Largest x the ground covers.
    float max_x = 0;
    /// @brief Smallest z the ground covers.
    float min_z = 0;
    /// @brief Largest z the ground covers.
    float max_z = 0;
  };

  /// @brief Optional owner-thread work while a fresh render is pending, such as feeding native audio.
  /// Never update simulation, mutate the scene, or re-enter reprojection from this callback.
  struct ReprojectionWaitService3D {
    /// @brief Passed unchanged to service.
    void *context = nullptr;
    /// @brief Called outside the renderer's queue lock on the thread that called render().
    void (*service)(void *context) noexcept = nullptr;
  };

  /// @brief Reprojection3D settings. The defaults are the ones measured on a Miyoo Mini Plus at 1 GHz.
  struct ReprojectionSettings3D {
    /// @brief The starting mode; change it later with Reprojection3D::set_mode().
    ReprojectionMode3D mode = ReprojectionMode3D::Off;
    /// @brief Screen width in pixels; 0 uses Renderer3D::screen_width(). A build with a guard band
    /// (BLIT3D_GUARD_BAND) renders a larger, centred frame around the screen for the warp to use. With an
    /// output scale it is the enlarged screen, a whole multiple of the scale.
    uint16_t screen_width = 0;
    /// @brief Screen height in pixels; 0 uses Renderer3D::screen_height().
    uint16_t screen_height = 0;
    /// @brief Adaptive mode starts warping when the native render time's 75th percentile exceeds this, in ms.
    float adaptive_on_ms = 15.5f;
    /// @brief Adaptive mode returns to native rendering when that percentile falls below this, in ms.
    float adaptive_off_ms = 13.5f;
    /// @brief Adaptive mode never switches twice within this many milliseconds.
    uint32_t adaptive_dwell_ms = 500;
    /// @brief While warping, the native render time is estimated as the render thread's busiest
    /// lane time times this. 0.615 was measured on Town and Route (Miyoo, 1 GHz, 2 lanes), where the
    /// warp shares both cores with the renderer.
    float adaptive_estimate_scale = 0.615f;
    /// @brief A camera move longer than this, in world units, since the newest render (a cut or a
    /// teleport) makes the frame wait for a fresh render instead of warping.
    float jump_distance = 4;
    /// @brief Draw dynamic sprites (the SceneDynamicFilter3D's) at their current pose after the warp.
    bool overlays = true;
    /// @brief Fill the holes the warp leaves. Off leaves the source pixel at the same screen position.
    bool fill = true;
    /// @brief Splat 2x2 blocks of equal depth as one. Faster for a translating camera, coarser at edges.
    bool block_splat = false;
    /// @brief Render this many milliseconds ahead along the camera's motion, so warped frames show
    /// less of the leading edge.
    float lead_ms = 0;
    /// @brief Turn background renders ahead by the camera's current turn and their usual age, so fast
    /// turns outrun the guard band less often. Never ahead by more than the guard band covers, so
    /// stopping or reversing opens no gap; without a guard band it has no effect.
    bool predict_turns = true;
    /// @brief Log adaptive switches with blit::log.
    bool log_switches = true;
    /// @brief Linux: pin the thread that calls frame() to this CPU; -1 leaves it. Best effort.
    int main_cpu = -1;
    /// @brief Linux: pin the render thread to this CPU; -1 leaves it. Best effort.
    int render_cpu = -1;
    /// @brief Linux: SCHED_FIFO priority (1 to 99) for the thread that calls frame() while it warps,
    /// and for this process's child processes (an out-of-process display presenter); 0 leaves them.
    /// Needs the permission to set real-time priorities. Best effort.
    int main_fifo_priority = 0;
    /// @brief Linux: nice value for the render thread and the renderer's worker lanes (the threads
    /// Blit3D names blit3d-lane), never other threads of the process; 0 leaves them.
    int render_nice = 0;
    /// @brief Frames the trace keeps (reserved up front); 0 turns tracing off.
    uint32_t trace_frames = 0;
    /// @brief Broad-gap span threshold in pixels of the 3D picture, before any output scale; 0 disables this criterion.
    /// When both criteria are enabled, refresh only when span AND missing coverage exceed them.
    uint16_t max_fill_span_px = 8;
    /// @brief Broad-gap missing-coverage threshold (0..1); 0 disables this criterion.
    /// Both 0 restore unrestricted warping. Each candidate is assessed independently, without a native-render latch.
    float max_missing_fraction = 0.05f;
    /// @brief Optional platform service during a fresh-frame wait; no callback means an ordinary blocking wait.
    ReprojectionWaitService3D wait_service{};
  };

  /// @brief How one frame was produced, in the trace.
  enum class ReprojectionFrameKind3D : uint8_t {
    /// Rendered on the calling thread (Off, or Adaptive while native).
    Direct,
    /// Warped from the newest render-thread frame.
    Warp,
    /// Warped after waiting for a fresh render: no usable frame (the first frame, a load, or a camera jump).
    WarpAfterRender,
    /// Warped while Adaptive waits for the render thread to go idle before rendering natively again.
    WarpDraining,
    /// Warped from the old scene's frame across a map seam, shifted by the seam.
    WarpAcrossSeam,
    /// A warped candidate exceeded the quality limits; replaced by a fresh current-camera render.
    QualityRefresh,
    /// Shown exactly as the render thread drew it (Overlap).
    Overlapped
  };

  /// @brief One frame of the trace. Times are steady-clock nanoseconds or microsecond durations.
  struct ReprojectionTraceRow3D {
    /// @brief When the frame started.
    uint64_t draw_ns = 0;
    /// @brief When the source frame's packet was recorded (Direct: draw_ns).
    uint64_t source_record_ns = 0;
    /// @brief When the source frame's render finished.
    uint64_t source_done_ns = 0;
    /// @brief Recording the scene (Direct: the render).
    uint32_t record_us = 0;
    /// @brief Waiting for the render thread: a fresh render when needed, or the lock.
    uint32_t wait_us = 0;
    /// @brief The splat.
    uint32_t warp_us = 0;
    /// @brief The hole fill.
    uint32_t fill_us = 0;
    /// @brief Drawing the overlays.
    uint32_t overlay_us = 0;
    /// @brief The source frame's sequence number.
    uint32_t source_seq = 0;
    /// @brief Renders completed so far.
    uint32_t renders = 0;
    /// @brief How the frame was produced.
    ReprojectionFrameKind3D kind = ReprojectionFrameKind3D::Direct;
    /// @brief The widest run of holes at a screen edge, on three rows and three columns, before the fill.
    /// This, missing_pixels and fill_span_px count pixels of the 3D picture, before any output scale.
    uint16_t edge_px = 0;
    /// @brief The adaptive input then: the rolling 75th percentile native render time, in ms.
    float native_ms = 0;
    /// @brief Unreliable missing pixels before filling or replacing the warped candidate.
    uint32_t missing_pixels = 0;
    /// @brief Longest unreliable gap along the fill direction, before any quality refresh.
    uint16_t fill_span_px = 0;
  };

  BLIT3D_VARIANT_BEGIN
  /// @brief Image-based reprojection for one Scene3D. A render thread renders the world into
  /// triple-buffered colour and depth frames. The calling thread warps a usable finished frame,
  /// or waits for a fresh current-camera render when too much information is missing, then draws
  /// dynamic sprites at their current pose. Reprojection can follow the display refresh while the
  /// world renders more slowly. It assumes a static world: anything else that moves must be an overlay.
  ///
  /// Call begin_frame() each render and then frame() when it returns true, render_direct() when it
  /// returns false (or call render() for both). Create it after the Scene3D and destroy it first.
  /// It allocates when it first leaves Off: three render-sized colour and depth frames, one
  /// key buffer of the 3D picture's size, the renderer's depth capture and, in a build with a guard band
  /// or an output scale, one more render-sized frame; nothing per frame after that, on either thread. If that
  /// fails it logs once and renders directly from then on. Where the build has no threads
  /// (available() is false) it always renders directly.
  class Reprojection3D {
  public:
    /// @brief Attach to a scene.
    /// @param scene The scene to render; must outlive this object.
    /// @param settings The settings, copied.
    explicit Reprojection3D(Scene3D &scene, const ReprojectionSettings3D &settings = {});
    /// @brief Stop the render thread.
    ~Reprojection3D();
    Reprojection3D(const Reprojection3D &) = delete;
    Reprojection3D &operator=(const Reprojection3D &) = delete;

    /// @brief Whether this build can run the render thread.
    /// @return false on platforms without threads, where every mode renders directly.
    static bool available() noexcept;
    /// @brief The settings, with the current mode and overlay switch.
    /// @return The settings.
    const ReprojectionSettings3D &settings() const noexcept;
    /// @brief The current mode.
    /// @return The mode.
    ReprojectionMode3D mode() const noexcept;
    /// @brief Change the mode at any time; Off drops work the render thread has not started, and the
    /// first direct render after the render thread goes idle turns the renderer's depth capture off.
    /// @param mode The new mode.
    void set_mode(ReprojectionMode3D mode);
    /// @brief Turn the overlays on or off at any time.
    /// @param enabled true to draw dynamic sprites after the warp.
    void set_overlays(bool enabled) noexcept;
    /// @brief Whether the frames on screen are warped (Adaptive may be either).
    /// @return true while warping.
    bool warping() const noexcept;
    /// @brief The rolling 75th percentile native render time: measured on native frames, estimated
    /// from the render thread's renders while warping. The adaptive input and the seam hold's render time.
    /// @return Milliseconds, 0 before any sample.
    float native_ms() const noexcept;
    /// @brief Completed world renders per second over the last second, on either thread.
    /// @return Renders per second, 0 in the first second.
    float render_rate() const noexcept;

    /// @brief Decide how to draw this frame. Call once per render, before culling.
    /// @return true to call frame(), false to call render_direct().
    bool begin_frame();
    /// @brief The camera the render frame uses for `screen_camera`: widened by the guard band and,
    /// with `lead`, moved ahead along the camera's motion. Cull against it.
    /// @param screen_camera The camera of the presented screen.
    /// @param lead true after begin_frame() returned true.
    /// @return The render camera.
    Camera3DValue render_camera(const Camera3DValue &screen_camera, bool lead) const noexcept;
    /// @brief Warp the newest render to `screen_camera`, draw the overlays, and send this frame's
    /// recording to the render thread. An output scale enlarges the finished picture once, with the
    /// scene's Scene3D::upscale_filter().
    /// @param screen RGB565 target of the settings' screen size, rows packed (row_stride = width * 2).
    /// @param screen_camera The camera of the presented screen.
    /// @param dynamic The sprites drawn as overlays at their current pose (characters, moving props).
    /// @param error Receives the reason on failure.
    /// @return false on failure; the screen is then unchanged or partly drawn.
    bool frame(blit::Surface &screen, const Camera3DValue &screen_camera, SceneDynamicFilter3D dynamic, Error3D &error);
    /// @brief Render on the calling thread, cropping a guard-band frame to the screen.
    /// @param screen RGB565 target of the settings' screen size.
    /// @param screen_camera The camera of the presented screen.
    /// @param error Receives the reason on failure.
    /// @return false on failure.
    bool render_direct(blit::Surface &screen, const Camera3DValue &screen_camera, Error3D &error);
    /// @brief begin_frame(), then frame() or render_direct().
    /// @param screen RGB565 target of the settings' screen size.
    /// @param screen_camera The camera of the presented screen.
    /// @param dynamic The sprites drawn as overlays when warping.
    /// @param error Receives the reason on failure.
    /// @return false on failure.
    bool render(blit::Surface &screen, const Camera3DValue &screen_camera, SceneDynamicFilter3D dynamic, Error3D &error);

    /// @brief The current scene's ground area, so warped holes at the screen edge that look past it
    /// show the background. The colour is read from the rendered frames. Set it after each load.
    /// @param ground The ground plane and its extent.
    void set_ground(const ReprojectionGround3D &ground) noexcept;
    /// @brief Forget the ground: edge holes are filled from their neighbours.
    void clear_ground() noexcept;
    /// @brief The next scene change continues the view (a map seam): keep warping the old scene's
    /// last frame, shifted by the seam, until the new scene's first render is done, instead of
    /// waiting for one. Never for cuts such as doors, where the old image is wrong. GameScene3D
    /// calls it for you when attached with GameScene3D::attach().
    void bridge_next_scene_change() noexcept;
    /// @brief A map seam loads the next scene in `ms` milliseconds. Once that is within two renders,
    /// one last render of the old scene is made ahead along the camera's motion and no other starts,
    /// so the load never waits for the renderer. Renders resume at the scene change, or after 250 ms.
    /// GridWalker calls it for you through GameScene3D::attach().
    /// @param ms Milliseconds until the load.
    void scene_change_in(uint32_t ms) noexcept;
    /// @brief Join the render thread and turn the renderer's depth capture off; afterwards every
    /// frame renders directly. Idempotent.
    void stop();

    /// @brief The traced frames, oldest first; empty unless settings().trace_frames is set.
    /// @return The first row, or null.
    const ReprojectionTraceRow3D *trace() const noexcept;
    /// @brief The number of traced frames; tracing stops once trace_frames are kept.
    /// @return Rows in trace().
    size_t trace_size() const noexcept;
    /// @brief Write the trace as CSV, one row per frame with a header line. File I/O: call it at exit.
    /// @param path The file to write.
    /// @return false when the file cannot be written.
    bool write_trace(const char *path) const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
  };
  BLIT3D_VARIANT_END
}
