#include "reproject_3d.hpp"
#include "../../tests/support/allocation_guard.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>

namespace quality_detail = sdk::reproject_detail;

namespace {
  // The shared guard replaces global new; leave unrelated threaded tests and GoogleTest uncounted.
  struct DisableAllocationCounting {
    DisableAllocationCounting() { test_support::counting_allocations = false; }
  } disable_allocation_counting;

  struct QualityImage {
    static constexpr int width = 16, height = 12;
    std::array<uint16_t, width * height> color{}, keys{};

    QualityImage() {
      keys.fill(100);
      for(size_t i = 0; i < color.size(); ++i) color[i] = uint16_t(i + 1);
    }

    quality_detail::Target target() { return {color.data(), keys.data(), width, height}; }

    void hole(int x, int y, int w, int h) {
      for(int row = y; row < y + h; ++row)
        std::fill_n(keys.data() + row * width + x, w, uint16_t(0));
    }
  };

  // A down-looking camera with every ray outside this distant ground rectangle.
  const quality_detail::View outside_view{{0, 1, 0}, {1, 0, 0}, {0, 0, -1}, {0, -1, 0}, 1, 1, 0.1f};
  const quality_detail::Ground distant_ground{0, 100, 101, 100, 101, 0x1234};
  const quality_detail::Edge known_background{&outside_view, &distant_ground};

  void expect_quality(const quality_detail::WarpQuality &quality, uint32_t missing, uint16_t span) {
    EXPECT_EQ(quality.missing_pixels, missing);
    EXPECT_EQ(quality.max_fill_span_px, span);
  }
}

TEST(ReprojectionQuality, BroadHorizontalAndVerticalHolesRejectAlongEitherPrimaryDirection) {
  for(bool vertical : {false, true}) {
    QualityImage image;
    image.hole(4, 3, 7, 6);
    const auto quality = quality_detail::inspect_warp_quality(image.target(), vertical);
    expect_quality(quality, 42, vertical ? 6 : 7);
    EXPECT_TRUE(quality_detail::warp_needs_refresh(quality, QualityImage::width * QualityImage::height, 4, 0.02f));
  }
}

TEST(ReprojectionQuality, BroadDiagonalHolesRejectAlongEitherPrimaryDirection) {
  for(bool vertical : {false, true}) {
    QualityImage image;
    for(int y = 2; y < 10; ++y) image.hole(y - 1, y, 6, 1);
    const auto quality = quality_detail::inspect_warp_quality(image.target(), vertical);
    // At the two tips, a single-row hole has both vertical neighbours and is safely bridged.
    EXPECT_EQ(quality.missing_pixels, vertical ? 48u : 46u);
    EXPECT_EQ(quality.max_fill_span_px, 6);
    EXPECT_TRUE(quality_detail::warp_needs_refresh(quality, QualityImage::width * QualityImage::height, 4, 0.02f));
  }
}

TEST(ReprojectionQuality, SpanFollowsThePrimaryFillDirectionAndCountsEachHoleOnce) {
  QualityImage image;
  image.hole(4, 4, 6, 2);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), false), 12, 6);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), true), 12, 2);
}

TEST(ReprojectionQuality, OnePixelCracksWithBothCrossNeighboursAreSafe) {
  QualityImage row;
  row.hole(2, 5, 12, 1);
  expect_quality(quality_detail::inspect_warp_quality(row.target(), false), 0, 0);
  row.hole(0, 5, QualityImage::width, 1);
  expect_quality(quality_detail::inspect_warp_quality(row.target(), false), 0, 0);
  QualityImage column;
  column.hole(7, 0, 1, QualityImage::height);
  expect_quality(quality_detail::inspect_warp_quality(column.target(), true), 0, 0);
}

TEST(ReprojectionQuality, CracksNeedBothCrossNeighboursAndSafePixelsBreakTheSpan) {
  QualityImage image;
  image.hole(2, 5, 12, 1);
  image.hole(2, 4, 4, 1);
  image.hole(9, 6, 5, 1);
  // Four unsafe pixels, three safely bridged pixels, then five unsafe pixels on the centre row.
  expect_quality(quality_detail::inspect_warp_quality(image.target(), false), 18, 5);
  QualityImage edge;
  edge.hole(2, 0, 12, 1);
  expect_quality(quality_detail::inspect_warp_quality(edge.target(), false), 12, 12);
}

