#include <chrono>
#include <cstring>
#include <iostream>
#include <random>
#include "SDL.h"

#ifndef __EMSCRIPTEN__
#include <vector>
#include "graphics/screen_fit.hpp"
#endif

#include "File.hpp"
#include "System.hpp"
#include "FrameStatus.hpp"
#include "Input.hpp"
#include "32blit.hpp"
#include "UserCode.hpp"
#include "JPEG.hpp"
#include "Multiplayer.hpp"

#include "engine/api_private.hpp"

#ifdef BLIT_DEV_BRIDGE
#include "bridge.hpp"
#ifdef BLIT_MEMORY_CAP_MB
#include "MemoryBudget.hpp"
#endif

namespace {
  struct BridgeClock {
    bool active = false;
    uint32_t wall = 0, game = 0;
    unsigned update_us = 0, render_us = 0;
  };

  thread_local BridgeClock bridge_clock;
}
#endif

#if !defined(__EMSCRIPTEN__) || defined(BLIT_DEV_BRIDGE)
namespace {
  unsigned duration_us(std::chrono::steady_clock::time_point begin) {
    using namespace std::chrono;
    return static_cast<unsigned>(duration_cast<microseconds>(steady_clock::now() - begin).count());
  }
}
#endif

namespace {
  uint64_t timestamp_us(std::chrono::steady_clock::time_point time) {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(time.time_since_epoch()).count());
  }
}

extern Input *blit_input;
extern System *blit_system;

// blit audio channels
static blit::AudioChannel channels[CHANNEL_COUNT];

#ifdef __EMSCRIPTEN__
int System::width = System::default_width;
int System::height = System::default_height;
static uint8_t framebuffer[System::default_width * System::default_height * 3];
#else
int System::width = System::default_width;
int System::height = System::default_height;
// Allocate once for the largest accepted screen, regardless of the initial mode.
static std::vector<uint8_t> framebuffer;
#endif
static blit::Pen palette[256];

// blit debug callback
void blit_debug(const char *message) {
	std::cout << message;
#ifdef BLIT_DEV_BRIDGE
	if(bridge_clock.active) sdk::dev_bridge::log(message);
#endif
}

// blit screenmode callback
#ifdef __EMSCRIPTEN__
blit::ScreenMode _mode = blit::ScreenMode::lores;
static blit::ScreenMode requested_mode = blit::ScreenMode::lores;
#else
static blit::Size requested_bounds, rendered_bounds;
#endif
static blit::PixelFormat cur_format = blit::PixelFormat::RGB;
static blit::PixelFormat requested_format = blit::PixelFormat::RGB;

blit::SurfaceInfo cur_surf_info;

static void set_screen_palette(const blit::Pen *colours, int num_cols) {
	memcpy(palette, colours, num_cols * sizeof(blit::Pen));
}

static bool set_screen_mode_format(blit::ScreenMode new_mode, blit::SurfaceTemplate &new_surf_template) {
#ifdef __EMSCRIPTEN__
  new_surf_template.data = framebuffer;
#else
  new_surf_template.data = framebuffer.data();
#endif

  if(new_surf_template.format == (blit::PixelFormat)-1)
    new_surf_template.format = blit::PixelFormat::RGB;

#ifdef __EMSCRIPTEN__
  blit::Size default_bounds(System::width, System::height);

  if(new_surf_template.bounds.empty())
    new_surf_template.bounds = default_bounds;

  switch(new_mode) {
    case blit::ScreenMode::lores:
      new_surf_template.bounds /= 2;
      break;
    case blit::ScreenMode::hires:
    case blit::ScreenMode::hires_palette:
      break;
  }

  if(new_surf_template.bounds != default_bounds && new_surf_template.bounds != default_bounds / 2)
    return false;
#else
  if(new_surf_template.bounds.empty()) {
    new_surf_template.bounds = new_mode == blit::ScreenMode::lores
      ? blit::Size(System::lores_width, System::lores_height)
      : blit::Size(System::default_width, System::default_height);
  }
  if(!blit::screen_size_allowed({System::width, System::height}, new_surf_template.bounds))
    return false;
#endif

  switch(new_surf_template.format) {
    case blit::PixelFormat::RGB:
    case blit::PixelFormat::RGB565:
      new_surf_template.palette = nullptr;
      break;
    case blit::PixelFormat::P:
      new_surf_template.palette = palette;
      break;

    default:
      return false;
  }

#ifdef __EMSCRIPTEN__
  requested_mode = new_mode;
#else
  requested_bounds = new_surf_template.bounds;
#endif
  requested_format = new_surf_template.format;
  cur_surf_info = blit::SurfaceInfo(new_surf_template);

  return true;
}

