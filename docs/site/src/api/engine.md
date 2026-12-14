---
title: Engine
order: 10
summary: The game loop entry points, time, timers, tweens, buttons and pointer, files, saves, logging and frame timing.
---

The engine module is the core of every game. Include `32blit.hpp` to get all of it (and the graphics, audio and math modules). Everything here is in the `blit` namespace.

## The game loop

A game defines three global functions. The engine calls them; the game never calls them itself.

| Function | Called | Use it for |
| --- | --- | --- |
| `void init()` | Once, before the first update | Choosing the screen mode, loading assets, setting up state |
| `void update(uint32_t time)` | Every 10 ms of game time ([[update_interval_ms]]) | Input, movement, game rules |
| `void render(uint32_t time)` | Once per displayed frame (60 times a second by default) | Drawing to [[blit::screen]] |

The `time` argument is a timestamp in milliseconds, not a delta. Because updates run at a fixed rate, a speed in pixels per second becomes a step per update by multiplying with `update_interval_ms / 1000.0f`. The [game loop page](../start/game-loop.md) explains the timing in detail.

```cpp
float player_x = 80.0f;

void init() {
  blit::set_screen_mode(blit::ScreenMode::hires);
}

void update(uint32_t time) {
  const float speed = 60.0f; // pixels per second
  const float step_seconds = blit::update_interval_ms / 1000.0f;
  player_x = player_x + blit::held_dpad().x * speed * step_seconds;
}

void render(uint32_t time) {
  blit::screen.pen = blit::Pen(0, 0, 0);
  blit::screen.clear();
  blit::screen.pen = blit::Pen(255, 255, 255);
  blit::screen.rectangle(blit::Rect(int(player_x), 100, 8, 8));
}
```

[[set_screen_mode]] picks the framebuffer size: `lores` is 160x120 and `hires` is 320x240 unless you pass another size. Desktop builds accept other sizes up to the window's panel size; the 32blit handheld supports only the two defaults.

## Time

| Call | Returns |
| --- | --- |
| [[now]] | Milliseconds since the game started. Use it for elapsed time. |
| [[now_us]] and [[us_diff]] | A wrapping microsecond counter for short measurements. |
| [[get_wall_clock]] | Calendar time in Unix seconds. Only the desktop port provides it; always check the result. |
| [[random]] | A 32-bit random number. Not repeatable between runs. |

All millisecond clocks wrap after about 49 days. Compare two times by unsigned subtraction (`now - started`), never with `<` on the raw values.

### Timed phases

[[PhaseTimer]] is the simplest way to time a phase such as "show this message for two seconds". It has no callbacks: start it with the current time and ask whether enough time has passed. It lives in its own header, which `32blit.hpp` does not include.

```cpp
#include "engine/phase_timer.hpp"

blit::PhaseTimer message_timer;
bool showing_message = false;

void show_message(uint32_t time) {
  showing_message = true;
  message_timer.start(time);
}

void update_message(uint32_t time) {
  if (showing_message && message_timer.after(2000, time)) {
    showing_message = false;
  }
}
```

### Timers and tweens

[[Timer]] calls a function every `duration` milliseconds. [[Tween]] moves a value between two numbers over time with an easing function such as [[tween_linear]]. Both register themselves with the engine when started, so they must live at a fixed address (a global or a member of a long-lived object) until destroyed. The engine advances them with [[now]], before each batch of updates.

```cpp
blit::Timer blink_timer;
bool cursor_visible = true;

void toggle_cursor(blit::Timer &timer) {
  cursor_visible = !cursor_visible;
}

void start_blinking() {
  blink_timer.init(toggle_cursor, 500, -1);
  blink_timer.start();
}
```

```cpp
blit::Tween slide_in;

void start_slide() {
  // From x = -64 to x = 16 over 400 ms, once.
  slide_in.init(blit::tween_linear, -64.0f, 16.0f, 400, 1);
  slide_in.start();
}

int panel_x() {
  return int(slide_in.value);
}
```

> Note: When a tween's last loop ends, `value` keeps the result for the first time at or past the end, which can overshoot `to` slightly. Clamp the value if that matters. [[tween_ease_in_quad]] starts slowly and speeds up; [[tween_ease_out_quad]] starts fast and slows down.

## Input

[[buttons]] holds the button state for the current update. `buttons.state` is what is held now; `buttons.pressed` and `buttons.released` are the changes since the previous update. The helper functions read the same data:

