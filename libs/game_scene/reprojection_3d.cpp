#include "reprojection_3d.hpp"
#include "reproject_3d.hpp"
#include "screen_layers_3d.hpp"
#include "../three_d/detail/effect_view.hpp"
#include "../three_d/affine_3d.hpp"
#include "../three_d/vec3d_math.hpp"
#include "../three_d/detail/fog.hpp"
#include "../three_d/detail/sky.hpp"
#include "../three_d/detail/sky_picture.hpp"
#include "scene_threads.hpp"
#include "../three_d/particles_3d.hpp"
#include "engine/engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>
#if BLIT_SCENE_HAS_THREADS
#include <condition_variable>
#include <thread>
#endif
#if BLIT_SCENE_HAS_THREADS && defined(__linux__)
#include <dirent.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#endif

namespace sdk {
BLIT3D_VARIANT_BEGIN
namespace {
  constexpr uint64_t ns_per_ms = 1000000ull;
  constexpr uint64_t ns_per_us = 1000ull;
  constexpr uint64_t ns_per_second = 1000000000ull;
  // Camera samples further apart than this (a pause, a load) restart the velocity estimate.
  constexpr uint64_t velocity_gap_ns = 100 * ns_per_ms;
  constexpr float seconds_per_ns = 1e-9f;
  constexpr float ms_per_ns = 1e-6f;
  constexpr auto wait_service_interval = std::chrono::milliseconds(4);

  uint64_t monotonic_ns() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
  }

  uint32_t elapsed_us(uint64_t from_ns, uint64_t to_ns) { return uint32_t((to_ns - from_ns) / ns_per_us); }

  Vec3D offset(Vec3D a, Vec3D by) { return {a.x + by.x, a.y + by.y, a.z + by.z}; }

  bool same_camera(const Camera3DValue &a, const Camera3DValue &b) {
    return a.position.x == b.position.x && a.position.y == b.position.y && a.position.z == b.position.z &&
           a.target.x == b.target.x && a.target.y == b.target.y && a.target.z == b.target.z &&
           a.up.x == b.up.x && a.up.y == b.up.y && a.up.z == b.up.z && a.fov_degrees == b.fov_degrees &&
           a.aspect_ratio == b.aspect_ratio && a.near_plane == b.near_plane &&
           a.projection == b.projection && a.view_height == b.view_height;
  }

#if BLIT_SCENE_HAS_THREADS && defined(__linux__)
  // Linux scheduling, all best effort: a failure leaves the thread as it was.
  bool pin_current_thread(int cpu) {
    if(cpu < 0) return true;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    return sched_setaffinity(0, sizeof(set), &set) == 0;
  }

  bool set_current_fifo(int priority) {
    sched_param param{};
    param.sched_priority = priority;
    return sched_setscheduler(0, priority > 0 ? SCHED_FIFO : SCHED_OTHER, &param) == 0;
  }

  long current_tid() { return long(syscall(SYS_gettid)); }

  bool nice_thread(long tid, int nice) { return setpriority(PRIO_PROCESS, id_t(tid), nice) == 0; }

  // An out-of-process display presenter is this process's child and waits on the panel for the
  // thread that presents; give it the same real-time priority.
  void raise_children(int priority) {
    DIR *proc = opendir("/proc");
    if(!proc) return;
    const pid_t self = getpid();
    while(dirent *entry = readdir(proc)) {
      char *end = nullptr;
      const long pid = std::strtol(entry->d_name, &end, 10);
      if(*end || pid <= 0) continue;
      char path[64], stat[512];
      std::snprintf(path, sizeof(path), "/proc/%ld/stat", pid);
      FILE *file = std::fopen(path, "r");
      if(!file) continue;
      const size_t bytes = std::fread(stat, 1, sizeof(stat) - 1, file);
      std::fclose(file);
      stat[bytes] = 0;
      const char *close = std::strrchr(stat, ')');
      long parent = 0;
      if(!close || std::sscanf(close + 1, " %*c %ld", &parent) != 1 || parent != self) continue;
      sched_param param{};
      param.sched_priority = priority;
      sched_setscheduler(pid_t(pid), SCHED_FIFO, &param);
    }
    closedir(proc);
  }

  // The renderer's worker lanes, which Blit3D names blit3d-lane; never other threads of the process
  // (audio, input, presenters).
  void renderer_lanes(std::vector<long> &tids) {
    DIR *tasks = opendir("/proc/self/task");
    if(!tasks) return;
    while(dirent *entry = readdir(tasks)) {
      char *end = nullptr;
      const long tid = std::strtol(entry->d_name, &end, 10);
      if(*end || tid <= 0) continue;
      char path[64], name[32] = {};
      std::snprintf(path, sizeof(path), "/proc/self/task/%ld/comm", tid);
      FILE *file = std::fopen(path, "r");
      if(!file) continue;
      const bool read = std::fgets(name, sizeof(name), file) != nullptr;
      std::fclose(file);
      if(read && std::strncmp(name, "blit3d-lane", 11) == 0) tids.push_back(tid);
    }
    closedir(tasks);
  }

  uint64_t thread_cpu_ns() {
    timespec now;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
    return uint64_t(now.tv_sec) * ns_per_second + uint64_t(now.tv_nsec);
  }

  // CPU time another thread of this process has run: Linux's per-thread scheduler clock id
  // (CPUCLOCK_PERTHREAD | CPUCLOCK_SCHED), as pthread_getcpuclockid builds it.
  uint64_t task_cpu_ns(long tid) {
    const clockid_t clock = clockid_t((~unsigned(tid)) << 3) | 6;
    timespec now;
    if(clock_gettime(clock, &now) != 0) return 0;
    return uint64_t(now.tv_sec) * ns_per_second + uint64_t(now.tv_nsec);
  }
#endif
}

struct Reprojection3D::Impl {
  struct Slot {
    std::unique_ptr<uint16_t[]> color, depth;
    Camera3DValue camera{};
    uint64_t epoch = 0, seq = 0, record_ns = 0, start_ns = 0, done_ns = 0;
    // What is drawn over this picture when it is shown, and the sky a warp of it still has.
    detail::ScreenLayers3D layers{};
    // `finished`: show() drew the layers in place. `weather`: rain or snow is in the picture. Either way
    // the colours are no longer a warp source.
    bool valid = false, has_depth = false, finished = false, weather = false;
    // What is held was moved from the picture into the held layer, and the gap it left was filled.
    bool held_split = false, held_filled = false;
  };

  Impl(Scene3D &view, const ReprojectionSettings3D &values)
    : scene(view), settings(values),
      screen_width(values.screen_width ? values.screen_width : Renderer3D::screen_width()),
      screen_height(values.screen_height ? values.screen_height : Renderer3D::screen_height()),
      view_width(screen_width / scale), view_height(screen_height / scale),
      render_width(Renderer3D::render_width()), render_height(Renderer3D::render_height()),
      picture(nullptr, blit::PixelFormat::RGB565, blit::Size(view_width, view_height)) {
    trace.reserve(settings.trace_frames);
  }

