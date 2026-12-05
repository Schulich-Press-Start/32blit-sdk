#include "ui_screen.hpp"

#include "font_asset.hpp"
#include "graphics/surface.hpp"
#include "ui_layout.hpp"
#include "widget_text.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <exception>
#include <utility>

namespace sdk {
  namespace {
    constexpr blit::Pen pen(ui::Rgba color) {
      return {color.r, color.g, color.b, color.a};
    }

  }

  struct UiScreen::State {
    ui::Layout layout;
    FontAsset font;
    std::vector<std::size_t> paint_order;
    std::vector<ui::WrappedText> wrapped;
    std::size_t initial = 0, focus = 0;
    std::size_t pressed = 0;
    bool down = false, cancelled = false;
    int pointer_x=-1, pointer_y=-1;

    std::size_t hit(int x, int y) const {
      const auto none = layout.widgets.size();
      if(x < 0 || y < 0 || x >= layout.width || y >= layout.height) return none;
      for(auto it = paint_order.rbegin(); it != paint_order.rend(); ++it) {
        const auto &widget = layout.widgets[*it];
        if(widget.kind != ui::Kind::Button || x < widget.x || y < widget.y ||
           x >= widget.x + widget.w || y >= widget.y + widget.h) continue;
        // A disabled front button must not expose the button underneath it.
        return ui::is_focusable(layout, widget) ? *it : none;
      }
      return none;
    }

    void step(int dx, int dy) {
      const bool horizontal = dx != 0;
      const bool forward = horizontal ? dx > 0 : dy > 0;
      const auto &current = layout.widgets[focus];
      const int center_x = 2 * current.x + current.w;
      const int center_y = 2 * current.y + current.h;
      const int lane_start = horizontal ? current.y : current.x;
      const int lane_end = lane_start + (horizontal ? current.h : current.w);
      auto best = layout.widgets.size();
      bool best_outside_lane = true;
      int64_t best_distance = 0;
      for(std::size_t i = 0; i < layout.widgets.size(); ++i) {
        const auto &widget = layout.widgets[i];
        if(!ui::is_focusable(layout, widget)) continue;
        const int64_t x = 2 * widget.x + widget.w - center_x;
        const int64_t y = 2 * widget.y + widget.h - center_y;
        const auto along = horizontal ? x : y;
        if(forward ? along <= 0 : along >= 0) continue;

        // Stay in the current row/column if possible, then pick the nearest center.
        const int start = horizontal ? widget.y : widget.x;
        const int end = start + (horizontal ? widget.h : widget.w);
        const bool outside_lane = end <= lane_start || start >= lane_end;
        if(outside_lane && !best_outside_lane) continue;
        const auto distance = x * x + y * y;
        if(best == layout.widgets.size() || outside_lane != best_outside_lane || distance < best_distance) {
          best = i;
          best_outside_lane = outside_lane;
          best_distance = distance;
        }
      }
      if(best != layout.widgets.size()) focus = best;
    }
  };

  UiScreen::UiScreen() = default;
  UiScreen::~UiScreen() = default;

  UiScreen::UiScreen(UiScreen &&) noexcept = default;
  UiScreen &UiScreen::operator=(UiScreen &&) noexcept = default;

  bool UiScreen::load(const std::string &path, const std::filesystem::path &project_root) {
    const auto fail = [&](const char *reason) {
      std::fprintf(stderr, "%s: %s\n", path.empty() ? "<empty UI layout path>" : path.c_str(), reason);
      return false;
    };
    try {
      if(path.empty() || path.find('\0') != path.npos) return fail("Invalid UI layout path.");
      const auto file = std::filesystem::u8path(path);
      std::error_code ec;
      if(!std::filesystem::is_regular_file(file, ec)) return fail("UI layout is missing or is not a regular file.");
      std::ifstream input(file, std::ios::binary);
      if(!input) return fail("Cannot open UI layout.");
      const auto json = nlohmann::json::parse(input, nullptr, false);
      if(input.bad()) return fail("Cannot read UI layout.");
      if(json.is_discarded()) return fail("Invalid UI layout JSON.");
      std::string error;
      if(!load(json, project_root, &error)) return fail(error.c_str());
      return true;
    } catch(const std::exception &error) {
      return fail(error.what());
    }
  }

  bool UiScreen::load(const nlohmann::json &json, const std::filesystem::path &project_root,
                      std::string *error) {
    const auto fail = [&](const std::string &reason) {
      if(error) *error = reason;
      return false;
    };
    try {
      auto prepared = std::make_unique<State>();
      if(const auto reason = ui::read_layout(json, prepared->layout)) return fail(reason);
      if(!prepared->layout.font.empty()) {
        std::string reason;
        if(!prepared->font.load_project(project_root, prepared->layout.font, &reason))
          return fail(prepared->layout.font + ": " + reason);
      }
      prepared->paint_order = ui::paint_order(prepared->layout);
      prepared->initial = ui::initial_focus_index(prepared->layout);
      prepared->focus = prepared->initial;
      prepared->pressed = prepared->layout.widgets.size();
      prepared->wrapped.reserve(prepared->layout.widgets.size());
      for(const auto &widget : prepared->layout.widgets)
        prepared->wrapped.push_back(ui::prepare_wrapped_text(widget, prepared->font.font()));
      state_ = std::move(prepared);
      if(error) error->clear();
      return true;
    } catch(const std::exception &exception) {
      return fail(exception.what());
    }
  }