blit::SurfaceInfo &set_screen_mode(blit::ScreenMode new_mode) {
  blit::SurfaceTemplate temp{nullptr, {0, 0}, new_mode == blit::ScreenMode::hires_palette ? blit::PixelFormat::P : blit::PixelFormat::RGB};

  // The panel may be too small for a default mode; keep the prior surface on rejection.
  set_screen_mode_format(new_mode, temp);

  return cur_surf_info;
}

// blit timer callback
std::chrono::steady_clock::time_point start;
static uint32_t wall_now() {
	auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
	return (uint32_t)elapsed.count();
}

uint32_t now() {
#ifdef BLIT_DEV_BRIDGE
  if(bridge_clock.active) return bridge_clock.game;
#endif
  return wall_now();
}

// blit random callback
#ifdef __MINGW32__
// Windows/MinGW doesn't support a non-deterministic source of randomness, so we fall back upon the age-old time seed once more
// Without this, random_device() will always return the same number and thus our mersenne twister will always produce the same sequence.
std::mt19937 random_generator(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#else
std::random_device random_device;
std::mt19937 random_generator(random_device());
#endif
std::uniform_int_distribution<uint32_t> random_distribution;
uint32_t blit_random() {
	return random_distribution(random_generator);
}


// us timer used by profiler

void enable_us_timer()
{
	// Enable/initialise timer
}

uint32_t get_us_timer()
{
	// get current time in us
	uint64_t ticksPerUs = SDL_GetPerformanceFrequency() / 1000000;
	return SDL_GetPerformanceCounter() / ticksPerUs;
}

uint32_t get_max_us_timer()
{
	// largest us value timer can produce for wrapping
	return UINT32_MAX;
}

/* Added a command line ability to specify a launch_path parameter. */
extern const char *launch_path;
static const char *get_launch_path() {
  return launch_path;
}

static blit::GameMetadata get_metadata() {
  blit::GameMetadata ret;

  ret.title = metadata_title;
  ret.author = metadata_author;
  ret.description = metadata_description;
  ret.version = metadata_version;
  ret.url = metadata_url;
  ret.category = metadata_category;

  return ret;
}

extern Multiplayer *blit_multiplayer;
bool blit_is_multiplayer_connected() {
	return blit_multiplayer->is_connected();
}

void blit_set_multiplayer_enabled(bool enabled) {
	blit_multiplayer->set_enabled(enabled);
}

void blit_send_message(const uint8_t *data, uint16_t length) {
	blit_multiplayer->send_message(data, length);
}

// blit API
static const blit::APIConst blit_api_const {
  blit::api_version_major, blit::api_version_minor,
  channels,

  ::set_screen_mode,
  ::set_screen_palette,

  ::now,
  ::blit_random,
  // exit
  nullptr,
  ::blit_debug,

  ::open_file,
  ::read_file,
  ::write_file,
  ::close_file,
  ::get_file_length,
  ::list_files,
  ::file_exists,
  ::directory_exists,
  ::create_directory,
  ::rename_file,
  ::remove_file,
  ::get_save_path,
  ::is_storage_available,

  ::enable_us_timer,
  ::get_us_timer,
  ::get_max_us_timer,

  blit_decode_jpeg_buffer,
  blit_decode_jpeg_file,

  // launch
  nullptr,
  // erase_game
  nullptr,
  // get_type_handler_metadata
  nullptr,

  ::get_launch_path,

  blit_is_multiplayer_connected,
  blit_set_multiplayer_enabled,
  blit_send_message,

  // flash_to_tmp
  nullptr,
  // tmp_file_closed
  nullptr,

  ::get_metadata,

  ::set_screen_mode_format,

  // i2c_send
  nullptr,
  // i2c_recieve
  nullptr,

  // set_raw_cdc_enabled
  nullptr,
  // cdc_write
  nullptr,
  // cdc_read
  nullptr,

  // list_installed_games
  nullptr,
  // can_launch
  nullptr,

  // get_screen_data
  nullptr,
  // set_framebuffer
  nullptr,

  [](int64_t &unix_seconds) {
    using std::chrono::system_clock;
    unix_seconds = static_cast<int64_t>(system_clock::to_time_t(system_clock::now()));
    return true;
  },
};

static blit::APIData blit_api_data;
static blit::ActionInput current_action_input;

namespace blit {
  const APIConst &api = blit_api_const;
  APIData &api_data = blit_api_data;
  const ActionInput &action_input() { return current_action_input; }
}

// SDL events
const Uint32 System::timer_event = SDL_RegisterEvents(2);
const Uint32 System::loop_event = System::timer_event + 1;

#ifndef __EMSCRIPTEN__
// Thread bouncers
static int system_timer_thread(void *ptr) {
	// Bounce back in to the class.
	System *sys = (System *)ptr;
	return sys->timer_thread();
}

static int system_loop_thread(void *ptr) {
	// Bounce back in to the class.
	System *sys = (System *)ptr;
	return sys->update_thread();
}
#endif

System::System(bool show_fps) : show_fps(show_fps) {
	m_input = SDL_CreateMutex();
	s_timer_wake = SDL_CreateSemaphore(0);
	s_loop_update = SDL_CreateSemaphore(0);
	s_loop_redraw = SDL_CreateSemaphore(0);
	s_loop_ended = SDL_CreateSemaphore(0);
}

System::~System() {
	SDL_DestroyMutex(m_input);
	SDL_DestroySemaphore(s_timer_wake);
	SDL_DestroySemaphore(s_loop_update);
	SDL_DestroySemaphore(s_loop_redraw);
	SDL_DestroySemaphore(s_loop_ended);
}

void System::run() {
#ifdef __EMSCRIPTEN__
	running = true;
#else
  running.store(true, std::memory_order_relaxed);
#endif

	start = std::chrono::steady_clock::now();

#ifndef __EMSCRIPTEN__
	framebuffer.resize(size_t(width) * height * 3);
#endif

  blit::update = [](uint32_t time) {
    blit_system->publish_pointer();
    ::update(time);
  };
	blit::render = ::render;

	setup_base_path();

	blit::set_screen_mode(blit::lores);

#ifdef __EMSCRIPTEN__
	::init();
#else
	t_system_loop = SDL_CreateThread(system_loop_thread, "Loop", (void *)this);
	t_system_timer = SDL_CreateThread(system_timer_thread, "Timer", (void *)this);
#endif
}

#ifndef __EMSCRIPTEN__
int System::timer_thread() {
  using Clock = std::chrono::steady_clock;
  constexpr uint64_t update_interval_us = 10000;
  auto update_deadline = timestamp_us(Clock::now()) + update_interval_us;
  uint64_t signalled_frame_deadline = 0;
  auto last_status = blit::simulator::FrameStatus::normal;
  SDL_Event event = {};
  event.type = timer_event;

  while(running.load(std::memory_order_relaxed)) {
    const auto time = Clock::now();
    const auto now_us = timestamp_us(time);
    const auto frame_deadline = render_deadline_us.load(std::memory_order_relaxed);
    const bool update_due = now_us >= update_deadline;
    const bool frame_due = frame_deadline && frame_deadline <= now_us &&
      frame_deadline != signalled_frame_deadline;
    if(update_due || frame_due) {
      // Coalesce wakeups, not simulation time. blit::tick catches up in 10 ms
      // steps; a pending redraw does not accumulate render events.
      if(!SDL_SemValue(s_loop_update)) SDL_SemPost(s_loop_update);
      if(frame_due) signalled_frame_deadline = frame_deadline;
      if(update_due)
        update_deadline += ((now_us - update_deadline) / update_interval_us + 1) * update_interval_us;
    }

    const auto started = active_work_started_us.load(std::memory_order_relaxed);
    const auto active_us = started && now_us >= started ? now_us - started : 0;
    const auto status = blit::simulator::frame_status(
      completed_frame_work_us.load(std::memory_order_relaxed), active_us,
      frame_budget_us.load(std::memory_order_relaxed));
    if(status != last_status) {
      event.user.code = static_cast<int>(status);
      if(SDL_PushEvent(&event) == 1) last_status = status;
    }

    auto wake_us = update_deadline;
    if(frame_deadline && frame_deadline != signalled_frame_deadline && frame_deadline < wake_us)
      wake_us = frame_deadline;
    const auto before_wait_us = timestamp_us(Clock::now());
    const auto timeout = wake_us > before_wait_us
      ? static_cast<Uint32>((wake_us - before_wait_us + 999) / 1000) : 0;
    const auto result = SDL_SemWaitTimeout(s_timer_wake, timeout);
    if(result != 0 && result != SDL_MUTEX_TIMEDOUT) break;
  }
  return 0;
}

int System::update_thread() {
  // Run the blit user code once every time we are signalled.
  SDL_Event event = {};
  event.type = loop_event;

  active_work_started_us.store(timestamp_us(std::chrono::steady_clock::now()), std::memory_order_relaxed);
  // Run init here because the user can make it hang.
  ::init();
  active_work_started_us.store(0, std::memory_order_relaxed);

#ifdef BLIT_DEV_BRIDGE
  if(sdk::dev_bridge::enabled()) {
    if(!sdk::dev_bridge::after_init()) {
      event.user.code = -1;
      SDL_PushEvent(&event);
      SDL_SemPost(s_loop_ended);
      return 1;
    }
    bridge_clock.wall = wall_now();
    bridge_clock.game = bridge_clock.wall ? bridge_clock.wall : 1;
    bridge_clock.active = true;
    // Prime the fixed-step clock without an update so the first Step runs once.
    active_work_started_us.store(timestamp_us(std::chrono::steady_clock::now()), std::memory_order_relaxed);
    blit::tick(bridge_clock.game);
    active_work_started_us.store(0, std::memory_order_relaxed);
  }
#endif

  while (true) {
    SDL_SemWait(s_loop_update);
    if(!running.load(std::memory_order_relaxed)) break;
    bool rendered = loop();
    if(!running.load(std::memory_order_relaxed)) break;
    if(rendered) {
      // present on main thread if we need to
      if(SDL_PushEvent(&event) == 1) SDL_SemWait(s_loop_redraw);
    }
  }
  SDL_SemPost(s_loop_ended);
  return 0;
}
#endif

bool System::loop() {
  SDL_LockMutex(m_input);
  blit::buttons = shadow_buttons;
  current_action_input = shadow_action_input;
  blit::pointer = shadow_pointer.snapshot(false);
  blit::tilt.x = shadow_tilt[0];
  blit::tilt.y = shadow_tilt[1];
  blit::tilt.z = shadow_tilt[2];
  blit::tilt.normalize();

  blit::joystick.x = shadow_joystick[0];
  blit::joystick.y = shadow_joystick[1];
  SDL_UnlockMutex(m_input);

  bool rendered = false;

  // Updates and bridge polling run on every wake, independently of rendering.
  // Native SDL's legacy 20 ms / 50 Hz render cadence is now the chosen target
  // (60 Hz by default); fixed-step simulation remains 100 Hz.
  auto time_now = wall_now();
#ifdef BLIT_DEV_BRIDGE
  using sdk::dev_bridge::Tick;
  auto tick = Tick::Run;
  if(bridge_clock.active) {
    const uint32_t elapsed = time_now - bridge_clock.wall;
    bridge_clock.wall = time_now;
    sdk::dev_bridge::Info info{metadata_title, blit::screen.bounds.w, blit::screen.bounds.h,
                               static_cast<unsigned>(blit::screen.format),
                               bridge_clock.update_us, bridge_clock.render_us};
#ifdef BLIT_MEMORY_CAP_MB
    info.memory_capped = true;
    info.live_bytes = blit::simulator::live_bytes();
    info.peak_bytes = blit::simulator::peak_bytes();
#endif
    tick = sdk::dev_bridge::poll(info, blit::buttons.state);
    if(tick != Tick::Pause) bridge_clock.game += tick == Tick::Step ? 10 : elapsed;
  }
#endif
#ifdef BLIT_DEV_BRIDGE
  const bool step_frame = bridge_clock.active && tick == Tick::Step;
#else
  const bool step_frame = false;
#endif

#ifdef BLIT_DEV_BRIDGE
  if(!bridge_clock.active || tick != Tick::Pause)
#endif
  {
#ifndef __EMSCRIPTEN__
    const auto update_begin = std::chrono::steady_clock::now();
    active_work_started_us.store(timestamp_us(update_begin), std::memory_order_relaxed);
#endif
    blit::tick(::now());
#ifndef __EMSCRIPTEN__
    const unsigned update_us = duration_us(update_begin);
    active_work_started_us.store(0, std::memory_order_relaxed);
    frame_work_us += update_us;
#ifdef BLIT_DEV_BRIDGE
    if(bridge_clock.active) bridge_clock.update_us = update_us;
#endif
#endif
  }

  const auto frame_time_us = timestamp_us(std::chrono::steady_clock::now());
  render_cadence.configure(frame_time_us, blit::render_rate());
#ifndef __EMSCRIPTEN__
  frame_budget_us.store(render_cadence.period_us(), std::memory_order_relaxed);
#endif
  if(step_frame || render_cadence.due(frame_time_us)) {
#ifndef __EMSCRIPTEN__
    const auto render_begin = std::chrono::steady_clock::now();
    active_work_started_us.store(timestamp_us(render_begin), std::memory_order_relaxed);
#endif
    blit::render(::now());
#ifndef __EMSCRIPTEN__
    const unsigned render_us = duration_us(render_begin);
    active_work_started_us.store(0, std::memory_order_relaxed);
    frame_work_us += render_us;
#ifdef BLIT_DEV_BRIDGE
    if(bridge_clock.active) bridge_clock.render_us = render_us;
#endif
#endif
    if(show_fps) {
      frame_rate.frame(wall_now());
      blit::draw_fps(blit::screen, frame_rate, blit::Point(2, 2));
    }
    render_cadence.advance(frame_time_us, timestamp_us(std::chrono::steady_clock::now()));
#ifdef __EMSCRIPTEN__
    _mode = requested_mode;
#else
    rendered_bounds = requested_bounds;
#endif
    cur_format = requested_format;
    rendered = true;
  }

#ifndef __EMSCRIPTEN__
  // Wake the timer when a new frame deadline replaces the one it already
  // signalled. This also makes targets above 100 Hz independent of update wakes.
  const auto next_frame_us = render_cadence.next_deadline_us();
  if(render_deadline_us.exchange(next_frame_us, std::memory_order_relaxed) != next_frame_us &&
     !SDL_SemValue(s_timer_wake))
    SDL_SemPost(s_timer_wake);
#endif

#ifndef __EMSCRIPTEN__
  // Include update-only ticks since the last frame, not time waiting for SDL or the bridge.
  if(rendered) {
    completed_frame_work_us.store(frame_work_us, std::memory_order_relaxed);
    if(frame_work_us > render_cadence.period_us()) {
      const auto finished = wall_now();
      if(!warned_frame_budget || finished - last_budget_warning_time >= 1000) {
        blit::log(blit::LogLevel::Warning, "update + render took %llu us (over the %llu us frame budget)",
                  static_cast<unsigned long long>(frame_work_us), static_cast<unsigned long long>(render_cadence.period_us()));
        last_budget_warning_time = finished;
        warned_frame_budget = true;
      }
    }
    frame_work_us = 0;
  }
#endif
  blit_input->rumble_controllers(blit::vibration);

  blit_multiplayer->update();

  return rendered;
}

#ifdef __EMSCRIPTEN__
Uint32 System::mode() {
	return _mode;
}
#else
SDL_Rect System::frame_rect() const {
  return {0, 0, rendered_bounds.w, rendered_bounds.h};
}
#endif

Uint32 System::format() {
	return Uint32(cur_format);
}

bool System::update_texture(SDL_Texture *texture) {
#ifdef __EMSCRIPTEN__
  bool is_lores = _mode == blit::ScreenMode::lores;

  SDL_Rect dest_rect{0, 0, is_lores ? width / 2 : width, is_lores ? height / 2 : height};
  auto stride = dest_rect.w * blit::pixel_format_stride[int(cur_format)];

  if(cur_format == blit::PixelFormat::P) {
    uint8_t col_fb[default_width * default_height * 3];

    auto in = framebuffer, out = col_fb;
    auto size = dest_rect.w * dest_rect.h;

    for(int i = 0; i < size; i++) {
      uint8_t index = *(in++);
      (*out++) = palette[index].r;
      (*out++) = palette[index].g;
      (*out++) = palette[index].b;
    }

    return SDL_UpdateTexture(texture, &dest_rect, col_fb, stride * 3) == 0;
  }
  return SDL_UpdateTexture(texture, &dest_rect, framebuffer, stride) == 0;
#else
  const auto area = frame_rect();
  void *pixels;
  int pitch;
  if(SDL_LockTexture(texture, &area, &pixels, &pitch) != 0)
    return false;

  auto out = static_cast<uint8_t *>(pixels);
  const auto *in = framebuffer.data();
  if(cur_format == blit::PixelFormat::P) {
    for(int y = 0; y < area.h; ++y) {
      auto *row = out;
      for(int x = 0; x < area.w; ++x) {
        const auto &colour = palette[*in++];
        *row++ = colour.r;
        *row++ = colour.g;
        *row++ = colour.b;
      }
      out += pitch;
    }
  } else {
    const int stride = area.w * blit::pixel_format_stride[int(cur_format)];
    for(int y = 0; y < area.h; ++y) {
      std::memcpy(out, in, stride);
      in += stride;
      out += pitch;
    }
  }
  SDL_UnlockTexture(texture);
  return true;
#endif
}

void System::notify_redraw() {
	SDL_SemPost(s_loop_redraw);
}

void System::set_joystick(int axis, float value) {
	if (axis < 2) {
		SDL_LockMutex(m_input);
		shadow_joystick[axis] = value;
		SDL_UnlockMutex(m_input);
	}
}

void System::set_tilt(int axis, float value) {
	if (axis < 3) {
		SDL_LockMutex(m_input);
		shadow_tilt[axis] = value;
		SDL_UnlockMutex(m_input);
	}
}

void System::set_pointer(blit::Vec2 position, bool active, bool down) {
  SDL_LockMutex(m_input);
  shadow_pointer.set(position, active, down);
  SDL_UnlockMutex(m_input);
}

void System::publish_pointer() {
  SDL_LockMutex(m_input);
  blit::pointer = shadow_pointer.snapshot(true);
  SDL_UnlockMutex(m_input);
}

void System::set_keyboard_button(SDL_Scancode key, int button, bool state) {
	SDL_LockMutex(m_input);
	if (key > SDL_SCANCODE_UNKNOWN && key < SDL_NUM_SCANCODES) {
		shadow_action_input.keys.set(key, state);
	}
	set_button(button, state);
	SDL_UnlockMutex(m_input);
}

void System::clear_action_keys() {
	SDL_LockMutex(m_input);
	shadow_action_input.keys.reset();
	SDL_UnlockMutex(m_input);
}

void System::set_controller_buttons(uint32_t pad, int button, bool state) {
	SDL_LockMutex(m_input);
	shadow_action_input.pad = pad;
	set_button(button, state);
	SDL_UnlockMutex(m_input);
}

void System::set_button(int button, bool state) {
	if (state) {
		shadow_buttons |= button;
	} else {
		shadow_buttons &= ~button;
	}
}

bool System::stop() {
#ifdef __EMSCRIPTEN__
  running = false;
  // Browser execution has no worker threads to join.
  return true;
#else
  int returnValue;
  running.store(false, std::memory_order_relaxed);

  // make sure the update thread is not waiting for a render to complete
  SDL_SemPost(s_loop_redraw);
  SDL_SemPost(s_loop_update);
  SDL_SemPost(s_timer_wake);

  const bool stopped = SDL_SemWaitTimeout(s_loop_ended, 500) == 0;
  if(!stopped) {
    std::cerr << "User code appears to have frozen. Detaching thread." << std::endl;
    SDL_DetachThread(t_system_loop);
  } else {
    SDL_WaitThread(t_system_loop, &returnValue);
  }

	SDL_SemPost(s_timer_wake);
  SDL_WaitThread(t_system_timer, &returnValue);
  return stopped;
#endif
}