TEST(ReprojectionQuality, KnownOutsideGroundEdgeRunsAreBackground) {
  for(bool vertical : {false, true}) {
    for(bool far_edge : {false, true}) {
      QualityImage image;
      if(vertical) image.hole(0, far_edge ? 8 : 0, QualityImage::width, 4);
      else image.hole(far_edge ? 10 : 0, 0, 6, QualityImage::height);
      expect_quality(quality_detail::inspect_warp_quality(image.target(), vertical, known_background), 0, 0);
    }
  }
}

TEST(ReprojectionQuality, UnknownOrInsideGroundEdgesRemainUnreliable) {
  QualityImage image;
  image.hole(0, 0, 6, QualityImage::height);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), false), 72, 6);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), false, {&outside_view, nullptr}), 72, 6);
  const quality_detail::Ground covering_ground{0, -10, 10, -10, 10, 0};
  expect_quality(quality_detail::inspect_warp_quality(image.target(), false, {&outside_view, &covering_ground}), 72, 6);
}

TEST(ReprojectionQuality, InteriorOcclusionBeyondGroundIsNotMistakenForBackground) {
  QualityImage image;
  image.hole(4, 3, 7, 6);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), false, known_background), 42, 7);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), true, known_background), 42, 6);
}

TEST(ReprojectionQuality, EmptyRowsUseTheSecondaryFillEdgesRatherThanInventingBackground) {
  QualityImage image;
  image.hole(0, 4, QualityImage::width, 2);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), false, known_background), 32, 16);
  QualityImage top;
  top.hole(0, 0, QualityImage::width, 2);
  expect_quality(quality_detail::inspect_warp_quality(top.target(), false, known_background), 0, 0);
  QualityImage bottom;
  bottom.hole(0, 10, QualityImage::width, 2);
  expect_quality(quality_detail::inspect_warp_quality(bottom.target(), false, known_background), 0, 0);
}

TEST(ReprojectionQuality, EdgeExclusionStopsAtTheActualGroundBounds) {
  QualityImage horizontal;
  horizontal.hole(0, 0, 6, QualityImage::height);
  const quality_detail::Ground narrow_x{0, -0.5f, 0.5f, -10, 10, 0};
  expect_quality(quality_detail::inspect_warp_quality(horizontal.target(), false, {&outside_view, &narrow_x}), 24, 2);
  QualityImage vertical;
  vertical.hole(0, 0, QualityImage::width, 5);
  const quality_detail::Ground narrow_z{0, -10, 10, -0.5f, 0.5f, 0};
  expect_quality(quality_detail::inspect_warp_quality(vertical.target(), true, {&outside_view, &narrow_z}), 32, 2);
}

TEST(ReprojectionQuality, CompletelyUnknownFrameRemainsUnreliable) {
  QualityImage image;
  image.keys.fill(0);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), false), 192, 16);
  expect_quality(quality_detail::inspect_warp_quality(image.target(), true), 192, 12);
}

TEST(ReprojectionQuality, InspectionPreservesEveryKeyAndColourIncludingOccluders) {
  QualityImage image;
  image.hole(0, 2, 5, 8);
  image.hole(9, 4, 4, 4);
  image.keys[5 * QualityImage::width + 3] = 30000;
  const auto original_keys = image.keys, original_color = image.color;
  for(bool vertical : {false, true}) {
    quality_detail::inspect_warp_quality(image.target(), vertical, known_background);
    EXPECT_EQ(image.keys, original_keys);
    EXPECT_EQ(image.color, original_color);
  }
}

TEST(ReprojectionQuality, StationaryWarpAndBackgroundHaveNoQualityPenalty) {
  QualityImage image;
  std::array<uint16_t, QualityImage::width * QualityImage::height> depth;
  depth.fill(99);
  const quality_detail::Source source{image.color.data(), depth.data(), QualityImage::width, QualityImage::height};
  QualityImage warped;
  auto target = warped.target();
  quality_detail::clear_keys(target);
  const quality_detail::Map identity{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, 1};
  quality_detail::splat(source, identity, target);
  expect_quality(quality_detail::inspect_warp_quality(target, false), 0, 0);
  warped.keys.fill(1);
  expect_quality(quality_detail::inspect_warp_quality(target, true), 0, 0);
  EXPECT_FALSE(quality_detail::warp_needs_refresh({}, QualityImage::width * QualityImage::height, 4, 0.02f));
}