  uint16_t UiScreen::canvas_width() const { return state_ ? uint16_t(state_->layout.width) : 0; }
  uint16_t UiScreen::canvas_height() const { return state_ ? uint16_t(state_->layout.height) : 0; }

  void UiScreen::reset_focus() {
    if(!state_) return;
    state_->focus = state_->initial;
    state_->pressed = state_->layout.widgets.size();
    state_->down = state_->cancelled = false;
  }

  std::string_view UiScreen::focused_id() const {
    if(!state_ || state_->focus == state_->layout.widgets.size()) return {};
    return state_->layout.widgets[state_->focus].id;
  }

  std::string_view UiScreen::update(int dx, int dy, bool accept) {
    return navigate(dx, dy, accept).activated;
  }

  UiPointerResult UiScreen::navigate(int dx, int dy, bool accept) {
    if(!state_ || state_->focus == state_->layout.widgets.size()) return {};
    const auto before = state_->focus;
    if(dx || dy) state_->step(dx, dy);
    if(dx || dy || accept) state_->cancelled = true;
    return {accept ? std::string_view(state_->layout.widgets[state_->focus].id) : std::string_view{},
            before != state_->focus, state_->down && state_->pressed != state_->layout.widgets.size()};
  }

  UiPointerResult UiScreen::pointer(int x, int y, bool down) {
    if(!state_) return {};
    const auto none = state_->layout.widgets.size();
    const auto hit = state_->hit(x, y);
    const auto before = state_->focus;
    const bool held_capture = state_->down && state_->pressed != none;
    UiPointerResult result;
    if(down && !state_->down) {
      state_->pressed = hit;
      state_->cancelled = false;
    } else if(held_capture && hit != state_->pressed) {
      state_->cancelled = true;
    }
    if(!down && held_capture && !state_->cancelled && hit == state_->pressed)
      result.activated = state_->layout.widgets[state_->pressed].id;
    const bool moved=x!=state_->pointer_x || y!=state_->pointer_y;
    if(hit != none && (moved || (down && !state_->down))) state_->focus = hit;
    state_->pointer_x=x;state_->pointer_y=y;
    result.changed = before != state_->focus;
    result.captured = held_capture || (down && state_->pressed != none);
    state_->down = down;
    if(!down) state_->pressed = none;
    return result;
  }

  void UiScreen::draw(blit::Surface &surface) const {
    if(!state_ || !surface.data || surface.bounds.empty()) return;
    const auto &layout = state_->layout;
    const auto font = state_->font.font();
    const blit::Rect canvas{(surface.bounds.w - layout.width) / 2, (surface.bounds.h - layout.height) / 2,
                            layout.width, layout.height};
    const auto clip = surface.clip;
    const auto pen_before = surface.pen;
    const auto visible = canvas.intersection({0, 0, surface.bounds.w, surface.bounds.h}).intersection(clip);
    if(visible.empty()) return;
    surface.clip = visible;
    for(const auto i : state_->paint_order) {
      const auto &widget = layout.widgets[i];
      const blit::Rect box{canvas.x + widget.x, canvas.y + widget.y, widget.w, widget.h};
      if(visible.intersection(box).empty()) continue;
      const auto style = ui::widget_style(widget, i == state_->focus);
      ui::draw_widget_box(box.w, box.h, style, [&](int x, int y, int w, int h, ui::Rgba color) {
        surface.pen = pen(color);
        surface.rectangle({box.x + x, box.y + y, w, h});
      });
      if(!style.text.a || widget.kind == ui::Kind::Panel || widget.text.empty()) continue;

      auto text_box = box;
      auto alignment = blit::TextAlign::top_left;
      if(widget.kind == ui::Kind::Button) {
        constexpr int inset = ui::button_text_inset;
        text_box = {box.x + inset, box.y + inset, box.w - 2 * inset, box.h - 2 * inset};
        alignment = blit::TextAlign::center_center;
        if(text_box.empty()) continue;
      }
      const auto text_clip = visible.intersection(text_box);
      if(text_clip.empty()) continue;
      surface.clip = text_clip;
      surface.pen = pen(style.text);
      surface.text(widget.wrap ? state_->wrapped[i].text : widget.text, font, text_box, true, alignment);
      surface.clip = visible;
    }
    surface.clip = clip;
    surface.pen = pen_before;
  }
}
