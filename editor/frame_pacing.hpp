#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace editor {
  /// @brief Milliseconds on the steady clock that frame deadlines use.
  /// @return Time since an arbitrary start.
  inline double frame_clock_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
  }

  /// @brief Deadline of the next requested frame, in frame_clock_ms() time; infinity for none. UI thread only.
  inline double requested_frame_ms = std::numeric_limits<double>::infinity();

  /// @brief Asks the desktop editor to draw again, although no input arrives. UI thread only.
  ///
  /// The editor draws nothing while idle, so code that shows something moving on its own calls this each time it
  /// draws. A hidden panel does not draw, so it stops asking. The earliest request wins.
  /// @param ms Longest time until the next frame; 0 draws at the display's rate.
  inline void request_frame(double ms = 0) { requested_frame_ms = std::min(requested_frame_ms, frame_clock_ms() + ms); }

  /// @brief Time until a looping frame list shows its next frame, for request_frame().
  /// @param frames Frames with a duration_ms member.
  /// @param elapsed Milliseconds since the list started.
  /// @return Milliseconds; infinity when the list never changes.
  template<class Frames> double next_timed_frame_ms(const Frames &frames, uint64_t elapsed) {
    uint64_t total = 0;
    for(const auto &frame : frames) total += frame.duration_ms;
    if(!total || frames.size() < 2) return std::numeric_limits<double>::infinity();
    elapsed %= total;
    for(const auto &frame : frames) {
      if(elapsed < frame.duration_ms) return double(frame.duration_ms - elapsed);
      elapsed -= frame.duration_ms;
    }
    return 0;
  }

  /// @brief Wakes the frame loop from any thread. Editor::tick() then collects the result and reports whether to draw.
  void wake_editor();

  /// @brief Decides when the desktop frame loop draws and how long it may sleep.
  class FramePacer {
  public:
    /// @brief What the loop knows before it waits for events.
    struct State {
      /// The window is neither minimised nor hidden.
      bool visible = true;
      /// The window has keyboard focus. Without it, requested frames come at most every `unfocused_ms`.
      bool focused = true;
      /// A button or key is held, or an item is being dragged: draw every frame.
      bool interacting = false;
      /// A child process is running, so its output pipe must be read.
      bool polling = false;
    };

    /// Frames drawn after every change. ImGui measures new popups hidden on their first frame and selects new tabs on
    /// the next, so one frame alone could leave a half-updated window.
    static constexpr int settle_frames = 2;
    /// Time after input that is drawn at the full rate, for ImGui's modal fades and tab scrolling.
    static constexpr double animate_ms = 300;
    /// Time after input that is drawn every `hover_step_ms`, for tooltips, whose delays are 150 and 400 ms.
    static constexpr double hover_ms = 600;
    static constexpr double hover_step_ms = 50;
    /// Fewest frames drawn after input, however slow they are: a tooltip needs one to notice the delay has passed and
    /// one more to be measured.
    static constexpr int hover_frames = 6;
    /// Shortest time between requested frames while another window has the focus.
    static constexpr double unfocused_ms = 100;
    /// Longest sleep while a child process runs; its pipe holds little, and a full pipe stalls the child.
    static constexpr int poll_ms = 16;
    /// Longest sleep otherwise.
    static constexpr int idle_ms = 1000;

    /// @brief How long the loop may wait for an event.
    /// @param now frame_clock_ms().
    /// @param state Current state.
    /// @return Milliseconds; 0 when a frame is due.
    int wait_ms(double now, const State &state) const {
      return int(std::ceil(std::clamp(due(now, state) - now, 0.0, double(state.polling ? poll_ms : idle_ms))));
    }
    /// @brief Reports whether a frame is due without any new event.
    /// @param now frame_clock_ms().
    /// @param state Current state.
    /// @return True when the loop must draw.
    bool frame_due(double now, const State &state) const { return due(now, state) <= now; }
    /// @brief Call just before drawing: the frame answers every request made so far.
    void begin_frame() { requested_frame_ms = std::numeric_limits<double>::infinity(); }
    /// @brief Call after drawing. A slow action counts as input from its end, so it still gets its follow-up frames.
    /// @param now frame_clock_ms().
    /// @param input The frame handled user input.
    /// @param changed The frame showed an event or a background result.
    void end_frame(double now, bool input, bool changed) {
      drawn_ = now;
      ++frames_;
      if(input) {
        input_ = now;
        frames_ = 0;
      }
      settling_ = input || changed ? settle_frames : std::max(0, settling_ - 1);
    }

  private:
    double due(double now, const State &state) const {
      if(!state.visible) return std::numeric_limits<double>::infinity();
      if(settling_ > 0 || state.interacting || now < input_ + animate_ms) return now;
      const double requested = state.focused ? requested_frame_ms : std::max(requested_frame_ms, drawn_ + unfocused_ms);
      return now < input_ + hover_ms || frames_ < hover_frames ? std::min(requested, drawn_ + hover_step_ms) : requested;
    }

    int settling_ = settle_frames;
    // Frames since the last input.
    int frames_ = 0;
    double drawn_ = 0, input_ = frame_clock_ms();
  };
}