  Scene3D &scene;
  ReprojectionSettings3D settings;
  // The screen is `scale` times the view, the part of a render frame that is shown.
  const int scale = Renderer3D::output_scale();
  const int screen_width, screen_height, view_width, view_height, render_width, render_height;
  // A view-sized picture to enlarge, pointed at its pixels before each use.
  blit::Surface picture;
  // Main thread only.
  bool started = false, stopped = false, allocation_failed = false, capturing = false;
  Slot slots[3];
  // `direct` holds a render frame that cannot go straight to the screen: a native one Adaptive keeps, or
  // with an output scale the warped view before it is enlarged.
  std::unique_ptr<uint16_t[]> keys, direct;
  // What is held in the last picture it was split from, and the rows with any of it. The depth is 0 elsewhere.
  std::unique_ptr<uint16_t[]> held_color, held_depth;
  int held_first = 0, held_end = 0;
  // The sky's colour in each row of the view, for holes past the ground.
  std::unique_ptr<effects::SkyRow[]> sky_rows;
  // Particles of the frame being drawn, which the packet's own picture leaves out.
  ParticleFrame3D particles;
  ScenePacket3D packet;
  std::vector<ScenePacket3D::Overlay> overlays;
  // Rain or snow of the frame being drawn, which the packet's own picture leaves out.
  Weather3DValue weather{};
  std::vector<ReprojectionTraceRow3D> trace;
  float rate = 0;
  uint64_t rate_window_ns = 0, rate_window_renders = 0, direct_renders = 0;
  bool warping = false, draining = false, main_is_fifo = false;
  uint64_t switched_ns = 0, seen_native_seq = 0;
  reproject_detail::RenderTimes times;
  Vec3D velocity{}, last_position{};
  uint64_t last_camera_ns = 0;
  // Map seam bridge: the old scene's frames stay usable, their camera shifted by bridge_offset,
  // until a render of the new scene replaces them.
  bool bridge_requested = false, bridging = false;
  uint64_t bridge_epoch = 0;
  Vec3D bridge_offset{};
  ReprojectionGround3D ground{};
  bool has_ground = false;
  // Where the last source frame had a background pixel.
  size_t background_hint = 0;
  reproject_detail::SeamHold hold;
  Error3D reported_failure = Error3D::None;
  bool reported_flat = false;
  int shown_slot = 2;
  // Overlap: the render the next frame shows, 0 for none.
  uint64_t overlap_seq = 0;
#if BLIT_SCENE_HAS_THREADS
  std::thread thread;
  std::mutex mutex;
  std::condition_variable work_cv, done_cv;
  // Guarded by mutex.
  bool stopping = false, completed_fresh = false, executing = false, pending_depth = false;
  ScenePacket3D pending;
  uint64_t pending_seq = 0, pending_record_ns = 0, taken_seq = 0, completed_seq = 0, failed_seq = 0;
  int render_slot = 0, completed_slot = 1;
  uint64_t renders = 0, native_seq = 0, native_ns = 0;
  Error3D failure = Error3D::None;
  // Renderer lanes whose CPU time the render thread reads for its native-time estimate (Linux).
  std::vector<long> lane_tids;
  // Render thread only.
  ScenePacket3D working;
#endif

  void log_switch(const char *what) {
    if(settings.log_switches) blit::log("Reprojection3D: adaptive %s (native p75 %.1f ms)", what, double(times.p75()));
  }

  // The frames and buffers, allocated once when reprojection is first used.
  bool ensure_buffers() {
    if(keys) return true;
    if(allocation_failed) return false;
    const size_t render_pixels = size_t(render_width) * size_t(render_height);
    for(auto &slot : slots) {
      slot.color.reset(new(std::nothrow) uint16_t[render_pixels]());
      slot.depth.reset(new(std::nothrow) uint16_t[render_pixels]());
      if(!slot.color || !slot.depth) return fail_allocation();
    }
    if(scale > 1 || render_width != screen_width || render_height != screen_height) {
      direct.reset(new(std::nothrow) uint16_t[render_pixels]());
      if(!direct) return fail_allocation();
    }
    held_color.reset(new(std::nothrow) uint16_t[render_pixels]());
    held_depth.reset(new(std::nothrow) uint16_t[render_pixels]());
    if(!held_color || !held_depth) return fail_allocation();
    reserve(packet);
#if BLIT_SCENE_HAS_THREADS
    reserve(pending);
    reserve(working);
#endif
    overlays.reserve(scene.config().max_draws);
    particles.particles.reserve(scene.config().max_particles);
    keys.reset(new(std::nothrow) uint16_t[size_t(view_width) * size_t(view_height)]());
    sky_rows.reset(new(std::nothrow) effects::SkyRow[size_t(view_height)]);
    return (keys && sky_rows) || fail_allocation();
  }

  // Called once: allocation_failed keeps every later frame from trying again.
  bool fail_allocation() {
    allocation_failed = true;
    for(auto &slot : slots) { slot.color.reset(); slot.depth.reset(); }
    direct.reset();
    held_color.reset();
    held_depth.reset();
    keys.reset();
    sky_rows.reset();
    blit::log(blit::LogLevel::Error, "Reprojection3D: out of memory for the frames; rendering directly");
    return false;
  }

  // Every value of a packet but its lists.
  static void copy_values(const ScenePacket3D &from, ScenePacket3D &to) {
    static_cast<SceneView3D &>(to) = from;
    to.epoch = from.epoch;
    to.empty = from.empty;
    to.post_fx = from.post_fx;
  }

  // The renderer copies depth only while the render thread or adaptive mode may use it.
  bool ensure_capture(Error3D &error) {
    if(capturing) return true;
    if(!scene.set_depth_capture(true, error)) return fail_allocation();
    capturing = true;
    return true;
  }

  void disable_capture() {
    if(!capturing) return;
    Error3D ignored = Error3D::None;
    if(scene.set_depth_capture(false, ignored)) capturing = false;
  }

  // Off: stop copying depth once the render thread is idle, so it never renders without capture.
  void release_capture() {
    if(!capturing) return;
#if BLIT_SCENE_HAS_THREADS
    {
      std::lock_guard<std::mutex> lock(mutex);
      if(executing || taken_seq != pending_seq) return;
    }
#endif
    disable_capture();
  }

  void reserve(ScenePacket3D &each) const {
    const auto &limits = scene.config();
    each.instances.reserve(limits.max_draws);
    each.billboards.reserve(limits.max_draws);
    each.overlays.reserve(limits.max_draws);
    each.particles.reserve(limits.max_particles);
    each.round_shadows.reserve(limits.renderer.max_round_shadows);
  }

  bool screen_fits(const blit::Surface &screen) const {
    return screen.data && screen.format == blit::PixelFormat::RGB565 && screen.bounds.w == screen_width &&
           screen.bounds.h == screen_height && screen.row_stride == size_t(screen_width) * 2 &&
           view_width * scale == screen_width && view_height * scale == screen_height &&
           (scale == 1 || !(reinterpret_cast<uintptr_t>(screen.data) & 1)) &&
           render_width >= view_width && render_height >= view_height &&
           (render_width - view_width) % 2 == 0 && (render_height - view_height) % 2 == 0 &&
           view_width <= reproject_detail::max_fill_width;
  }

  // The first pixel of a render frame's centred view.
  size_t view_origin() const {
    return size_t(render_height - view_height) / 2 * size_t(render_width) + size_t(render_width - view_width) / 2;
  }

  // Draws the layers on a view-sized picture in place and enlarges it to the screen.
  bool enlarge(uint16_t *pixels, int stride, blit::Surface &screen, const detail::ScreenLayers3D &layers, Error3D &error) {
    picture.data = reinterpret_cast<uint8_t *>(pixels);
    picture.row_stride = uint16_t(stride * 2);
    return scene.present_view(picture, screen, layers, error);
  }

