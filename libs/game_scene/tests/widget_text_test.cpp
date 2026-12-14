#include "widget_text.hpp"

#include <gtest/gtest.h>

namespace {
  // Fixed-width font: no per-glyph width table, every glyph advances char_w.
  const uint8_t fixed_glyphs[1] = {0};
  const blit::Font fixed_font(fixed_glyphs, nullptr, 5, 8);

  sdk::ui::Widget label(const char *text, int w, int h) {
    sdk::ui::Widget widget;
    widget.kind = sdk::ui::Kind::Label;
    widget.text = text;
    widget.w = w;
    widget.h = h;
    widget.wrap = true;
    return widget;
  }
}

TEST(WidgetText, FixedWidthFontWrapsAtWholeGlyphAdvances) {
  // 12 px fits two 5 px glyphs per line; the word break wins over splitting "cde".
  const auto wrapped = sdk::ui::prepare_wrapped_text(label("ab cde", 12, 40), fixed_font);
  EXPECT_EQ(wrapped.text, "ab\ncd\ne");
  EXPECT_FALSE(wrapped.overflows);
}

TEST(WidgetText, FixedWidthGlyphWiderThanWidgetOverflows) {
  const auto wrapped = sdk::ui::prepare_wrapped_text(label("a", 4, 40), fixed_font);
  EXPECT_TRUE(wrapped.overflows);
}
