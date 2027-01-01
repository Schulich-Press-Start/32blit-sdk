#define SDL_MAIN_HANDLED
#include "../bridge_client.hpp"
#include "../file_watcher.hpp"
#include "../frame_pacing.hpp"
#include "check.hpp"

#include <SDL.h>

#include <fstream>
#include <thread>
#include <vector>

namespace {
  using editor::FramePacer;

  // Runs the desktop loop's waiting and drawing decisions against the real SDL event queue, counting frames.
  int frames_drawn(FramePacer &pacer, double ms, const FramePacer::State &state = {}) {
    int frames = 0;
    for(const double end = editor::frame_clock_ms() + ms; editor::frame_clock_ms() < end;) {
      const int wait = std::min(pacer.wait_ms(editor::frame_clock_ms(), state), int(end - editor::frame_clock_ms()) + 1);
      SDL_Event event;
      bool changed = false;
      for(bool pending = SDL_WaitEventTimeout(&event, wait); pending; pending = SDL_PollEvent(&event)) changed |= event.type >= SDL_USEREVENT;
      if(!changed && !pacer.frame_due(editor::frame_clock_ms(), state)) continue;
      pacer.begin_frame();
      pacer.end_frame(editor::frame_clock_ms(), false, changed);
      ++frames;
      SDL_Delay(1);
    }
    return frames;
  }

  // Draws until the start-up frames are over.
  void become_idle(FramePacer &pacer) { frames_drawn(pacer, FramePacer::hover_ms + 50); }

  bool woken(int ms) {
    SDL_Event event;
    return SDL_WaitEventTimeout(&event, ms) && event.type >= SDL_USEREVENT;
  }

  void idle_editor_draws_nothing_until_woken() {
    FramePacer pacer;
    become_idle(pacer);
    CHECK(frames_drawn(pacer, 300) == 0);
    std::thread worker([] {
      SDL_Delay(50);
      editor::wake_editor();
    });
    const int frames = frames_drawn(pacer, 300);
    worker.join();
    CHECK(frames == 1 + FramePacer::settle_frames);
    CHECK(frames_drawn(pacer, 200) == 0);
  }

  void requested_frame_is_drawn_once_at_its_time() {
    FramePacer pacer;
    become_idle(pacer);
    editor::request_frame(80);
    CHECK(frames_drawn(pacer, 40) == 0);
    CHECK(frames_drawn(pacer, 200) == 1);
  }

  void earliest_request_wins() {
    FramePacer pacer;
    pacer.begin_frame();
    editor::request_frame(500);
    editor::request_frame(20);
    editor::request_frame(900);
    CHECK(editor::requested_frame_ms <= editor::frame_clock_ms() + 20);
    pacer.begin_frame();
  }

  void hidden_window_sleeps_but_still_reads_a_running_process() {
    FramePacer pacer;
    editor::request_frame();
    FramePacer::State state;
    state.visible = false;
    const double now = editor::frame_clock_ms();
    CHECK(!pacer.frame_due(now, state));
    CHECK(pacer.wait_ms(now, state) == FramePacer::idle_ms);
    state.polling = true;
    CHECK(pacer.wait_ms(now, state) == FramePacer::poll_ms);
    pacer.begin_frame();
  }

  void unfocused_window_slows_animation_but_not_changes() {
    FramePacer pacer;
    become_idle(pacer);
    FramePacer::State state;
    const double now = editor::frame_clock_ms();
    pacer.end_frame(now, false, false);
    editor::request_frame();
    CHECK(pacer.frame_due(editor::frame_clock_ms(), state));
    state.focused = false;
    CHECK(!pacer.frame_due(now + FramePacer::unfocused_ms - 1, state));
    CHECK(pacer.frame_due(now + FramePacer::unfocused_ms, state));
    pacer.end_frame(now, false, true);
    CHECK(pacer.frame_due(now, state));
    pacer.begin_frame();
  }