  // Shows the centre of a render frame. An output scale finishes the frame itself, which saves a copy.
  bool show(uint16_t *frame, blit::Surface &screen, const detail::ScreenLayers3D &layers, Error3D &error) {
    frame += view_origin();
    if(scale > 1) return enlarge(frame, render_width, screen, layers, error);
    for(int y = 0; y < view_height; ++y)
      std::memcpy(screen.data + size_t(y) * screen.row_stride, frame + size_t(y) * size_t(render_width), size_t(view_width) * 2);
    return scene.present_layers(screen, layers, error);
  }

  // The screen camera's turn as axis * radians per second, and the usual age of a warped render.
  Vec3D turn{}, last_forward{};
  float render_age_s = 0;

  static Vec3D cross(Vec3D a, Vec3D b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
  static Vec3D forward_of(const Camera3DValue &camera) {
    const Vec3D f{camera.target.x - camera.position.x, camera.target.y - camera.position.y, camera.target.z - camera.position.z};
    const float length = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
    if(!(length > 0)) return {};
    return {f.x / length, f.y / length, f.z / length};
  }
  void turn_ahead(Camera3DValue &camera, float guard_degrees) const {
    const float rate = std::sqrt(turn.x * turn.x + turn.y * turn.y + turn.z * turn.z);
    const float angle = std::min(rate * render_age_s, guard_degrees * (3.14159265f / 180.0f));
    if(!(angle > 1e-4f)) return;
    // The axis is perpendicular to the view direction, so this is the whole rotation.
    const Vec3D axis{turn.x / rate, turn.y / rate, turn.z / rate};
    const Vec3D view{camera.target.x - camera.position.x, camera.target.y - camera.position.y, camera.target.z - camera.position.z};
    const Vec3D side = cross(axis, view);
    const float c = std::cos(angle), s = std::sin(angle);
    camera.target = offset(camera.position, {view.x * c + side.x * s, view.y * c + side.y * s, view.z * c + side.z * s});
  }

  Camera3DValue render_camera(const Camera3DValue &screen_camera, bool lead) const {
    auto camera = guard_band_camera3d(screen_camera, view_width, view_height, render_width, render_height);
    // An overlapped frame is shown as it is, so it must be drawn from the camera it was asked for.
    lead = lead && settings.mode != ReprojectionMode3D::Overlap;
    const float lead_ms = settings.lead_ms + hold.lead_ms();
    if(lead && lead_ms > 0) {
      const float t = lead_ms * 0.001f;
      const Vec3D ahead{velocity.x * t, velocity.y * t, velocity.z * t};
      camera.position = offset(camera.position, ahead);
      camera.target = offset(camera.target, ahead);
    }
    if(lead && settings.predict_turns) turn_ahead(camera, (camera.fov_degrees - screen_camera.fov_degrees) * 0.5f);
    return camera;
  }

  // Records the picture a warp starts from, without what is drawn after the warp. Falling drops and
  // particles would be stretched with the wall behind them.
  bool record_source(const Camera3DValue &camera, const Camera3DValue &screen_camera, SceneDynamicFilter3D dynamic, Error3D &error) {
    if(!scene.record(packet, error, &camera, settings.overlays ? dynamic : SceneDynamicFilter3D{})) return false;
    carry_held(camera, render_camera(screen_camera, false));
    overlays.swap(packet.overlays);
    particles.swap_particles(packet);
    packet.clear_particles();
    weather = packet.environment.weather;
    packet.environment.weather = {};
    return true;
  }

  // A fresh frame is a current-camera crop, never a predicted view with new holes.
  bool remove_prediction(const Camera3DValue &recorded_camera, const Camera3DValue &screen_camera,
                         SceneDynamicFilter3D dynamic, Error3D &error) {
    const auto camera = render_camera(screen_camera, false);
    return same_camera(recorded_camera, camera) || record_source(camera, screen_camera, dynamic, error);
  }

  // A render made ahead of the camera must show held things where the screen's own camera sees them.
  void carry_held(const Camera3DValue &camera, const Camera3DValue &from) noexcept {
    if(same_camera(camera, from)) return;
    const auto place = [](const Camera3DValue &value, Affine3D &pose) {
      Vec3D forward, right, up;
      if(!camera_basis3d(value, forward, right, up)) return false;
      pose.m = {right.x, up.x, -forward.x, value.position.x, right.y, up.y, -forward.y, value.position.y,
                right.z, up.z, -forward.z, value.position.z};
      return true;
    };
    Affine3D ahead, here, inverse;
    if(!place(camera, ahead) || !place(from, here) || !affine3d_inverse(here, inverse)) return;
    const Affine3D carry = affine3d_multiply(ahead, inverse);
    for(auto &item : packet.instances) {
      if(!item.options.held_in_front) continue;
      item.world = affine3d_multiply(carry, item.affine ? item.world : affine3d(item.transform));
      item.affine = true;
    }
    for(auto &item : packet.billboards) if(item.value.held_in_front) item.world = affine3d_multiply(carry, item.world);
  }

  // Moves what is held in a picture into the layer, once per picture.
  void split_held(Slot &slot) {
    if(slot.held_split) return;
    std::fill(held_depth.get() + size_t(held_first) * size_t(render_width), held_depth.get() + size_t(held_end) * size_t(render_width), uint16_t(0));
    held_first = slot.layers.held_first;
    held_end = slot.layers.held_end;
    reproject_detail::split_held(slot.color.get(), slot.depth.get(), render_width, held_first, held_end, held_color.get(), held_depth.get());
    slot.held_split = true;
  }
  // The same, and makes the picture a warp source.
  void take_held(Slot &slot) {
    split_held(slot);
    if(slot.held_filled) return;
    reproject_detail::fill_behind_held(slot.color.get(), slot.depth.get(), render_width, held_first, held_end);
    slot.held_filled = true;
  }

  // Particles and weather over a whole picture that was drawn without them. `held` is the held layer's depth at
  // the picture's first pixel.
  void draw_air(const ParticleList3D &values, const Weather3DValue &falling, const Camera3DValue &camera, const Fog3DValue &fog, uint16_t *color,
                size_t stride, uint16_t *depth, size_t depth_stride, uint16_t depth_offset, const uint16_t *held, int width, int height) {
    ParticlePicture3D target;
    target.pixels = color;
    target.stride = stride;
    target.depth = depth;
    target.depth_stride = depth_stride;
    target.depth_offset = depth_offset;
    target.held_depth = held;
    target.held_stride = size_t(render_width);
    target.width = width;
    target.height = height;
    target.shown_width = view_width;
    target.shown_height = view_height;
    target.fog = fog;
    if(!values.empty()) scene.present_particles(values, camera, target);
    if(falling.enabled) scene.present_weather(falling, camera, {color, stride, depth, depth_stride, width, 0, height}, depth_offset);
    if(!values.empty()) scene.present_held_particles(target);
  }

  // What a raw Scene3D::render_frame() left out of the picture that keep_warm() copied.
  void draw_warm_air(uint16_t *color, size_t stride, const Camera3DValue &camera) {
    const Slot &slot = slots[shown_slot];
    draw_air(scene.frame_particles(), slot.layers.weather, camera, slot.layers.fog, color, stride, slot.depth.get(), size_t(render_width), 0, held_depth.get(),
             render_width, render_height);
  }

  void crop(const Slot &source, reproject_detail::Target target) const {
    for(int y = 0; y < view_height; ++y) {
      const size_t from = view_origin() + size_t(y) * size_t(render_width);
      const size_t to = size_t(y) * size_t(view_width);
      std::memcpy(target.color + to, source.color.get() + from, size_t(view_width) * 2);
      for(int x = 0; x < view_width; ++x) target.key[to + size_t(x)] = uint16_t(source.depth[from + size_t(x)] + 1);
    }
  }

  void track_camera(const Camera3DValue &screen_camera, uint64_t draw_ns) {
    // Camera velocity for the render lead, smoothed over refreshes.
    if(last_camera_ns && draw_ns > last_camera_ns && draw_ns - last_camera_ns < velocity_gap_ns) {
      const float dt = float(draw_ns - last_camera_ns) * seconds_per_ns;
      const Vec3D v{(screen_camera.position.x - last_position.x) / dt, (screen_camera.position.y - last_position.y) / dt,
                    (screen_camera.position.z - last_position.z) / dt};
      velocity = {(velocity.x + v.x) * 0.5f, (velocity.y + v.y) * 0.5f, (velocity.z + v.z) * 0.5f};
      // For the small turn between two refreshes the cross product is the axis times the angle.
      const Vec3D forward = forward_of(screen_camera), step = cross(last_forward, forward);
      turn = {(turn.x + step.x / dt) * 0.5f, (turn.y + step.y / dt) * 0.5f, (turn.z + step.z / dt) * 0.5f};
    } else velocity = turn = {};
    last_forward = forward_of(screen_camera);
    last_position = screen_camera.position;
    last_camera_ns = draw_ns;
  }

  uint64_t completed_renders() {
#if BLIT_SCENE_HAS_THREADS
    std::lock_guard<std::mutex> lock(mutex);
    return renders;
#else
    return 0;
#endif
  }

  void update_rate(uint64_t now_ns) {
    const uint64_t total = completed_renders() + direct_renders;
    if(!rate_window_ns) { rate_window_ns = now_ns; rate_window_renders = total; return; }
    if(now_ns - rate_window_ns < ns_per_second) return;
    rate = float(double(total - rate_window_renders) * double(ns_per_second) / double(now_ns - rate_window_ns));
    rate_window_ns = now_ns;
    rate_window_renders = total;
  }

  void add_trace(const ReprojectionTraceRow3D &row) {
    if(trace.size() < trace.capacity()) trace.push_back(row);
  }

  // SCHED_FIFO protects the warp cadence from the render lanes but slows native rendering, whose
  // FIFO owner lane would wait for a normal-priority worker lane; so only while warping.
  void set_main_fifo(bool fifo) {
#if BLIT_SCENE_HAS_THREADS && defined(__linux__)
    if(settings.main_fifo_priority <= 0 || fifo == main_is_fifo) return;
    if(set_current_fifo(fifo ? settings.main_fifo_priority : 0)) main_is_fifo = fifo;
#else
    (void)fifo;
#endif
  }

  // Drop work the render thread has not taken.
  void drop_pending() {
#if BLIT_SCENE_HAS_THREADS
    std::lock_guard<std::mutex> lock(mutex);
    taken_seq = pending_seq;
#endif
  }

  // A warp moves pixels by their distance from a lens, which a flat camera does not have.
  bool cannot_warp(const Camera3DValue &camera) {
    if(camera.projection != Projection3D::Flat ||
       (settings.mode != ReprojectionMode3D::Always && settings.mode != ReprojectionMode3D::Adaptive)) return false;
    if(!reported_flat) blit::log("Reprojection3D: a flat camera is drawn directly in Always and Adaptive");
    reported_flat = true;
    return true;
  }

  void report_failure(Error3D error) {
    if(error == reported_failure) return;
    reported_failure = error;
    if(error != Error3D::None) blit::log(blit::LogLevel::Error, "Reprojection3D: render failed: %s", error_text(error));
  }

  // The newest native frame becomes the warp source, so switching to warping needs no render.
  void keep_warm(const uint16_t *color, size_t stride, const Camera3DValue &camera, const detail::ScreenLayers3D &layers,
                 uint64_t draw_ns, uint64_t done_ns) {
    const uint16_t *depth = scene.depth_capture();
    if(!depth || !keys) return;
    Slot &slot = slots[shown_slot];
    for(int y = 0; y < render_height; ++y)
      std::memcpy(slot.color.get() + size_t(y) * size_t(render_width), color + size_t(y) * stride, size_t(render_width) * 2);
    std::memcpy(slot.depth.get(), depth, size_t(render_width) * size_t(render_height) * sizeof(uint16_t));
    slot.camera = camera;
    slot.epoch = scene.epoch();
    slot.seq = 0;
    slot.record_ns = slot.start_ns = draw_ns;
    slot.done_ns = done_ns;
    slot.layers = layers;
    slot.valid = slot.has_depth = true;
    slot.finished = slot.weather = slot.held_split = slot.held_filled = false;
    split_held(slot);
  }

#if BLIT_SCENE_HAS_THREADS
  bool ensure_started(Error3D &error) {
    if(stopped) { error = Error3D::InvalidHandle; return false; }
    if(!ensure_buffers()) { error = Error3D::OutOfMemory; return false; }
    if(settings.mode != ReprojectionMode3D::Overlap && !ensure_capture(error)) return false;
    if(started) return true;
#if defined(__linux__)
    pin_current_thread(settings.main_cpu);
    if(settings.main_fifo_priority > 0) {
      raise_children(settings.main_fifo_priority);
      set_main_fifo(settings.mode == ReprojectionMode3D::Always || warping);
    }
    // The renderer's worker lane already runs (the session renders on its first prepare); it
    // renders for the render thread, so it takes the render thread's nice.
    renderer_lanes(lane_tids);
    if(settings.render_nice) for(const long tid : lane_tids) nice_thread(tid, settings.render_nice);
#endif
    thread = std::thread(&Impl::run, this);
    started = true;
    return true;
  }

  void run() {
#if defined(__linux__)
    pin_current_thread(settings.render_cpu);
    if(settings.render_nice) nice_thread(current_tid(), settings.render_nice);
#endif
    const size_t lanes = std::min<size_t>(lane_tids.size(), 4);
    std::unique_lock<std::mutex> lock(mutex);
    for(;;) {
      while(!stopping && pending_seq == taken_seq) work_cv.wait(lock);
      if(stopping) break;
      pending.instances.swap(working.instances);
      pending.billboards.swap(working.billboards);
      pending.swap_particles(working);
      pending.round_shadows.swap(working.round_shadows);
      copy_values(pending, working);
      const uint64_t seq = pending_seq, record_ns = pending_record_ns;
      const bool with_depth = pending_depth;
      taken_seq = seq;
      executing = true;
      Slot &slot = slots[render_slot];
      uint16_t *const depth = with_depth ? slot.depth.get() : nullptr;
      lock.unlock();
      const uint64_t start_ns = monotonic_ns();
      Error3D error = Error3D::None;
      blit::Surface target(reinterpret_cast<uint8_t *>(slot.color.get()), blit::PixelFormat::RGB565,
                           blit::Size(render_width, render_height));
#if defined(__linux__)
      // The busiest lane's CPU time estimates a native render: preemption by the warping thread
      // inflates the wall time, not the CPU time.
      uint64_t lane_before[4] = {};
      for(size_t i = 0; i < lanes; ++i) lane_before[i] = task_cpu_ns(lane_tids[i]);
      const uint64_t owner_before = thread_cpu_ns();
      const bool ok = scene.execute_frame(working, target, depth, error, &slot.layers);
      uint64_t native = thread_cpu_ns() - owner_before;
      for(size_t i = 0; i < lanes; ++i) native = std::max(native, task_cpu_ns(lane_tids[i]) - lane_before[i]);
#else
      (void)lanes;
      const bool ok = scene.execute_frame(working, target, depth, error, &slot.layers);
      const uint64_t native = monotonic_ns() - start_ns;
#endif
      const uint64_t done_ns = monotonic_ns();
      if(ok) {
        slot.camera = working.camera;
        slot.epoch = working.epoch;
        slot.seq = seq;
        slot.record_ns = record_ns;
        slot.start_ns = start_ns;
        slot.done_ns = done_ns;
        slot.valid = true;
        slot.has_depth = with_depth;
        slot.finished = slot.held_split = slot.held_filled = false;
        slot.weather = working.environment.weather.enabled;
      }
      lock.lock();
      executing = false;
      if(ok) {
        std::swap(render_slot, completed_slot);
        completed_seq = seq;
        completed_fresh = true;
        ++renders;
        native_ns = native;
        ++native_seq;
      } else {
        failed_seq = seq;
        // A packet recorded before a load is stale, not a failure.
        if(error != Error3D::InvalidHandle) failure = error;
      }
      done_cv.notify_all();
    }
  }

  void submit_locked(uint64_t record_ns) {
    pending.instances.swap(packet.instances);
    pending.billboards.swap(packet.billboards);
    pending.swap_particles(packet);
    pending.round_shadows.swap(packet.round_shadows);
    copy_values(packet, pending);
    pending_record_ns = record_ns;
    // A picture with particles in it is never warped: that would stretch them with the wall behind them.
    pending_depth = capturing && pending.particle_list().empty();
    ++pending_seq;
    work_cv.notify_all();
  }

  // Packet storage swaps with pending; the caller records it once before submission.
  bool fresh_locked(std::unique_lock<std::mutex> &lock, uint64_t record_ns, Error3D &error) {
    submit_locked(record_ns);
    return show_locked(lock, pending_seq, error);
  }

  // Waits for a submitted render and makes it the shown one.
  bool show_locked(std::unique_lock<std::mutex> &lock, uint64_t wanted, Error3D &error) {
    while(completed_seq < wanted && failed_seq < wanted) {
      if(!settings.wait_service.service) done_cv.wait(lock);
      else {
        // Audio mixing stays on its owner thread while the worker makes the fresh image.
        lock.unlock();
        settings.wait_service.service(settings.wait_service.context);
        lock.lock();
        if(completed_seq < wanted && failed_seq < wanted)
          done_cv.wait_for(lock, wait_service_interval);
      }
    }
    if(completed_seq < wanted) {
      error = failure != Error3D::None ? failure : Error3D::InvalidHandle;
      failure = Error3D::None;
      return false;
    }
    if(completed_fresh) std::swap(shown_slot, completed_slot);
    completed_fresh = false;
    return true;
  }

  // The last frame's render finishes first, so recording this frame finds the renderer idle. This
  // frame then renders while the caller draws its HUD, presents, and updates the game.
  bool overlap_frame(blit::Surface &screen, const Camera3DValue &screen_camera, Error3D &error) {
    const uint64_t draw_ns = monotonic_ns();
    bool ready = false;
    if(overlap_seq) {
      std::unique_lock<std::mutex> lock(mutex);
      Error3D failed = Error3D::None;
      // A render recorded before a load is stale; this frame's own render replaces it below.
      ready = show_locked(lock, overlap_seq, failed) && slots[shown_slot].epoch == scene.epoch();
      if(failed != Error3D::InvalidHandle) report_failure(failed);
    }
    overlap_seq = 0;
    bridge_requested = bridging = false;
    const uint64_t waited_ns = monotonic_ns();
    release_capture();
    const auto camera = render_camera(screen_camera, false);
    if(!scene.record(packet, error, &camera, {})) return false;
    const uint64_t recorded_ns = monotonic_ns();
    {
      std::unique_lock<std::mutex> lock(mutex);
      submit_locked(draw_ns);
      // Without an image to show, as on the first frame, this one waits. The next call shows it again.
      if(!ready && !show_locked(lock, pending_seq, error)) return false;
      overlap_seq = pending_seq;
    }
    const uint64_t shown_ns = monotonic_ns();
    Slot &shown = slots[shown_slot];
    if(!show(shown.color.get(), screen, shown.layers, error)) return false;
    if(scale > 1 && !shown.finished) {
      // show() finished the slot itself. The first image is shown twice and must not get its layers twice.
      shown.finished = true;
      shown.layers = {};
      shown.layers.fx.enabled = false;
    }
    track_camera(screen_camera, draw_ns);
    update_rate(draw_ns);
    if(trace.size() < trace.capacity()) {
      ReprojectionTraceRow3D row;
      row.draw_ns = draw_ns;
      row.source_record_ns = shown.record_ns;
      row.source_done_ns = shown.done_ns;
      row.record_us = elapsed_us(waited_ns, recorded_ns);
      row.wait_us = elapsed_us(draw_ns, waited_ns) + elapsed_us(recorded_ns, shown_ns);
      row.overlay_us = elapsed_us(shown_ns, monotonic_ns());
      row.source_seq = uint32_t(shown.seq);
      row.renders = uint32_t(completed_renders());
      row.kind = ReprojectionFrameKind3D::Overlapped;
      row.native_ms = times.p75();
      add_trace(row);
    }
    return true;
  }
#endif
};

Reprojection3D::Reprojection3D(Scene3D &scene, const ReprojectionSettings3D &settings)
  : impl_(new Impl(scene, settings)) {}

Reprojection3D::~Reprojection3D() { stop(); }

bool Reprojection3D::available() noexcept { return thread_detail::available; }
const ReprojectionSettings3D &Reprojection3D::settings() const noexcept { return impl_->settings; }
ReprojectionMode3D Reprojection3D::mode() const noexcept { return impl_->settings.mode; }
void Reprojection3D::set_overlays(bool enabled) noexcept { impl_->settings.overlays = enabled; }
bool Reprojection3D::warping() const noexcept { return impl_->warping || impl_->draining; }
float Reprojection3D::native_ms() const noexcept { return impl_->times.p75(); }
float Reprojection3D::render_rate() const noexcept { return impl_->rate; }
void Reprojection3D::set_ground(const ReprojectionGround3D &ground) noexcept { impl_->ground = ground; impl_->has_ground = true; }
void Reprojection3D::clear_ground() noexcept { impl_->has_ground = false; }
void Reprojection3D::bridge_next_scene_change() noexcept { impl_->bridge_requested = true; }
const ReprojectionTraceRow3D *Reprojection3D::trace() const noexcept { return impl_->trace.data(); }
size_t Reprojection3D::trace_size() const noexcept { return impl_->trace.size(); }

Camera3DValue Reprojection3D::render_camera(const Camera3DValue &screen_camera, bool lead) const noexcept {
  return impl_->render_camera(screen_camera, lead);
}

void Reprojection3D::set_mode(ReprojectionMode3D mode) {
  auto &self = *impl_;
  self.settings.mode = mode;
  self.overlap_seq = 0;
  if(mode == ReprojectionMode3D::Always) {
    self.draining = false;
    if(self.started) self.set_main_fifo(true);
    return;
  }
  if(mode == ReprojectionMode3D::Off || mode == ReprojectionMode3D::Overlap) {
    self.warping = self.draining = false;
    self.set_main_fifo(false);
    // Scene3D serialises the one render still running, if any, with the next direct render.
    self.drop_pending();
    return;
  }
  // Adaptive keeps the current path until its own thresholds move it.
  self.warping = self.warping || self.draining;
  self.draining = false;
  self.set_main_fifo(self.warping);
  self.switched_ns = monotonic_ns();
}

void Reprojection3D::scene_change_in(uint32_t ms) noexcept {
  auto &self = *impl_;
  // Overlap has at most one render under way, and the next frame shows it.
  if(self.settings.mode == ReprojectionMode3D::Overlap) return;
  if(self.hold.request(ms, self.times.p75(), monotonic_ns(), self.packet.epoch)) self.drop_pending();
}

bool Reprojection3D::begin_frame() {
#if BLIT_SCENE_HAS_THREADS
  auto &self = *impl_;
  if(self.stopped || self.settings.mode == ReprojectionMode3D::Off) return false;
  Error3D error = Error3D::None;
  if(!self.ensure_started(error)) {
    self.report_failure(error);
    return false;
  }
  {
    // The newest render-thread estimate of what a native render of the same work takes; Always
    // mode reads it too, for native_ms() and the seam hold.
    std::lock_guard<std::mutex> lock(self.mutex);
    if(self.native_seq != self.seen_native_seq) {
      self.seen_native_seq = self.native_seq;
      self.times.add(float(self.native_ns) * ms_per_ns * self.settings.adaptive_estimate_scale);
    }
  }
  if(self.settings.mode == ReprojectionMode3D::Always) {
    self.warping = true;
    return true;
  }
  if(self.settings.mode == ReprojectionMode3D::Overlap) return true;
  const uint64_t now = monotonic_ns();
  if(self.draining) {
    // Back to native rendering only at a render boundary, so this thread never waits for the render thread.
    bool idle;
    {
      std::lock_guard<std::mutex> lock(self.mutex);
      idle = !self.executing && self.taken_seq == self.pending_seq;
    }
    if(!idle) return true;
    self.draining = self.warping = false;
    self.set_main_fifo(false);
    self.switched_ns = now;
    self.log_switch("native");
    return false;
  }
  const auto step = reproject_detail::adaptive_step(self.warping, self.times, (now - self.switched_ns) / ns_per_ms,
                                             self.settings.adaptive_on_ms, self.settings.adaptive_off_ms,
                                             self.settings.adaptive_dwell_ms);
  if(step == reproject_detail::AdaptiveStep::Warp) {
    self.warping = true;
    self.set_main_fifo(true);
    self.switched_ns = now;
    self.log_switch("warp");
  } else if(step == reproject_detail::AdaptiveStep::Native) {
    self.draining = true;
    self.drop_pending();
  }
  return self.warping || self.draining;
#else
  return false;
#endif
}

bool Reprojection3D::render(blit::Surface &screen, const Camera3DValue &screen_camera, SceneDynamicFilter3D dynamic,
                            Error3D &error) {
  return !impl_->cannot_warp(screen_camera) && begin_frame() ? frame(screen, screen_camera, dynamic, error) : render_direct(screen, screen_camera, error);
}

bool Reprojection3D::frame(blit::Surface &screen, const Camera3DValue &screen_camera, SceneDynamicFilter3D dynamic,
                           Error3D &error) {
#if BLIT_SCENE_HAS_THREADS
  auto &self = *impl_;
  error = Error3D::None;
  const uint64_t draw_ns = monotonic_ns();
  if(!self.screen_fits(screen)) { error = Error3D::InvalidSurface; return false; }
  if(self.stopped || self.cannot_warp(screen_camera)) return render_direct(screen, screen_camera, error);
  if(!self.ensure_started(error)) return false;
  if(self.settings.mode == ReprojectionMode3D::Overlap) return self.overlap_frame(screen, screen_camera, error);
  const auto camera = self.render_camera(screen_camera, true);
  if(!self.record_source(camera, screen_camera, dynamic, error)) return false;
  const uint64_t recorded_ns = monotonic_ns();

  // The newest completed render; a missing, stale-scene or far-away one is replaced synchronously.
  auto kind = self.draining ? ReprojectionFrameKind3D::WarpDraining : ReprojectionFrameKind3D::Warp;
  bool submitted = false;
  Camera3DValue source_camera;
  {
    std::unique_lock<std::mutex> lock(self.mutex);
    if(self.failure != Error3D::None) self.report_failure(self.failure);
    self.failure = Error3D::None;
    // A native frame kept warm by adaptive mode can be newer than the last thread render.
    if(self.completed_fresh && self.slots[self.completed_slot].record_ns >= self.slots[self.shown_slot].record_ns)
      std::swap(self.shown_slot, self.completed_slot);
    self.completed_fresh = false;
    const Impl::Slot &shown = self.slots[self.shown_slot];
    // Across a map seam the new scene continues the old view: the seam offset is the camera's jump
    // minus its usual motion over this refresh.
    if(self.bridge_requested && shown.valid && shown.epoch != self.packet.epoch && self.last_camera_ns) {
      const float dt = float(draw_ns - self.last_camera_ns) * seconds_per_ns;
      self.bridge_offset = {screen_camera.position.x - self.last_position.x - self.velocity.x * dt,
                            screen_camera.position.y - self.last_position.y - self.velocity.y * dt,
                            screen_camera.position.z - self.last_position.z - self.velocity.z * dt};
      self.bridge_epoch = shown.epoch;
      self.bridging = true;
      // The jump is not motion: keep the velocity estimate (and the render lead) continuous.
      self.last_position = offset(self.last_position, self.bridge_offset);
    }
    self.bridge_requested = false;
    self.hold.update(draw_ns, self.packet.epoch);
    if(self.bridging && shown.epoch != self.bridge_epoch) self.bridging = false;
    source_camera = shown.camera;
    if(self.bridging) {
      source_camera.position = offset(source_camera.position, self.bridge_offset);
      source_camera.target = offset(source_camera.target, self.bridge_offset);
    }
    const float dx = source_camera.position.x - camera.position.x, dy = source_camera.position.y - camera.position.y,
                dz = source_camera.position.z - camera.position.z;
    const float jump = self.settings.jump_distance;
    // Field-of-view changes (zooms) need a fresh frame; 0.01 degrees ignores float noise.
    const bool usable = shown.valid && shown.has_depth && !shown.finished && !shown.weather && (shown.epoch == self.packet.epoch || self.bridging) &&
                        std::fabs(source_camera.fov_degrees - camera.fov_degrees) < 0.01f &&
                        dx * dx + dy * dy + dz * dz < jump * jump;
    if(!usable) {
      kind = ReprojectionFrameKind3D::WarpAfterRender;
      self.bridging = false;
      lock.unlock();
      if(!self.remove_prediction(camera, screen_camera, dynamic, error)) return false;
      lock.lock();
      if(!self.fresh_locked(lock, draw_ns, error)) return false;
      submitted = true;
      source_camera = self.slots[self.shown_slot].camera;
    } else if(self.bridging) kind = ReprojectionFrameKind3D::WarpAcrossSeam;
  }
  const uint64_t acquired_ns = monotonic_ns();
  Impl::Slot &source = self.slots[self.shown_slot];
  self.take_held(source);
  const int rw = self.render_width, rh = self.render_height, sw = self.view_width, sh = self.view_height;
  const reproject_detail::View screen_view = reproject_detail::make_view(screen_camera, sw, sh);
  // With an output scale the warp, its fill and the overlays work on the 3D picture, which is enlarged once at the end.
  reproject_detail::Target target{self.scale > 1 ? self.direct.get() : reinterpret_cast<uint16_t *>(screen.data),
                                  self.keys.get(), sw, sh};
  const reproject_detail::Source image{source.color.get(), source.depth.get(), rw, rh};
  const int ox = (rw - sw) / 2, oy = (rh - sh) / 2;
  uint16_t edge_px = 0;
  uint64_t splatted_ns;
  const bool quality_enabled = self.settings.max_fill_span_px || self.settings.max_missing_fraction > 0;
  reproject_detail::WarpQuality quality;
  uint64_t quality_record_ns = 0, quality_wait_ns = 0;
  if(!submitted) {
    const float age = std::min(float(draw_ns - source.record_ns) * seconds_per_ns, 0.1f);
    self.render_age_s = self.render_age_s > 0 ? self.render_age_s * 0.75f + age * 0.25f : age;
  }
  const auto shown_camera = self.render_camera(screen_camera, false);
  // A turn only needs depth for what is drawn behind something later on.
  const bool needs_depth = !self.overlays.empty() || !self.particles.particle_list().empty() || self.weather.enabled ||
                           detail::warped_sun_visibility3d(source.layers.sky, shown_camera, nullptr) > 0;
  // A camera that has not moved since the render (standing still) needs a crop, not a warp.
  if(same_camera(source_camera, shown_camera)) {
    self.crop(source, target);
    splatted_ns = monotonic_ns();
  } else {
    const reproject_detail::View source_view = reproject_detail::make_view(source_camera, rw, rh);
    const reproject_detail::Map map = reproject_detail::make_map(source_view, rw, rh, screen_view, sw, sh);
    reproject_detail::clear_keys(target);
    const float ex = source_camera.position.x - screen_camera.position.x, ey = source_camera.position.y - screen_camera.position.y,
                ez = source_camera.position.z - screen_camera.position.z;
    // With the eye still, no pixel's place depends on its depth: which pixels are missing is known
    // before any is moved, so a turn past the guard band goes straight to a fresh render.
    const bool turned = ex * ex + ey * ey + ez * ez < 1e-10f;
    const reproject_detail::Map inverse = turned ? reproject_detail::make_map(screen_view, sw, sh, source_view, rw, rh) : map;
    if(turned && quality_enabled) reproject_detail::rotate_coverage(image, inverse, target);
    else if(turned) reproject_detail::rotate_view(image, inverse, target);
    else if(self.settings.block_splat) reproject_detail::splat_blocks(image, map, target);
#if defined(__ARM_NEON)
    else if(reproject_detail::neon_fits(image, target)) reproject_detail::splat_neon(image, map, target);
#endif
    else reproject_detail::splat(image, map, target);
    splatted_ns = monotonic_ns();
    if(self.trace.size() < self.trace.capacity()) {
      // Leading-edge smear: the widest run of holes from any side on three rows and three columns.
      const int rows[3] = {sh / 8, sh / 2, sh * 7 / 8};
      const int columns[3] = {sw / 8, sw / 2, sw * 7 / 8};
      for(const int y : rows) {
        const uint16_t *keys = target.key + size_t(y) * size_t(sw);
        int left = 0, right = 0;
        while(left < sw && !keys[left]) ++left;
        while(right < sw && !keys[sw - 1 - right]) ++right;
        edge_px = uint16_t(std::max({int(edge_px), left, right}));
      }
      for(const int x : columns) {
        const uint16_t *column = target.key + x;
        int top = 0, bottom = 0;
        while(top < sh && !column[size_t(top) * size_t(sw)]) ++top;
        while(bottom < sh && !column[size_t(sh - 1 - bottom) * size_t(sw)]) ++bottom;
        edge_px = uint16_t(std::max({int(edge_px), top, bottom}));
      }
    }
    reproject_detail::Ground ground{self.ground.y, self.ground.min_x, self.ground.max_x, self.ground.min_z,
                                   self.ground.max_z, 0};
    const bool background = self.settings.fill && self.has_ground &&
                            reproject_detail::find_background(image, self.background_hint, ground.background);
    effects::SkyPicture picture;
    if(background && self.packet.environment.sky.enabled) {
      effects::View view;
      if(self.scene.view_sky_picture(self.packet.environment.sky, screen_camera, sw, sh, picture)) ground.picture = &picture;
      else if(view.set(screen_camera, sw, sh)) {
        effects::prepare_sky_rows(self.packet.environment.sky, view, effects::RedBits::Low, self.sky_rows.get());
        ground.sky = self.sky_rows.get();
      }
    }
    const reproject_detail::Edge edge{&screen_view, background ? &ground : nullptr};
    const bool vertical = reproject_detail::vertical_motion(image, map, ox, oy);
    if(quality_enabled) quality = reproject_detail::inspect_warp_quality(target, vertical, edge);
    const bool refresh = !submitted && quality_enabled &&
                         reproject_detail::warp_needs_refresh(quality, uint32_t(sw) * uint32_t(sh), self.settings.max_fill_span_px,
                                                              self.settings.max_missing_fraction);
    if(turned && quality_enabled && !refresh) {
      // A turn's holes all reach the frame's border, where fill has one side and no use for depth.
      if(needs_depth) reproject_detail::rotate_view(image, inverse, target);
      else reproject_detail::rotate_color(image, inverse, target);
    }
    if(refresh) {
      const uint64_t prepare_ns = monotonic_ns();
      if(!self.remove_prediction(camera, screen_camera, dynamic, error)) return false;
      const uint64_t wait_ns = monotonic_ns();
      {
        std::unique_lock<std::mutex> lock(self.mutex);
        if(!self.fresh_locked(lock, draw_ns, error)) return false;
      }
      quality_record_ns = wait_ns - prepare_ns;
      quality_wait_ns = monotonic_ns() - wait_ns;
      self.take_held(self.slots[self.shown_slot]);
      self.crop(self.slots[self.shown_slot], target);
      self.bridging = false;
      submitted = true;
      kind = ReprojectionFrameKind3D::QualityRefresh;
    } else if(self.settings.fill) {
      reproject_detail::fill_holes(target, vertical, edge);
    } else {
      // Holes keep the source pixel at the same screen position.
      for(int y = 0; y < sh; ++y)
        for(int x = 0; x < sw; ++x) {
          const size_t k = size_t(y) * size_t(sw) + size_t(x);
          if(!target.key[k]) target.color[k] = source.color[size_t(y + oy) * size_t(rw) + size_t(x + ox)];
        }
    }
  }
  reproject_detail::paste_held(self.held_color.get(), self.held_depth.get(), rw, self.held_first, self.held_end, ox, oy, target);
  const uint64_t warped_ns = monotonic_ns();
  const Fog3DValue &fog_value = self.packet.environment.fog;
  const bool foggy = fog_value.enabled && !self.overlays.empty();
  const effects::Fog fog = foggy ? effects::make_fog(fog_value, screen_camera.near_plane, effects::RedBits::Low) : effects::Fog{};
  for(const auto &overlay : self.overlays)
    reproject_detail::draw_overlay(overlay, screen_camera, screen_view, target, foggy ? &fog : nullptr);
  // Warp keys are depth + 1.
  self.draw_air(self.particles.particle_list(), self.weather, screen_camera, fog_value, target.color, size_t(sw), target.key, size_t(sw), 1,
                self.held_depth.get() + self.view_origin(), sw, sh);
  // The layers go on once, after the warp; the worker's source must stay without them. The sun is the
  // source's own, but where it shows and what hides it follow the warped picture.
  const auto &sky = self.slots[self.shown_slot].layers.sky;
  const detail::ScreenLayers3D layers{self.packet.post_fx, shown_camera, sky, detail::warped_sun_visibility3d(sky, shown_camera, target.key), {}, {}};
  if(self.scale > 1 ? !self.enlarge(target.color, sw, screen, layers, error)
                    : !self.scene.present_layers(screen, layers, error)) return false;
  const uint64_t overlaid_ns = monotonic_ns();
  // While held, only the one look-ahead render is submitted.
  if(!submitted && !self.draining && (!self.hold.held() || self.hold.lead_ms() > 0)) {
    self.hold.lead_submitted();
    std::lock_guard<std::mutex> lock(self.mutex);
    self.submit_locked(draw_ns);
  }
  self.track_camera(screen_camera, draw_ns);
  self.update_rate(draw_ns);
  if(self.trace.size() < self.trace.capacity()) {
    ReprojectionTraceRow3D row;
    const auto &displayed = self.slots[self.shown_slot];
    row.draw_ns = draw_ns;
    row.source_record_ns = displayed.record_ns;
    row.source_done_ns = displayed.done_ns;
    row.record_us = elapsed_us(draw_ns, recorded_ns) + uint32_t(quality_record_ns / 1000);
    row.wait_us = elapsed_us(recorded_ns, acquired_ns) + uint32_t(quality_wait_ns / 1000);
    row.warp_us = elapsed_us(acquired_ns, splatted_ns);
    row.fill_us = elapsed_us(splatted_ns + quality_record_ns + quality_wait_ns, warped_ns);
    row.overlay_us = elapsed_us(warped_ns, overlaid_ns);
    row.source_seq = uint32_t(displayed.seq);
    row.renders = uint32_t(self.completed_renders());
    row.kind = kind;
    row.edge_px = edge_px;
    row.native_ms = self.times.p75();
    row.missing_pixels = quality.missing_pixels;
    row.fill_span_px = quality.max_fill_span_px;
    self.add_trace(row);
  }
  return true;
#else
  (void)dynamic;
  return render_direct(screen, screen_camera, error);
#endif
}

bool Reprojection3D::render_direct(blit::Surface &screen, const Camera3DValue &screen_camera, Error3D &error) {
  auto &self = *impl_;
  error = Error3D::None;
  const uint64_t draw_ns = monotonic_ns();
  bool adaptive = self.settings.mode == ReprojectionMode3D::Adaptive && !self.stopped && available() &&
                  !self.allocation_failed && !self.cannot_warp(screen_camera);
#if BLIT_SCENE_HAS_THREADS
  // Adaptive needs the render thread ready to take over without a hitch; without its memory it
  // renders directly, like Off.
  if(adaptive && !self.ensure_started(error)) {
    adaptive = false;
    error = Error3D::None;
  }
#endif
  if(self.settings.mode == ReprojectionMode3D::Off) self.release_capture();
  const int rw = self.render_width, rh = self.render_height;
  const auto camera = self.render_camera(screen_camera, false);
  detail::ScreenLayers3D layers;
  uint64_t rendered_ns;
  if(!adaptive) {
    // Scene3D crops or enlarges to a screen-sized surface, and grades the picture, itself.
    if(!self.scene.render_frame(screen, error, &screen_camera, nullptr)) return false;
    rendered_ns = monotonic_ns();
  } else if(self.scale == 1 && rw == screen.bounds.w && rh == screen.bounds.h) {
    if(!self.scene.render_frame(screen, error, &screen_camera, &layers)) return false;
    rendered_ns = monotonic_ns();
    auto *const pixels = reinterpret_cast<uint16_t *>(screen.data);
    self.keep_warm(pixels, screen.row_stride / 2, camera, layers, draw_ns, rendered_ns);
    self.draw_warm_air(pixels, screen.row_stride / 2, camera);
    if(!self.scene.present_layers(screen, layers, error)) return false;
  } else {
    // Adaptive keeps the whole frame, guard band included, warm for the warp.
    if(!self.screen_fits(screen) || !self.direct) {
      error = self.direct ? Error3D::InvalidSurface : Error3D::OutOfMemory;
      return false;
    }
    blit::Surface target(reinterpret_cast<uint8_t *>(self.direct.get()), blit::PixelFormat::RGB565, blit::Size(rw, rh));
    if(!self.scene.render_frame(target, error, &camera, &layers)) return false;
    rendered_ns = monotonic_ns();
    // Before show(), which may finish the frame in place.
    self.keep_warm(self.direct.get(), size_t(rw), camera, layers, draw_ns, rendered_ns);
    self.draw_warm_air(self.direct.get(), size_t(rw), camera);
    if(!self.show(self.direct.get(), screen, layers, error)) return false;
  }
  ++self.direct_renders;
  if(adaptive) self.times.add(float(rendered_ns - draw_ns) * ms_per_ns);
  self.track_camera(screen_camera, draw_ns);
  self.update_rate(rendered_ns);
  if(self.trace.size() < self.trace.capacity()) {
    ReprojectionTraceRow3D row;
    row.draw_ns = draw_ns;
    row.source_record_ns = draw_ns;
    row.source_done_ns = rendered_ns;
    row.record_us = elapsed_us(draw_ns, rendered_ns);
    row.renders = uint32_t(self.direct_renders);
    row.kind = ReprojectionFrameKind3D::Direct;
    row.native_ms = self.times.p75();
    self.add_trace(row);
  }
  return true;
}

void Reprojection3D::stop() {
  auto &self = *impl_;
  if(self.stopped) return;
  self.stopped = true;
  self.warping = self.draining = false;
#if BLIT_SCENE_HAS_THREADS
  if(self.thread.joinable()) {
    {
      std::lock_guard<std::mutex> lock(self.mutex);
      self.stopping = true;
    }
    self.work_cv.notify_all();
    self.thread.join();
  }
#endif
  self.disable_capture();
  self.set_main_fifo(false);
}

bool Reprojection3D::write_trace(const char *path) const {
  FILE *file = std::fopen(path, "w");
  if(!file) return false;
  bool written = std::fprintf(file, "frame,draw_ns,kind,record_us,wait_us,warp_us,fill_us,overlay_us,source_seq,"
                                    "source_record_ns,source_done_ns,renders,edge_px,native_ms,missing_pixels,fill_span_px\n") > 0;
  for(size_t i = 0; i < impl_->trace.size() && written; ++i) {
    const auto &r = impl_->trace[i];
    written = std::fprintf(file, "%zu,%llu,%u,%u,%u,%u,%u,%u,%u,%llu,%llu,%u,%u,%.3f,%u,%u\n", i,
                           static_cast<unsigned long long>(r.draw_ns), unsigned(r.kind), unsigned(r.record_us),
                           unsigned(r.wait_us), unsigned(r.warp_us), unsigned(r.fill_us), unsigned(r.overlay_us),
                           unsigned(r.source_seq), static_cast<unsigned long long>(r.source_record_ns),
                           static_cast<unsigned long long>(r.source_done_ns), unsigned(r.renders), unsigned(r.edge_px),
                           double(r.native_ms), unsigned(r.missing_pixels), unsigned(r.fill_span_px)) > 0;
  }
  return std::fclose(file) == 0 && written;
}
BLIT3D_VARIANT_END
}