| Call | Use it for |
| --- | --- |
| [[button_held]] | Held input, such as moving while a direction is down |
| [[button_just_pressed]] | One-shot actions, such as jumping or opening a menu |
| [[held_dpad]], [[pressed_dpad]] | The D-pad as an x and y axis from -1 to 1 |
| [[held_direction]] | The D-pad as one [[Direction]], for four-way movement |
| [[wrap_choice]] | Moving a menu cursor that wraps at both ends |

```cpp
int menu_choice = 0;
const int menu_size = 3;

void update_menu() {
  menu_choice = blit::wrap_choice(menu_choice, blit::pressed_dpad().y, menu_size);
  if (blit::button_just_pressed(blit::Button::A)) {
    blit::log("chose item %d", menu_choice);
  }
}
```

The mouse or touch pointer is in [[pointer]], in framebuffer pixels. Analog inputs are [[joystick]] and [[tilt]]. Ports without that hardware leave them at zero.

For games that let players remap controls, use named input actions from the World module instead of reading buttons directly: see [Input actions](../start/input-actions.md) and [[sdk::InputActions]].

## Files

[[File]] reads and writes files relative to the game's data root: the SD card on 32blit hardware, and the folder the game runs from on desktop. Free functions such as [[list_files]], [[file_exists]] and [[create_directory]] work on the same root.

```cpp
#include <vector>

bool read_whole_file(const std::string &path, std::vector<char> &data) {
  blit::File file(path);
  if (!file.is_open()) {
    return false;
  }
  data.resize(file.get_length());
  int32_t bytes_read = file.read(0, file.get_length(), data.data());
  return bytes_read == int32_t(data.size());
}
```

## Saves

[[read_save]] and [[write_save]] store a block of bytes in a numbered slot in the game's save folder. The template versions store a plain struct directly. Keep save structs free of pointers, and add a version field so you can recognise old saves.

```cpp
struct SaveData {
  uint32_t version;
  uint32_t best_score;
};

SaveData save_data;

void load_progress() {
  bool loaded = blit::read_save(save_data);
  if (!loaded || save_data.version != 1) {
    save_data.version = 1;
    save_data.best_score = 0;
  }
}

void store_progress() {
  blit::write_save(save_data);
}
```

Editor projects can use the higher-level progress store in the Game scene module. See [Saving progress](../start/saving.md).

## Logging

[[log]] writes one printf-style line to the game log on every target, adding the newline itself. Pass a [[LogLevel]] first to mark warnings and errors; the editor's Build / Game Log shows them in yellow and red. A line keeps at most 254 characters including the level prefix. See [Logging](../start/logging.md).

```cpp
void report_health(int health) {
  if (health < 10) {
    blit::log(blit::LogLevel::Warning, "low health %d", health);
  } else {
    blit::log("health %d", health);
  }
}
```

## Frame timing

Rendering runs independently of the fixed updates. [[set_render_rate]] chooses the target render rate (1 to 240 frames per second, 60 by default) and [[render_rate]] reads it back. The rate is a target: the port renders less often when the work or the display cannot keep up.

[[FrameRateCounter]] measures the rate actually achieved and [[draw_fps]] shows it as a small overlay. [[fixed_update_alpha]] (in `engine/update_hooks.hpp`, which `32blit.hpp` does not include) tells you how far a render time is into the next update interval, for smoothing motion between updates. See [Frame pacing and render settings](../start/frame-pacing.md).

```cpp
blit::FrameRateCounter frame_counter;

void draw_frame_rate() {
  frame_counter.frame(blit::now());
  blit::draw_fps(blit::screen, frame_counter, blit::Point(2, 2));
}
```

## Other services

- [[Menu]] is a simple scrolling menu driven by the D-pad and A. Derive from it and override `item_activated`.
- [[enable_multiplayer]], [[send_message]] and [[message_received]] link two game instances (a USB link on 32blit, a network connection on desktop with `--connect` or `--listen`).
- [[Profiler]] and [[ProfilerProbe]] time sections of code and draw an overlay.
- [[get_metadata]] returns the game's title, author and version as set in its CMake file.

> Note: A [[Profiler]] owns the probes it creates. [[Profiler::remove_probe]] detaches and frees one probe, and the profiler frees the rest when it is destroyed. [[ProfilerProbe::clear]] works on any probe, with or without a running average.