  void frames_follow_input_until_tooltips_have_shown() {
    FramePacer pacer;
    become_idle(pacer);
    const double now = editor::frame_clock_ms();
    pacer.end_frame(now, true, true);
    for(int i = 0; i < FramePacer::hover_frames; ++i) pacer.end_frame(now, false, false);
    CHECK(pacer.frame_due(now + FramePacer::animate_ms - 1, {}));
    pacer.end_frame(now + 500, false, false);
    CHECK(!pacer.frame_due(now + 501, {}));
    CHECK(pacer.frame_due(now + 500 + FramePacer::hover_step_ms, {}));
    CHECK(!pacer.frame_due(now + FramePacer::hover_ms, {}));
  }

  void slow_frames_do_not_cut_the_tooltip_short() {
    FramePacer pacer;
    become_idle(pacer);
    double now = editor::frame_clock_ms();
    pacer.end_frame(now, true, true);
    int frames = 0;
    for(const double end = now + 10000; now < end; now += 50) {
      if(!pacer.frame_due(now, {})) continue;
      now += 300;
      pacer.end_frame(now, false, false);
      ++frames;
    }
    CHECK(frames == FramePacer::hover_frames);
  }

  void looping_frames_report_the_time_to_the_next_one() {
    struct Frame { uint32_t duration_ms; };
    const std::vector<Frame> frames{{100}, {50}};
    CHECK(editor::next_timed_frame_ms(frames, 0) == 100);
    CHECK(editor::next_timed_frame_ms(frames, 120) == 30);
    CHECK(editor::next_timed_frame_ms(frames, 150) == 100);
    CHECK(std::isinf(editor::next_timed_frame_ms(std::vector<Frame>{{100}}, 0)));
  }

  void bridge_reply_wakes_the_editor() {
    editor::BridgeClient client(editor::wake_editor);
    CHECK(client.submit({editor::Operation::Disconnect}));
    CHECK(woken(2000));
    CHECK(client.take_reply().has_value());
  }

#ifdef _WIN32
  void changed_project_file_wakes_the_editor() {
    editor::test::TemporaryFolder folder;
    std::filesystem::create_directories(folder.root / "assets/sub");
    std::filesystem::create_directories(folder.root / "build-windows");
    const editor::FileWatcher watcher(folder.root, editor::wake_editor);
    const auto before = editor::project_files_changed.load();
    std::ofstream(folder.root / "build-windows/game.obj") << 1;
    std::ofstream(folder.root / ".editor-layout.json") << 1;
    CHECK(!woken(300));
    CHECK(editor::project_files_changed == before);
    std::ofstream(folder.root / "assets/sub/hero.sprite.json") << 1;
    CHECK(woken(2000));
    CHECK(editor::project_files_changed > before);
    CHECK(editor::project_files_listed > 0);
  }

  // Rescanning the project for every write would be costly: a running game may save its log or progress constantly.
  void rewritten_file_does_not_change_the_file_list() {
    editor::test::TemporaryFolder folder;
    std::ofstream(folder.root / "save.json") << 1;
    const editor::FileWatcher watcher(folder.root, editor::wake_editor);
    const auto listed = editor::project_files_listed.load(), changed = editor::project_files_changed.load();
    std::ofstream(folder.root / "save.json") << 22;
    while(editor::project_files_changed == changed) CHECK(woken(2000));
    CHECK(editor::project_files_listed == listed);
    std::filesystem::rename(folder.root / "save.json", folder.root / "other.json");
    while(editor::project_files_listed == listed) CHECK(woken(2000));
  }
#endif
}

int main() {
  SDL_SetMainReady();
  SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
  CHECK(SDL_Init(SDL_INIT_VIDEO) == 0);
  idle_editor_draws_nothing_until_woken();
  requested_frame_is_drawn_once_at_its_time();
  earliest_request_wins();
  hidden_window_sleeps_but_still_reads_a_running_process();
  unfocused_window_slows_animation_but_not_changes();
  frames_follow_input_until_tooltips_have_shown();
  slow_frames_do_not_cut_the_tooltip_short();
  looping_frames_report_the_time_to_the_next_one();
  bridge_reply_wakes_the_editor();
#ifdef _WIN32
  changed_project_file_wakes_the_editor();
  rewritten_file_does_not_change_the_file_list();
#endif
  SDL_Quit();
}
