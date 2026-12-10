#include "dialogue_box.hpp"
#include "graphics/surface.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {
  // Counts lit bytes, to tell whether a page drew anything.
  struct Canvas {
    std::vector<uint8_t> pixels = std::vector<uint8_t>(64 * 16 * 3, 0);
    blit::Surface surface{pixels.data(), blit::PixelFormat::RGB, {64, 16}};
    int lit() const {
      int count = 0;
      for(const auto value : pixels) count += value != 0;
      return count;
    }
  };

  // One line of minimal_font per page.
  const blit::Rect one_line{0, 0, 64, 8};
}

TEST(DialogueBox, LongTextSpansPagesThatAdvanceInOrder) {
  sdk::DialogueBox box;
  ASSERT_TRUE(box.open(one_line, blit::minimal_font, {"first line of text that wraps", "second"}));
  EXPECT_TRUE(box.active());

  int pages = 1;
  while(box.advance() == sdk::DialogueBox::AdvanceResult::next_page) ++pages;
  // The first page wraps onto at least two lines at 64 px, then "second" starts its own page.
  EXPECT_GE(pages, 3);
  EXPECT_FALSE(box.active());
}

TEST(DialogueBox, AdvancingPastTheLastPageFinishesThenReportsInactive) {
  sdk::DialogueBox box;
  ASSERT_TRUE(box.open(one_line, blit::minimal_font, {"one", "two"}));
  EXPECT_EQ(box.advance(), sdk::DialogueBox::AdvanceResult::next_page);
  EXPECT_EQ(box.advance(), sdk::DialogueBox::AdvanceResult::finished);
  EXPECT_FALSE(box.active());
  EXPECT_EQ(box.advance(), sdk::DialogueBox::AdvanceResult::inactive);

  Canvas canvas;
  box.draw(canvas.surface, blit::Pen(255, 255, 255));
  EXPECT_EQ(canvas.lit(), 0);
}

TEST(DialogueBox, InvalidInputLeavesTheOpenDialogue) {
  sdk::DialogueBox box;
  ASSERT_TRUE(box.open(one_line, blit::minimal_font, {"kept"}));
  EXPECT_FALSE(box.open(blit::Rect(0, 0, 64, 2), blit::minimal_font, {"too short"}));
  EXPECT_FALSE(box.open(one_line, blit::minimal_font, std::vector<std::string_view>{}));
  ASSERT_TRUE(box.active());

  Canvas canvas;
  box.draw(canvas.surface, blit::Pen(255, 255, 255));
  EXPECT_GT(canvas.lit(), 0);
  EXPECT_EQ(box.advance(), sdk::DialogueBox::AdvanceResult::finished);
}