TEST(ReprojectionQuality, ScatteredSmallGapsAloneDoNotRefresh) {
  QualityImage image;
  image.hole(2, 2, 2, 2);
  image.hole(8, 6, 2, 2);
  const auto quality = quality_detail::inspect_warp_quality(image.target(), false);
  expect_quality(quality, 8, 2);
  EXPECT_FALSE(quality_detail::warp_needs_refresh(quality, QualityImage::width * QualityImage::height, 4, 0.02f));
}

TEST(ReprojectionQuality, IsolatedLongSpanAloneDoesNotRefresh) {
  QualityImage image;
  image.hole(2, 0, 12, 1);
  const auto quality = quality_detail::inspect_warp_quality(image.target(), false);
  expect_quality(quality, 12, 12);
  EXPECT_FALSE(quality_detail::warp_needs_refresh(quality, QualityImage::width * QualityImage::height, 4, 0.1f));
}

TEST(ReprojectionQuality, BothEnabledLimitsMustBeExceeded) {
  EXPECT_FALSE(quality_detail::warp_needs_refresh({17, 8}, 128, 8, 0.125f));
  EXPECT_FALSE(quality_detail::warp_needs_refresh({16, 9}, 128, 8, 0.125f));
  EXPECT_TRUE(quality_detail::warp_needs_refresh({17, 9}, 128, 8, 0.125f));
}

TEST(ReprojectionQuality, ExactThresholdsPass) {
  EXPECT_FALSE(quality_detail::warp_needs_refresh({16, 8}, 128, 8, 0.125f));
  EXPECT_FALSE(quality_detail::warp_needs_refresh({128, 8}, 128, 8, 0));
  EXPECT_FALSE(quality_detail::warp_needs_refresh({16, 65535}, 128, 0, 0.125f));
}

TEST(ReprojectionQuality, SingleEnabledThresholdControlsRefresh) {
  EXPECT_FALSE(quality_detail::warp_needs_refresh({128, 7}, 128, 8, 0));
  EXPECT_TRUE(quality_detail::warp_needs_refresh({0, 9}, 128, 8, 0));
  EXPECT_FALSE(quality_detail::warp_needs_refresh({15, 65535}, 128, 0, 0.125f));
  EXPECT_TRUE(quality_detail::warp_needs_refresh({17, 0}, 128, 0, 0.125f));
}

TEST(ReprojectionQuality, BothDisabledNeverRefresh) {
  EXPECT_FALSE(quality_detail::warp_needs_refresh({128, 65535}, 128, 0, 0));
}

TEST(ReprojectionQuality, LowRiskImmediatelyAfterHighRiskPassesWithoutHistory) {
  EXPECT_TRUE(quality_detail::warp_needs_refresh({17, 9}, 128, 8, 0.125f));
  EXPECT_FALSE(quality_detail::warp_needs_refresh({15, 7}, 128, 8, 0.125f));
  EXPECT_TRUE(quality_detail::warp_needs_refresh({17, 9}, 128, 8, 0.125f));
  EXPECT_FALSE(quality_detail::warp_needs_refresh({128, 7}, 128, 8, 0.125f));
  EXPECT_FALSE(quality_detail::warp_needs_refresh({15, 65535}, 128, 8, 0.125f));
}

TEST(ReprojectionQuality, AssessmentAndRefreshDecisionAllocateNothing) {
  QualityImage image;
  image.hole(0, 0, 6, QualityImage::height);
  image.hole(9, 3, 5, 6);
  const size_t before = test_support::allocations;
  test_support::counting_allocations = true;
  const auto horizontal = quality_detail::inspect_warp_quality(image.target(), false, known_background);
  const auto vertical = quality_detail::inspect_warp_quality(image.target(), true, known_background);
  const bool limited = quality_detail::warp_needs_refresh(horizontal, QualityImage::width * QualityImage::height, 4, 0.02f);
  const bool vertical_limited = quality_detail::warp_needs_refresh(vertical, QualityImage::width * QualityImage::height, 4, 0.02f);
  test_support::counting_allocations = false;
  const size_t after = test_support::allocations;
  EXPECT_EQ(after, before);
  EXPECT_TRUE(limited);
  EXPECT_EQ(horizontal.missing_pixels, 30u);
  EXPECT_TRUE(vertical_limited);
  EXPECT_EQ(vertical.missing_pixels, 30u);
}
