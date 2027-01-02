// Reprojection3D: the warp maths and hole fill (from the reprojection prototype's fill test),
// the adaptive and seam-hold decisions, and the frame generator against a real Scene3D render.
#include "reprojection_3d.hpp"
#include "reprojection_3d_environment.hpp"
#include "reproject_3d.hpp"
#include "../../three_d/vec3d_math.hpp"
#include "../../three_d/detail/fog.hpp"
#include "../../three_d/detail/sky.hpp"
#include "project_assets.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"
#include "graphics/surface.hpp"
#include "../../tests/support/png.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace reproject = sdk::reproject_detail;

namespace {
  // ---------------------------------------------------------------- fill (ray-cast scenes)

  // A 320x240 screen and a render frame with a 16-column guard band, as the prototype measured.
  constexpr int sw = 352, sh = 264, dw = 320, dh = 240;
  constexpr uint16_t sentinel = 0xF81F, sky = 0x001F, wall = 0xFFE0, light = 0xFFFF, dark = 0x4208;
  constexpr float pi = 3.14159265f;

  struct Frame { std::vector<uint16_t> color, depth; };

  // An overworld camera: 22 degree FOV, 45 degree elevation, framing 7.5 units at the target.
  sdk::Camera3DValue overworld(float x, float z) {
    const float half = 11.0f * pi / 180.0f;
    const float distance = 7.5f / (2.0f * std::tan(half));
    const float height = distance * 0.70710678f;
    sdk::Camera3DValue c;
    c.position = {x, height, z + height};
    c.target = {x, 0, z};
    c.fov_degrees = 22.0f;
    c.aspect_ratio = float(dw) / float(dh);
    c.near_plane = 0.5f;
    return c;
  }

  // The same camera for the guard-band render frame.
  sdk::Camera3DValue overworld_frame(float x, float z) { return sdk::guard_band_camera3d(overworld(x, z), dw, dh, sw, sh); }

  // Ray-casts a checkered floor (y = 0, ending at floor_max_x) and a house front (z = -3).
  Frame cast(const sdk::Camera3DValue &camera, int w, int h, float floor_max_x) {
    const reproject::View v = reproject::make_view(camera, w, h);
    Frame frame{std::vector<uint16_t>(size_t(w) * size_t(h)), std::vector<uint16_t>(size_t(w) * size_t(h))};
    for(int y = 0; y < h; ++y)
      for(int x = 0; x < w; ++x) {
        const float nx = ((float(x) + 0.5f) / (0.5f * float(w)) - 1.0f) / v.p0;
        const float ny = (1.0f - (float(y) + 0.5f) / (0.5f * float(h))) / v.p5;
        float d[3];
        for(int i = 0; i < 3; ++i) d[i] = v.f[i] + nx * v.s[i] + ny * v.u[i];
        float t = 1e30f;
        uint16_t color = sky;
        if(d[1] < 0 && v.eye[0] - v.eye[1] / d[1] * d[0] <= floor_max_x) {
          const float tf = -v.eye[1] / d[1];
          const float fx = v.eye[0] + tf * d[0], fz = v.eye[2] + tf * d[2];
          t = tf;
          color = ((int(std::floor(fx * 2)) + int(std::floor(fz * 2))) & 1) ? light : dark;
        }
        if(d[2] < 0) {
          const float tw = (-3.0f - v.eye[2]) / d[2];
          const float wx = v.eye[0] + tw * d[0], wy = v.eye[1] + tw * d[1];
          if(tw < t && wx > -2 && wx < 2 && wy > 0 && wy < 2.5f) { t = tw; color = wall; }
        }
        const size_t k = size_t(y) * size_t(w) + size_t(x);
        frame.color[k] = color;
        const float zn = t < 1e29f ? reproject::depth_numerator * v.near_plane / t : 0.0f;
        frame.depth[k] = uint16_t(zn < reproject::depth_numerator ? zn : reproject::depth_numerator);
      }
    return frame;
  }

  // Runs of 8 or more copies of one colour along a line where the truth shows at least 3 colours:
  // what a fill draws when it stretches a few pixels along a line.
  int count_streaks(const std::vector<uint16_t> &color, const std::vector<uint16_t> &truth, bool vertical) {
    const int lines = vertical ? dw : dh, length = vertical ? dh : dw;
    int streaks = 0;
    for(int line = 0; line < lines; ++line) {
      int run = 0;
      for(int i = 1; i < length; ++i) {
        const size_t k = vertical ? size_t(i) * dw + size_t(line) : size_t(line) * dw + size_t(i);
        const size_t previous = vertical ? k - dw : k - 1;
        run = color[k] == color[previous] && color[k] != truth[k] ? run + 1 : 0;
        if(run != 8) continue;
        uint16_t seen[3] = {truth[k], truth[k], truth[k]};
        int distinct = 1;
        for(int back = 1; back <= 8 && distinct < 3; ++back) {
          const uint16_t c = truth[vertical ? k - size_t(back) * dw : k - size_t(back)];
          if(c != seen[0] && (distinct < 2 || c != seen[1])) seen[distinct++] = c;
        }
        streaks += distinct >= 3;
      }
    }
    return streaks;
  }

  // stale: holes left. wrong: pixels unlike the truth. sky_wrong: wrong pixels where the truth is sky.
  struct FillResult { int stale, wrong, streaks, sky_wrong; };

  FillResult warp_floor(float mx, float mz, bool new_fill, float floor_max_x = 1e30f,
                        const reproject::Ground *ground = nullptr) {
    const auto from = overworld_frame(0, 0), to = overworld(mx, mz);
    const Frame source = cast(from, sw, sh, floor_max_x), truth = cast(to, dw, dh, floor_max_x);
    std::vector<uint16_t> color(size_t(dw) * dh, sentinel), key(size_t(dw) * dh);
    reproject::Target target{color.data(), key.data(), dw, dh};
    const reproject::Source image{source.color.data(), source.depth.data(), sw, sh};
    const reproject::View view = reproject::make_view(to, dw, dh);
    const reproject::Map map = reproject::make_map(reproject::make_view(from, sw, sh), sw, sh, view, dw, dh);
    reproject::clear_keys(target);
    reproject::splat(image, map, target);
    // As Reprojection3D does: the background colour comes from the source frame's border.
    reproject::Ground edge_ground = ground ? *ground : reproject::Ground{};
    size_t hint = 0;
    const bool background = ground && reproject::find_background(image, hint, edge_ground.background);
    if(new_fill) reproject::fill_holes(target, reproject::vertical_motion(image, map, (sw - dw) / 2, (sh - dh) / 2),
                                       {&view, background ? &edge_ground : nullptr});
    else reproject::fill_rows(target);
    FillResult r{0, 0, 0, 0};
    for(size_t k = 0; k < color.size(); ++k) {
      r.stale += color[k] == sentinel;
      r.wrong += color[k] != truth.color[k];
      r.sky_wrong += truth.color[k] == sky && color[k] != sky;
    }
    r.streaks = count_streaks(color, truth.color, true) + count_streaks(color, truth.color, false);
    return r;
  }

  struct Move { const char *name; float x, z; bool vertical; };
  // 0.4 units is a 5 units/s walk times a p95 frame age of about 80 ms.
  const Move moves[] = {
    {"up", 0, -0.4f, true}, {"down", 0, 0.4f, true}, {"left", -0.4f, 0, false}, {"right", 0.4f, 0, false},
    {"up-far", 0, -0.8f, true}, {"down-far", 0, 0.8f, true}, {"diagonal", 0.3f, -0.3f, false},
  };
}

TEST(ReprojectionFill, EveryMoveLeavesNoHolesAndIsNoWorseThanTheRowFill) {
  for(const Move &m : moves) {
    SCOPED_TRACE(m.name);
    const FillResult before = warp_floor(m.x, m.z, false), after = warp_floor(m.x, m.z, true);
    EXPECT_EQ(after.stale, 0);
    EXPECT_LE(after.streaks, before.streaks);
    // Within 0.1 % of the frame of the row fill it replaced.
    EXPECT_LE(after.wrong, before.wrong + dw * dh / 1000);
  }
}

TEST(ReprojectionFill, FillsAlongTheScreenMotion) {
  for(const Move &m : moves) {
    if(m.x * m.z != 0) continue;
    SCOPED_TRACE(m.name);
    const auto from = overworld_frame(0, 0), to = overworld(m.x, m.z);
    const Frame source = cast(from, sw, sh, 1e30f);
    const reproject::Source image{source.color.data(), source.depth.data(), sw, sh};
    const reproject::Map map = reproject::make_map(reproject::make_view(from, sw, sh), sw, sh, reproject::make_view(to, dw, dh), dw, dh);
    EXPECT_EQ(reproject::vertical_motion(image, map, (sw - dw) / 2, (sh - dh) / 2), m.vertical);
  }
}

TEST(ReprojectionFill, MapEdgeShowsTheBackgroundInsteadOfStretchedGround) {
  // Walking toward the map's east edge: the screen's leading edge looks past the floor, where the
  // source frame still showed floor. Without the ground the fill stretches the floor into the sky.
  constexpr float floor_max_x = 4.3f;
  const reproject::Ground ground{0, -1e30f, floor_max_x, -1e30f, 1e30f, 0};
  const FillResult stretched = warp_floor(0.8f, 0, true, floor_max_x);
  const FillResult edged = warp_floor(0.8f, 0, true, floor_max_x, &ground);
  EXPECT_EQ(edged.stale, 0);
  EXPECT_GE(stretched.sky_wrong, 500);
  EXPECT_LE(edged.sky_wrong * 10, stretched.sky_wrong);
}

TEST(ReprojectionFill, MapBoundaryTakesPriorityOverCrackNeighboursAtEveryScreenEdge) {
  constexpr int w = 8, h = 8;
  sdk::Camera3DValue camera;
  camera.position = {0, 10, 0};
  camera.target = {0, 0, 0};
  camera.up = {0, 0, -1};
  camera.fov_degrees = 90;
  const reproject::View view = reproject::make_view(camera, w, h);
  for(const bool vertical : {false, true}) {
    for(const bool far_side : {false, true}) {
      for(const bool outside : {false, true}) {
        SCOPED_TRACE(::testing::Message() << vertical << ',' << far_side << ',' << outside);
        std::vector<uint16_t> color(w * h, light), key(w * h, 100);
        const int x = vertical ? w / 2 : far_side ? w - 1 : 0;
        const int y = vertical ? (far_side ? h - 1 : 0) : h / 2;
        const size_t hole = size_t(y) * w + size_t(x);
        color[hole] = sentinel;
        key[hole] = 0;
        reproject::Target target{color.data(), key.data(), w, h};
        // The edge ray hits x or z = +/-8.75. Neighbouring splats must not override its bounds.
        const float extent = outside ? 5.0f : 20.0f;
        const reproject::Ground ground{0, -extent, extent, -extent, extent, sky};
        reproject::fill_holes(target, vertical, {&view, &ground});
        EXPECT_EQ(color[hole], outside ? sky : light);
        EXPECT_EQ(key[hole], outside ? 1 : 100);
      }
    }
  }
}

TEST(ReprojectionFill, DiagonalCameraMovesRespectMapBoundsAndPreserveCoveredForeground) {
  constexpr float floor_max_x = 4.3f;
  const Move diagonals[] = {{"horizontal-first", 0.8f, -0.4f, false}, {"vertical-first", 0.4f, -0.8f, true}};
  for(const Move &move : diagonals) {
    SCOPED_TRACE(move.name);
    const auto from = overworld_frame(0, 0), to = overworld(move.x, move.z);
    const Frame source = cast(from, sw, sh, floor_max_x), truth = cast(to, dw, dh, floor_max_x);
    const reproject::Source image{source.color.data(), source.depth.data(), sw, sh};
    const reproject::View view = reproject::make_view(to, dw, dh);
    const reproject::Map map = reproject::make_map(reproject::make_view(from, sw, sh), sw, sh, view, dw, dh);
    std::vector<uint16_t> color(size_t(dw) * dh, sentinel), key(size_t(dw) * dh);
    reproject::Target target{color.data(), key.data(), dw, dh};
    reproject::splat(image, map, target);
    const auto splatted_color = color, splatted_key = key;
    reproject::Ground ground{0, -1e30f, floor_max_x, -1e30f, 1e30f, 0};
    size_t hint = 0;
    ASSERT_TRUE(reproject::find_background(image, hint, ground.background));
    const bool vertical = reproject::vertical_motion(image, map, (sw - dw) / 2, (sh - dh) / 2);
    ASSERT_EQ(vertical, move.vertical);
    reproject::fill_holes(target, vertical, {&view, &ground});
    size_t outside_edge_holes = 0, covered_foreground = 0;
    for(int y = 0; y < dh; ++y) {
      for(int x = 0; x < dw; ++x) {
        const size_t k = size_t(y) * dw + size_t(x);
        if(splatted_key[k]) {
          EXPECT_EQ(color[k], splatted_color[k]);
          EXPECT_EQ(key[k], splatted_key[k]);
          covered_foreground += splatted_color[k] == wall;
        } else if((x == 0 || x == dw - 1 || y == 0 || y == dh - 1) && truth.color[k] == sky) {
          EXPECT_EQ(color[k], sky);
          EXPECT_EQ(key[k], 1);
          ++outside_edge_holes;
        }
      }
    }
    EXPECT_GT(outside_edge_holes, size_t(0));
    EXPECT_GT(covered_foreground, size_t(0));
  }
}

TEST(ReprojectionFill, HolesPastTheGroundTakeTheSkyOfTheirRow) {
  constexpr int w = 8, h = 8;
  sdk::Camera3DValue camera;
  const reproject::View view = reproject::make_view(camera, w, h);
  std::vector<sdk::effects::SkyRow> rows(h);
  for(int y = 0; y < h; ++y)
    for(int x = 0; x < 8; ++x) rows[size_t(y)].pixels[x] = uint16_t(0x100 * (y + 1) + x);
  const reproject::Ground ground{0, -1, 1, -1, 1, sky, rows.data()};
  for(const bool vertical : {false, true}) {
    std::vector<uint16_t> color(w * h, light), key(w * h, 1);
    for(const int k : {0, 1, w, w + 1}) key[size_t(k)] = 0;
    reproject::Target target{color.data(), key.data(), w, h};
    reproject::fill_holes(target, vertical, {&view, &ground});
    EXPECT_EQ(color[0], 0x100);
    EXPECT_EQ(color[1], 0x101);
    EXPECT_EQ(color[w], 0x200);
    EXPECT_EQ(color[w + 1], 0x201);
  }
}

// ---------------------------------------------------------------- maths

TEST(ReprojectionMaths, AnUnmovedGuardBandFrameMapsToTheCentredCrop) {
  const auto screen = overworld(1, 2);
  const auto frame = sdk::guard_band_camera3d(screen, dw, dh, sw, sh);
  const reproject::Map map = reproject::make_map(reproject::make_view(frame, sw, sh), sw, sh,
                                                 reproject::make_view(screen, dw, dh), dw, dh);
  for(const float depth : {0.0f, 100.0f, 3000.0f, 30000.0f}) {
    for(const int x : {0, 100, 351}) {
      for(const int y : {0, 131, 263}) {
        const float px = float(x) + 0.5f, py = float(y) + 0.5f;
        const float w = map.w.dx * px + map.w.dy * py + map.w.c0 + map.w.dz * depth;
        ASSERT_GT(w, 0.0f);
        EXPECT_NEAR((map.x.dx * px + map.x.dy * py + map.x.c0 + map.x.dz * depth) / w, px - float(sw - dw) / 2, 0.01f);
        EXPECT_NEAR((map.y.dx * px + map.y.dy * py + map.y.c0 + map.y.dz * depth) / w, py - float(sh - dh) / 2, 0.01f);
      }
    }
  }
}

TEST(ReprojectionMaths, ATurnLooksUpTheSameSceneWithoutCracks) {
  const auto from = overworld_frame(0, 0);
  const Frame source = cast(from, sw, sh, 1e30f);
  const reproject::Source image{source.color.data(), source.depth.data(), sw, sh};
  // Turns of the view target inside and past the guard band, about both axes.
  for(const auto &[yaw, pitch] : {std::pair{0.0f, 0.0f}, {0.02f, 0.0f}, {-0.03f, 0.01f}, {0.15f, 0.0f}, {0.0f, -0.12f}}) {
    SCOPED_TRACE(::testing::Message() << yaw << ',' << pitch);
    auto to = overworld(0, 0);
    const float x = to.target.x - to.position.x, y = to.target.y - to.position.y, z = to.target.z - to.position.z;
    to.target = {to.position.x + x * std::cos(yaw) + z * std::sin(yaw), to.position.y + y + pitch * std::fabs(z),
                 to.position.z - x * std::sin(yaw) + z * std::cos(yaw)};
    const Frame truth = cast(to, dw, dh, 1e30f);
    std::vector<uint16_t> color(size_t(dw) * dh, sentinel), key(size_t(dw) * dh);
    reproject::Target target{color.data(), key.data(), dw, dh};
    const reproject::View view = reproject::make_view(to, dw, dh), source_view = reproject::make_view(from, sw, sh);
    reproject::clear_keys(target);
    reproject::rotate_view(image, reproject::make_map(view, dw, dh, source_view, sw, sh), target);
    int holes = 0, covered = 0, wrong = 0, wrong_depth = 0, interior_holes = 0;
    for(int row = 0; row < dh; ++row) {
      int changes = 0;
      for(int column = 0; column < dw; ++column) {
        const size_t k = size_t(row) * dw + size_t(column);
        const bool hole = !key[k];
        if(column && hole != !key[k - 1]) ++changes;
        if(hole) { ++holes; EXPECT_EQ(color[k], sentinel); continue; }
        ++covered;
        wrong += color[k] != truth.color[k];
        // Keys are depth + 1. One texel of slope near the horizon is the largest honest difference.
        const int expected = truth.depth[k] + 1;
        wrong_depth += std::abs(int(key[k]) - expected) > 2 + expected / 20;
      }
      interior_holes += changes > 2;
    }
    std::vector<uint16_t> marks(size_t(dw) * dh);
    reproject::Target marked{color.data(), marks.data(), dw, dh};
    reproject::clear_keys(marked);
    reproject::rotate_coverage(image, reproject::make_map(view, dw, dh, source_view, sw, sh), marked);
    int disagree = 0;
    for(size_t k = 0; k < key.size(); ++k) disagree += !key[k] != !marks[k];
    EXPECT_EQ(disagree, 0);
    std::vector<uint16_t> plain(size_t(dw) * dh, sentinel);
    reproject::Target colored{plain.data(), marks.data(), dw, dh};
    reproject::rotate_color(image, reproject::make_map(view, dw, dh, source_view, sw, sh), colored);
    EXPECT_EQ(plain, color);
    EXPECT_EQ(interior_holes, 0);
    if(std::fabs(yaw) + std::fabs(pitch) < 0.01f) EXPECT_EQ(holes, 0);
    if(std::fabs(yaw) > 0.1f || std::fabs(pitch) > 0.1f) EXPECT_GT(holes, 0);
    // Nearest sampling moves checker edges by up to a pixel.
    EXPECT_LT(wrong, covered / 10);
    EXPECT_LT(wrong_depth, covered / 50);
  }
}
TEST(ReprojectionMaths, BackgroundIsFoundOnTheBorderAndRemembered) {
  constexpr int w = 8, h = 6;
  std::vector<uint16_t> color(w * h, 7), depth(w * h, 100);
  const reproject::Source source{color.data(), depth.data(), w, h};
  size_t hint = 0;
  uint16_t colour = 0;
  EXPECT_FALSE(reproject::find_background(source, hint, colour));
  // Only the border is searched: a background pixel inside the frame is not the map's edge.
  depth[2 * w + 3] = 0;
  EXPECT_FALSE(reproject::find_background(source, hint, colour));
  depth[3 * w + w - 1] = 0;
  color[3 * w + w - 1] = 0x1234;
  EXPECT_TRUE(reproject::find_background(source, hint, colour));
  EXPECT_EQ(colour, 0x1234);
  EXPECT_EQ(hint, size_t(3 * w + w - 1));
}

TEST(ReprojectionMaths, OverlayDrawsInFrontOfFartherPixelsOnly) {
  constexpr int w = 64, h = 48;
  const uint16_t texels[4] = {0x1111, 0x2222, 0x3333, 0x4444};
  sdk::ScenePacket3D::Overlay overlay;
  overlay.world = sdk::Affine3D{};
  overlay.value.width = 1;
  overlay.value.height = 1;
  overlay.value.pivot_y = 0.5f;
  overlay.pixels = texels;
  overlay.width = 2;
  overlay.height = 2;
  sdk::Camera3DValue camera;
  camera.position = {0, 0, 5};
  const reproject::View view = reproject::make_view(camera, w, h);
  std::vector<uint16_t> color(w * h, 0), key(w * h, 0);
  reproject::Target target{color.data(), key.data(), w, h};
  reproject::draw_overlay(overlay, camera, view, target);
  const size_t centre = size_t(h / 2) * w + w / 2;
  EXPECT_NE(color[centre], 0);
  EXPECT_EQ(color[0], 0);
  // A nearer surface hides the card.
  std::fill(color.begin(), color.end(), uint16_t(0));
  std::fill(key.begin(), key.end(), uint16_t(32767));
  reproject::draw_overlay(overlay, camera, view, target);
  EXPECT_EQ(color[centre], 0);
  // Fog that starts behind the card leaves it alone; past its end only the fog's colour is left.
  const auto fogged = [&](float start, float end) {
    sdk::Fog3DValue value;
    value.start = start;
    value.end = end;
    value.color = {255, 0, 0};
    const auto fog = sdk::effects::make_fog(value, camera.near_plane, sdk::effects::RedBits::Low);
    std::fill(key.begin(), key.end(), uint16_t(0));
    reproject::draw_overlay(overlay, camera, view, target, &fog);
    return color[centre];
  };
  EXPECT_EQ(fogged(6, 9), texels[3]);
  EXPECT_EQ(fogged(1, 4), 31);
}

// ---------------------------------------------------------------- decisions

TEST(ReprojectionAdaptive, SwitchesWithHysteresisAfterTheDwell) {
  reproject::RenderTimes times;
  for(int i = 0; i < 3; ++i) times.add(30);
  // Three samples are too few to judge.
  EXPECT_EQ(reproject::adaptive_step(false, times, 1000, 15.5f, 13.5f, 500), reproject::AdaptiveStep::Stay);
  times.add(30);
  EXPECT_EQ(reproject::adaptive_step(false, times, 1000, 15.5f, 13.5f, 500), reproject::AdaptiveStep::Warp);
  EXPECT_EQ(reproject::adaptive_step(false, times, 499, 15.5f, 13.5f, 500), reproject::AdaptiveStep::Stay);
  EXPECT_EQ(reproject::adaptive_step(true, times, 1000, 15.5f, 13.5f, 500), reproject::AdaptiveStep::Stay);
  // Between the thresholds nothing changes in either state.
  for(int i = 0; i < 16; ++i) times.add(14.5f);
  EXPECT_FLOAT_EQ(times.p75(), 14.5f);
  EXPECT_EQ(reproject::adaptive_step(false, times, 1000, 15.5f, 13.5f, 500), reproject::AdaptiveStep::Stay);
  EXPECT_EQ(reproject::adaptive_step(true, times, 1000, 15.5f, 13.5f, 500), reproject::AdaptiveStep::Stay);
  for(int i = 0; i < 16; ++i) times.add(10);
  EXPECT_EQ(reproject::adaptive_step(true, times, 1000, 15.5f, 13.5f, 500), reproject::AdaptiveStep::Native);
}

TEST(ReprojectionAdaptive, ThePercentileIgnoresOneSlowFrameInFour) {
  reproject::RenderTimes times;
  for(const float ms : {10.0f, 10.0f, 10.0f, 80.0f}) times.add(ms);
  EXPECT_FLOAT_EQ(times.p75(), 10.0f);
  times.add(80);
  EXPECT_FLOAT_EQ(times.p75(), 80.0f);
}

TEST(ReprojectionSeamHold, StartsWithinTwoRendersAndEndsAtTheSceneChange) {
  constexpr uint64_t ms = 1000000;
  reproject::SeamHold hold;
  // 20 ms renders: the hold starts once the load is within 2 * 20 + 17 ms.
  EXPECT_FALSE(hold.request(60, 20, 0, 1));
  EXPECT_TRUE(hold.request(57, 20, 0, 1));
  EXPECT_FALSE(hold.request(40, 20, 10 * ms, 1));
  EXPECT_TRUE(hold.held());
  // The look-ahead render aims at the middle of the load plus the next render.
  EXPECT_FLOAT_EQ(hold.lead_ms(), 57 + (40 + 20) * 0.5f);
  hold.lead_submitted();
  EXPECT_FLOAT_EQ(hold.lead_ms(), 0);
  EXPECT_TRUE(hold.update(100 * ms, 1));
  EXPECT_FALSE(hold.update(101 * ms, 2));
  EXPECT_FALSE(hold.held());
}

TEST(ReprojectionSeamHold, TimesOutWhenTheSceneNeverChanges) {
  constexpr uint64_t ms = 1000000;
  reproject::SeamHold hold;
  // Without a measured render time it assumes 50 ms.
  EXPECT_TRUE(hold.request(100, 0, 0, 1));
  EXPECT_TRUE(hold.update(250 * ms, 1));
  EXPECT_FALSE(hold.update(251 * ms, 1));
}

// ---------------------------------------------------------------- environment

namespace {
  void set_variable(const char *name, const char *value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
  }
}

TEST(ReprojectionEnvironment, ReadsSetVariablesAndRejectsInvalidOnes) {
  set_variable("SPS_REPROJ", "adaptive");
  set_variable("SPS_REPROJ_ON_MS", "20");
  set_variable("SPS_REPROJ_FILL", "0");
  set_variable("SPS_REPROJ_TRACE", "trace.csv");
  set_variable("SPS_REPROJ_MAX_FILL_PX", "7");
  set_variable("SPS_REPROJ_MAX_MISSING_FRACTION", "0.03");
  sdk::ReprojectionSettings3D settings;
  const char *trace = nullptr;
  EXPECT_TRUE(sdk::reprojection_settings_from_environment(settings, &trace));
  EXPECT_EQ(settings.mode, sdk::ReprojectionMode3D::Adaptive);
  EXPECT_FLOAT_EQ(settings.adaptive_on_ms, 20);
  EXPECT_FALSE(settings.fill);
  ASSERT_NE(trace, nullptr);
  EXPECT_STREQ(trace, "trace.csv");
  EXPECT_GT(settings.trace_frames, 0u);
  EXPECT_EQ(settings.max_fill_span_px, 7);
  EXPECT_FLOAT_EQ(settings.max_missing_fraction, 0.03f);
  set_variable("SPS_REPROJ_MAX_FILL_PX", "65536");
  set_variable("SPS_REPROJ_MAX_MISSING_FRACTION", "1.1");
  EXPECT_FALSE(sdk::reprojection_settings_from_environment(settings));
  EXPECT_EQ(settings.max_fill_span_px, 7);
  EXPECT_FLOAT_EQ(settings.max_missing_fraction, 0.03f);
  set_variable("SPS_REPROJ_MAIN_FIFO", "100");
  EXPECT_FALSE(sdk::reprojection_settings_from_environment(settings));
  EXPECT_EQ(settings.main_fifo_priority, 0);
  for(const char *name : {"SPS_REPROJ", "SPS_REPROJ_ON_MS", "SPS_REPROJ_FILL", "SPS_REPROJ_TRACE", "SPS_REPROJ_MAIN_FIFO",
                          "SPS_REPROJ_MAX_FILL_PX", "SPS_REPROJ_MAX_MISSING_FRACTION"})
    set_variable(name, "");
}

// ---------------------------------------------------------------- a real Scene3D

namespace {
  constexpr const char *mesh_json =
    "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],"
    "[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],"
    "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}";
  // A green backdrop and a red card in front of it, unlit: lit shading changes with the view,
  // which a warp cannot follow.
  constexpr const char *scene_text =
    "scene 1 Reprojection\n"
    "entity backdrop\n Transform3D z=-1 scale_x=6 scale_y=5\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json lighting=0\n"
    "entity card\n Transform3D z=1 scale_x=1 scale_y=1\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n"
    "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
    "entity sun\n Transform3D\n Light3D intensity=1\n";

  struct Project {
    std::filesystem::path root;
    Project() {
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      const std::string name = testing::UnitTest::GetInstance()->current_test_info()->name();
      root = std::filesystem::temp_directory_path() / ("blit-reprojection-" + name + "-" + std::to_string(stamp));
      std::filesystem::create_directories(root / "assets");
      put("assets/quad.mesh.json", mesh_json);
      put("assets/red.material.json", "{\"version\":1,\"color\":[255,0,0]}");
      put("assets/green.material.json", "{\"version\":1,\"color\":[0,255,0]}");
      put("good.scene", scene_text);
      // Lit, with no ambient fill: only the faces the sun reaches are bright.
      put("dark.scene", "scene 1 Dark\n"
                        "entity backdrop\n Transform3D z=-1 scale_x=6 scale_y=5\n"
                        " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n"
                        "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
                        "entity sun\n Transform3D\n Light3D intensity=1 ambient=0\n");
    }
    ~Project() { std::error_code ignored; std::filesystem::remove_all(root, ignored); }
    void put(const char *path, const std::string &text) {
      std::ofstream stream(root / path, std::ios::binary);
      stream << text;
    }
  };

  sdk::Scene3DConfig small_config() {
    sdk::Scene3DConfig result;
    result.renderer = {8, 8, 8, 64 * 1024, {0, 0, 32}};
    result.max_objects = 16;
    result.max_draws = 8;
    return result;
  }

  struct Runtime {
    Project project;
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::World world{16};
    sdk::ComponentPool<sdk::Name> names{world, 16};
    sdk::ComponentPool<sdk::Transform3D> transforms{world, 16};
    sdk::ComponentPool<sdk::MeshRenderer3D> meshes{world, 16};
    sdk::ComponentPool<sdk::Camera3D> cameras{world, 16};
    sdk::ComponentPool<sdk::Light3D> lights{world, 16};
    sdk::ComponentPool<sdk::Motion3D> motions{world, 16};
    sdk::ComponentPool<sdk::Parent3D> parents{world, 16};
    sdk::ComponentPool<sdk::Sprite3D> sprites{world, 16};
    sdk::ComponentPool<sdk::Ui3D> panels{world, 16};
    sdk::ComponentPool<sdk::PostFx3D> post_effects{world, 16};
    sdk::ComponentPool<sdk::Sky3D> skies{world, 16};
    sdk::ComponentPool<sdk::Fog3D> fogs{world, 16};
    sdk::ComponentPool<sdk::Weather3D> weathers{world, 16};
    sdk::ComponentPool<sdk::Water3D> waters{world, 16};
    sdk::ComponentPool<sdk::LightBeam3D> light_beams{world, 16};
    sdk::ComponentPool<sdk::RigidBody3D> rigid_bodies{world, 16};
    sdk::ComponentPool<sdk::Collider3D> colliders{world, 16};
    sdk::ComponentPool<sdk::Velocity3D> velocities{world, 16};
    sdk::ComponentPool<sdk::Joint3D> joints{world, 16};
    sdk::ComponentPool<sdk::Rope3D> ropes{world, 16};
    sdk::ComponentPool<sdk::BuoyancyZone3D> buoyancy_zones{world, 16};
    sdk::ComponentPool<sdk::RoundShadow3D> round_shadows{world, 16};
    sdk::ComponentPool<sdk::Lod3D> lods{world, 16};
    sdk::Scene3D scene{small_config()};
    sdk::SceneRuntime scenes;
    std::vector<std::shared_ptr<const std::string>> sources;
    sdk::SceneError error;
    Runtime() : assets(std::make_shared<sdk::ProjectAssets>(project.root)),
                scenes(world, {16, 160, 768, 4}, {this, read, finish, prepare, restore}) {}
    static bool read(void *context, std::string_view path, std::string_view &text) {
      auto &self = *static_cast<Runtime *>(context);
      try {
        self.sources.push_back(self.assets->text(path));
        text = *self.sources.back();
        return true;
      } catch(const sdk::ProjectAssetError &) { return false; }
    }
    static bool prepare(void *context, const sdk::SceneDocument &document, sdk::SceneError &error) {
      auto &self = *static_cast<Runtime *>(context);
      return self.scene.prepare(document, self.assets, error);
    }
    static bool restore(void *context, const sdk::SceneDocument &snapshot, const sdk::SceneDocument &catalogue,
                        sdk::SceneError &error) {
      auto &self = *static_cast<Runtime *>(context);
      return self.scene.prepare(snapshot, self.assets, error, true, &catalogue);
    }
    static void finish(void *context, bool success) noexcept {
      auto &self = *static_cast<Runtime *>(context);
      self.scene.finish(success, success ? &self.scenes : nullptr);
      self.sources.clear();
    }
    bool load(const char *path = "good.scene") { return scenes.load(path, error); }
  };

  // A surface of the presented screen; in a guard-band build smaller than the render frame.
  struct Screen {
    std::vector<uint16_t> pixels;
    blit::Surface surface;
    explicit Screen(int width = sdk::Renderer3D::screen_width(), int height = sdk::Renderer3D::screen_height())
      : pixels(size_t(width) * size_t(height)),
        surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(width, height)) {}
  };

  sdk::Camera3DValue camera_at(float x) {
    sdk::Camera3DValue camera;
    camera.position = {x, 0, 5};
    camera.target = {x, 0, 0};
    camera.far_plane = 20;
    return camera;
  }

  size_t differing(const Screen &a, const Screen &b) {
    size_t count = 0;
    for(size_t i = 0; i < a.pixels.size(); ++i) count += a.pixels[i] != b.pixels[i];
    return count;
  }

  // Pixels whose colours differ by more than the renderer's ordered dither (two levels per
  // channel): the warp moves a dithered surface with its dither pattern.
  size_t differing_colours(const Screen &a, const Screen &b) {
    size_t count = 0;
    for(size_t i = 0; i < a.pixels.size(); ++i) {
      const int p = a.pixels[i], q = b.pixels[i];
      const int dr = (p & 31) - (q & 31), dg = ((p >> 5) & 63) - ((q >> 5) & 63), db = (p >> 11) - (q >> 11);
      count += std::abs(dr) > 2 || std::abs(dg) > 2 || std::abs(db) > 2;
    }
    return count;
  }

  sdk::ReprojectionSettings3D traced(sdk::ReprojectionMode3D mode) {
    sdk::ReprojectionSettings3D settings;
    settings.mode = mode;
    settings.trace_frames = 64;
    settings.log_switches = false;
    return settings;
  }
}

TEST(Reprojection3DScene, OffRendersExactlyLikeTheScene) {
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  sdk::Reprojection3D reprojection(runtime.scene, traced(sdk::ReprojectionMode3D::Off));
  Screen direct, shown;
  sdk::Error3D error = sdk::Error3D::None;
  const auto camera = camera_at(0);
  ASSERT_TRUE(runtime.scene.render(direct.surface, error, &camera));
  EXPECT_FALSE(reprojection.begin_frame());
  ASSERT_TRUE(reprojection.render(shown.surface, camera, {}, error));
  EXPECT_EQ(differing(direct, shown), 0u);
  ASSERT_EQ(reprojection.trace_size(), 1u);
  EXPECT_EQ(reprojection.trace()[0].kind, sdk::ReprojectionFrameKind3D::Direct);
}

TEST(Reprojection3DScene, CameraPostEffectsAreAppliedOnceToThePresentedFrame) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  std::string source=scene_text;
  source.insert(source.find("entity sun")," PostFx3D exposure=.5 vignette=.6 bloom_enabled=true\n");
  source+="entity settings\n PostFx3D exposure=0\n";
  runtime.project.put("graded.scene",source);
  ASSERT_TRUE(runtime.load("graded.scene"));
  auto *fx=runtime.world.get<sdk::PostFx3D>(runtime.world.find("camera"));
  ASSERT_NE(fx,nullptr);
  Screen bare, direct, shown;
  sdk::Error3D error;
  const auto camera=camera_at(0);
  fx->enabled=false;
  ASSERT_TRUE(runtime.scene.render(bare.surface,error,&camera));
  fx->enabled=true;
  ASSERT_TRUE(runtime.scene.render(direct.surface,error,&camera));
  EXPECT_GT(differing(bare,direct),0u);
  sdk::Reprojection3D reprojection(runtime.scene,traced(sdk::ReprojectionMode3D::Always));
  ASSERT_TRUE(reprojection.render(shown.surface,camera,{},error)) << sdk::error_text(error);
  EXPECT_EQ(differing(direct,shown),0u);
  fx->enabled=false;
  ASSERT_TRUE(reprojection.render(shown.surface,camera,{},error)) << sdk::error_text(error);
  reprojection.stop();
  EXPECT_EQ(differing(bare,shown),0u);
}

TEST(Reprojection3DScene, AlwaysWarpsCloseToANativeRenderOfTheMovedCamera) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  // Exercise unrestricted warp accuracy here; the quality-refresh tests below cover its safer default.
  auto settings = traced(sdk::ReprojectionMode3D::Always);
  settings.max_fill_span_px = 0;
  settings.max_missing_fraction = 0;
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  Screen still, moved, warped, truth;
  sdk::Error3D error = sdk::Error3D::None;
  // The first frame waits for a render; an unmoved camera then shows it exactly.
  ASSERT_TRUE(reprojection.begin_frame());
  ASSERT_TRUE(reprojection.frame(warped.surface, camera_at(0), {}, error)) << sdk::error_text(error);
  const auto first = camera_at(0);
  ASSERT_TRUE(runtime.scene.render(still.surface, error, &first));
  EXPECT_EQ(differing(warped, still), 0u);
  EXPECT_EQ(reprojection.trace()[0].kind, sdk::ReprojectionFrameKind3D::WarpAfterRender);

  const auto next = camera_at(0.3f);
  ASSERT_TRUE(reprojection.begin_frame());
  ASSERT_TRUE(reprojection.frame(moved.surface, next, {}, error)) << sdk::error_text(error);
  reprojection.stop();
  ASSERT_TRUE(runtime.scene.render(truth.surface, error, &next));
  EXPECT_EQ(reprojection.trace()[1].kind, sdk::ReprojectionFrameKind3D::Warp);
  // The warp follows the camera: far closer to the truth than the unwarped frame.
  const size_t stale = differing_colours(still, truth), wrong = differing_colours(moved, truth);
  EXPECT_GT(stale, truth.pixels.size() / 50);
  EXPECT_LT(wrong * 5, stale);
}

namespace {
void looking_up_shows_more_sky(const std::string &sky) {
  Runtime runtime;
  runtime.project.put("assets/sky.png", test_support::rgba_png(64, 32, [](unsigned, unsigned y) { return std::array<unsigned, 4>{y * 8, 128, 255 - y * 8, 255}; }));
  runtime.project.put("sky.scene", "scene 1 Sky\nentity card\n Transform3D z=1\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n"
    "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n Sky3D time=12 clouds=0" + sky + "\n");
  ASSERT_TRUE(runtime.load("sky.scene"));
  auto settings = traced(sdk::ReprojectionMode3D::Always);
  settings.max_fill_span_px = 0;
  settings.max_missing_fraction = 0;
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  reprojection.set_ground({-50, -1, 1, -1, 1});
  Screen warped, truth;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(warped.surface, camera_at(0), {}, error)) << sdk::error_text(error);
  auto up = camera_at(0);
  up.target.y = 1.5f;
  ASSERT_TRUE(reprojection.render(warped.surface, up, {}, error)) << sdk::error_text(error);
  reprojection.stop();
  ASSERT_EQ(reprojection.trace()[1].kind, sdk::ReprojectionFrameKind3D::Warp);
  ASSERT_TRUE(runtime.scene.render(truth.surface, error, &up));
  const size_t width = size_t(truth.surface.bounds.w);
  size_t wrong = 0;
  for(size_t i = 0; i < width * 4; ++i) {
    const int p = warped.pixels[i], q = truth.pixels[i];
    wrong += std::abs((p & 31) - (q & 31)) > 1 || std::abs(((p >> 5) & 63) - ((q >> 5) & 63)) > 1 || std::abs((p >> 11) - (q >> 11)) > 1;
  }
  EXPECT_EQ(wrong, 0u);
}
}

TEST(Reprojection3DScene, LookingUpFillsTheEdgeWithTheSky) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  looking_up_shows_more_sky("");
  looking_up_shows_more_sky(" picture=assets/sky.png picture_smooth=true");
}

TEST(Reprojection3DScene, ASceneChangeRendersFreshUnlessBridgedAcrossASeam) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  sdk::Reprojection3D reprojection(runtime.scene, traced(sdk::ReprojectionMode3D::Always));
  Screen screen;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0), {}, error));
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0.01f), {}, error));
  // A door: the old image is wrong for the new scene.
  ASSERT_TRUE(runtime.load());
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0.02f), {}, error)) << sdk::error_text(error);
  // A seam: the old scene's frame continues the view until the new scene renders.
  ASSERT_TRUE(runtime.load());
  reprojection.bridge_next_scene_change();
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0.03f), {}, error)) << sdk::error_text(error);
  reprojection.stop();
  ASSERT_EQ(reprojection.trace_size(), 4u);
  EXPECT_EQ(reprojection.trace()[2].kind, sdk::ReprojectionFrameKind3D::WarpAfterRender);
  EXPECT_EQ(reprojection.trace()[3].kind, sdk::ReprojectionFrameKind3D::WarpAcrossSeam);
}

TEST(Reprojection3DScene, OverlapShowsEveryFrameUnchangedOneFrameLater) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  std::string source = scene_text;
  source.insert(source.find("entity sun"), " PostFx3D\n");
  runtime.project.put("graded.scene", source);
  ASSERT_TRUE(runtime.load("graded.scene"));
  auto *fx = runtime.world.get<sdk::PostFx3D>(runtime.world.find("camera"));
  ASSERT_NE(fx, nullptr);
  // The camera jumps and the effects change with it: each image keeps its own of both.
  const float places[] = {0, 1, 2, 30, 3};
  const auto exposure = [](size_t i) { return i % 2 ? 0.5f : 1.0f; };
  Screen truth[5], shown;
  sdk::Error3D error = sdk::Error3D::None;
  for(size_t i = 0; i < 5; ++i) {
    fx->exposure = exposure(i);
    const auto camera = camera_at(places[i]);
    ASSERT_TRUE(runtime.scene.render(truth[i].surface, error, &camera)) << sdk::error_text(error);
  }
  ASSERT_GT(differing(truth[0], truth[1]), 0u);
  sdk::Reprojection3D reprojection(runtime.scene, traced(sdk::ReprojectionMode3D::Overlap));
  for(size_t i = 0; i < 5; ++i) {
    fx->exposure = exposure(i);
    ASSERT_TRUE(reprojection.render(shown.surface, camera_at(places[i]), {}, error)) << sdk::error_text(error);
    EXPECT_EQ(differing(shown, truth[i ? i - 1 : 0]), 0u) << i;
    EXPECT_FALSE(reprojection.warping());
  }
  reprojection.stop();
  EXPECT_EQ(reprojection.trace()[4].kind, sdk::ReprojectionFrameKind3D::Overlapped);
}

// A round shadow is placed when a frame is recorded, so each mode has to carry it to its own render.
TEST(Reprojection3DScene, RoundShadowsAreDrawnInEveryMode) {
  Runtime runtime;
  runtime.project.put("shadow.scene",
    "scene 1 Shadow\n"
    "entity floor\n Transform3D rotation_x=-0.7071068 rotation_w=0.7071068 scale_x=4 scale_y=4\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json lighting=0\n"
    "entity ground\n Transform3D y=-0.5\n Collider3D size_x=8 size_y=1 size_z=8\n"
    "entity hero\n Transform3D y=0.5\n RoundShadow3D radius=1 opacity=0.9\n"
    "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n");
  ASSERT_TRUE(runtime.load("shadow.scene")) << runtime.error.message;
  sdk::Camera3DValue camera;
  camera.position = {0, 4, 5};
  camera.target = {0, 0, 0};
  camera.far_plane = 20;
  auto *hero = runtime.world.get<sdk::Transform3D>(runtime.world.find("hero"));
  auto *shadow = runtime.world.get<sdk::RoundShadow3D>(runtime.world.find("hero"));
  Screen bare, truth[4], shown;
  sdk::Error3D error = sdk::Error3D::None;
  shadow->visible = false;
  ASSERT_TRUE(runtime.scene.render(bare.surface, error, &camera));
  shadow->visible = true;
  for(size_t i = 0; i < 4; ++i) {
    hero->x = float(i) * 0.4f;
    ASSERT_TRUE(runtime.scene.render(truth[i].surface, error, &camera));
    EXPECT_GT(differing(truth[i], bare), 100u);
  }
  for(const auto mode : {sdk::ReprojectionMode3D::Off, sdk::ReprojectionMode3D::Overlap, sdk::ReprojectionMode3D::Adaptive,
                         sdk::ReprojectionMode3D::Always}) {
    if(mode != sdk::ReprojectionMode3D::Off && !sdk::Reprojection3D::available()) continue;
    sdk::Reprojection3D reprojection(runtime.scene, traced(mode));
    hero->x = 0;
    for(int i = 0; i < 3; ++i) ASSERT_TRUE(reprojection.render(shown.surface, camera, {}, error)) << sdk::error_text(error);
    EXPECT_EQ(differing(shown, truth[0]), 0u) << int(mode);
    if(mode == sdk::ReprojectionMode3D::Overlap)
      for(size_t i = 1; i < 4; ++i) {
        hero->x = float(i) * 0.4f;
        ASSERT_TRUE(reprojection.render(shown.surface, camera, {}, error));
        EXPECT_EQ(differing(shown, truth[i - 1]), 0u) << i;
      }
    reprojection.stop();
  }
}

TEST(Reprojection3DScene, AFlatCameraIsDrawnDirectlyInsteadOfWarped) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  Screen truth, shown;
  sdk::Error3D error = sdk::Error3D::None;
  const auto flat_at = [](float x) {
    auto camera = camera_at(x);
    camera.projection = sdk::Projection3D::Flat;
    camera.view_height = 6;
    return camera;
  };
  for(const auto mode : {sdk::ReprojectionMode3D::Always, sdk::ReprojectionMode3D::Adaptive}) {
    sdk::Reprojection3D reprojection(runtime.scene, traced(mode));
    ASSERT_TRUE(reprojection.render(shown.surface, camera_at(0), {}, error)) << sdk::error_text(error);
    for(int i = 1; i < 4; ++i) {
      const auto camera = flat_at(float(i) * 0.1f);
      ASSERT_TRUE(reprojection.render(shown.surface, camera, {}, error)) << sdk::error_text(error);
      ASSERT_TRUE(runtime.scene.render(truth.surface, error, &camera));
      EXPECT_EQ(differing(shown, truth), 0u) << int(mode) << " " << i;
      EXPECT_EQ(reprojection.trace()[size_t(i)].kind, sdk::ReprojectionFrameKind3D::Direct);
    }
    const auto perspective = camera_at(3);
    for(int i = 0; i < 2; ++i) ASSERT_TRUE(reprojection.render(shown.surface, perspective, {}, error)) << sdk::error_text(error);
    reprojection.stop();
    ASSERT_TRUE(runtime.scene.render(truth.surface, error, &perspective));
    EXPECT_EQ(differing(shown, truth), 0u) << int(mode);
  }
  sdk::Reprojection3D overlap(runtime.scene, traced(sdk::ReprojectionMode3D::Overlap));
  for(int i = 0; i < 4; ++i) {
    ASSERT_TRUE(overlap.render(shown.surface, flat_at(float(i) * 0.1f), {}, error)) << sdk::error_text(error);
    if(!i) continue;
    const auto before = flat_at(float(i - 1) * 0.1f);
    ASSERT_TRUE(runtime.scene.render(truth.surface, error, &before));
    EXPECT_EQ(differing(shown, truth), 0u) << i;
  }
}

TEST(Reprojection3DScene, OverlapNeverShowsTheOldSceneAndCanChangeMode) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  sdk::Reprojection3D reprojection(runtime.scene, traced(sdk::ReprojectionMode3D::Overlap));
  Screen truth, shown;
  sdk::Error3D error = sdk::Error3D::None;
  const auto show = [&](float x) {
    ASSERT_TRUE(reprojection.render(shown.surface, camera_at(x), {}, error)) << sdk::error_text(error);
  };
  const auto expect_current = [&](float x) {
    show(x);
    const auto camera = camera_at(x);
    ASSERT_TRUE(runtime.scene.render(truth.surface, error, &camera));
    EXPECT_EQ(differing(shown, truth), 0u) << x;
  };
  show(0);
  show(0.5f);
  // A seam announced in advance must not drop the render the next frame waits for.
  reprojection.scene_change_in(1);
  show(0.6f);
  ASSERT_TRUE(runtime.load());
  expect_current(1);
  // Overlapped renders keep no depth, so warping starts from a fresh one, and back again.
  show(1.1f);
  reprojection.set_mode(sdk::ReprojectionMode3D::Always);
  expect_current(1.2f);
  reprojection.set_mode(sdk::ReprojectionMode3D::Overlap);
  expect_current(2);
  show(2.1f);
  reprojection.set_mode(sdk::ReprojectionMode3D::Off);
  expect_current(3);
}

// A frame's cached projection must not be taken for another thread's frame. The render thread draws
// two frames for each direct one, so with a frame count per thread the two counts would meet here.
TEST(Reprojection3DScene, DirectRendersLeaveNothingStaleForTheRenderThread) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  Screen truth, other, shown;
  sdk::Error3D error = sdk::Error3D::None;
  const auto here = camera_at(0), aside = camera_at(1.5f);
  // A head start for the direct renders, so the render thread's count has to overtake theirs.
  for(int i = 0; i < 6; ++i) ASSERT_TRUE(runtime.scene.render(truth.surface, error, &here));
  sdk::Reprojection3D reprojection(runtime.scene, traced(sdk::ReprojectionMode3D::Overlap));
  for(int i = 0; i < 12; ++i) {
    for(int j = 0; j < 2; ++j) {
      ASSERT_TRUE(reprojection.render(shown.surface, here, {}, error)) << sdk::error_text(error);
      EXPECT_EQ(differing(shown, truth), 0u) << i << ' ' << j;
    }
    ASSERT_TRUE(runtime.scene.render(other.surface, error, &aside));
  }
}

TEST(Reprojection3DScene, ACameraJumpWaitsForAFreshRender) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  auto settings = traced(sdk::ReprojectionMode3D::Always);
  settings.jump_distance = 1;
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  Screen screen, truth;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0), {}, error));
  const auto far = camera_at(1.5f);
  ASSERT_TRUE(reprojection.render(screen.surface, far, {}, error));
  reprojection.stop();
  EXPECT_EQ(reprojection.trace()[1].kind, sdk::ReprojectionFrameKind3D::WarpAfterRender);
  ASSERT_TRUE(runtime.scene.render(truth.surface, error, &far));
  EXPECT_EQ(differing(screen, truth), 0u);
}

TEST(Reprojection3DScene, AWarpedFrameKeepsTheSceneAmbientLevel) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load("dark.scene")) << runtime.error.message;
  sdk::Reprojection3D reprojection(runtime.scene, traced(sdk::ReprojectionMode3D::Always));
  Screen warped, native;
  sdk::Error3D error = sdk::Error3D::None;
  const auto camera = camera_at(0);
  ASSERT_TRUE(reprojection.render(warped.surface, camera, {}, error)) << sdk::error_text(error);
  reprojection.stop();
  ASSERT_TRUE(runtime.scene.render(native.surface, error, &camera));
  EXPECT_EQ(differing(warped, native), 0u);
}

TEST(Reprojection3DScene, AlwaysMeasuresTheRenderThreadsRenders) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  sdk::Reprojection3D reprojection(runtime.scene, traced(sdk::ReprojectionMode3D::Always));
  Screen screen;
  sdk::Error3D error = sdk::Error3D::None;
  EXPECT_EQ(reprojection.native_ms(), 0.0f);
  // The first frame waits for a render, so the second frame's begin_frame() has its time.
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0), {}, error));
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0.01f), {}, error));
  reprojection.stop();
  EXPECT_GT(reprojection.native_ms(), 0.0f);
  EXPECT_GT(reprojection.trace()[1].native_ms, 0.0f);
}

TEST(Reprojection3DScene, OffAndStopTurnDepthCaptureOff) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  sdk::Reprojection3D reprojection(runtime.scene, traced(sdk::ReprojectionMode3D::Always));
  Screen screen;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0), {}, error));
  EXPECT_NE(runtime.scene.depth_capture(), nullptr);
  // Off turns it off at the first direct render after the render thread's last render ends.
  reprojection.set_mode(sdk::ReprojectionMode3D::Off);
  for(int attempt = 0; attempt < 200 && runtime.scene.depth_capture(); ++attempt) {
    ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0), {}, error));
    if(runtime.scene.depth_capture()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  EXPECT_EQ(runtime.scene.depth_capture(), nullptr);
  reprojection.set_mode(sdk::ReprojectionMode3D::Always);
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0.01f), {}, error)) << sdk::error_text(error);
  EXPECT_NE(runtime.scene.depth_capture(), nullptr);
  reprojection.stop();
  EXPECT_EQ(runtime.scene.depth_capture(), nullptr);
}

// Configure the checks with -DBLIT3D_GUARD_BAND=16 (352x264 for a 320x240 screen) to run these two.
TEST(Reprojection3DGuardBand, AScreenSizedRenderIsTheCentreOfTheWiderFrame) {
  const int scale = sdk::Renderer3D::output_scale();
  const int sw = sdk::Renderer3D::screen_width() / scale, sh = sdk::Renderer3D::screen_height() / scale;
  const int rw = sdk::Renderer3D::render_width(), rh = sdk::Renderer3D::render_height();
  if(rw == sw && rh == sh) GTEST_SKIP() << "built without a guard band";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  Screen screen, frame(rw, rh);
  sdk::Error3D error = sdk::Error3D::None;
  const auto camera = camera_at(0.1f);
  ASSERT_TRUE(runtime.scene.render(screen.surface, error, &camera)) << sdk::error_text(error);
  const auto wide = sdk::guard_band_camera3d(camera, sw, sh, rw, rh);
  ASSERT_TRUE(runtime.scene.render(frame.surface, error, &wide)) << sdk::error_text(error);
  const int ox = (rw - sw) / 2, oy = (rh - sh) / 2;
  size_t different = 0;
  for(int y = 0; y < sh; ++y)
    for(int x = 0; x < sw; ++x)
      different += screen.pixels[size_t(y * scale) * size_t(sw * scale) + x * scale] != frame.pixels[size_t(y + oy) * rw + x + ox];
  EXPECT_EQ(different, 0u);
}

// A wider picture is not a more distant view: the screen shows `view_height`, and that chooses the meshes.
TEST(Reprojection3DGuardBand, AFlatCameraChoosesTheSameMeshesInEveryMode) {
  Runtime runtime;
  runtime.project.put("assets/small.mesh.json", "{\"version\":1,\"vertices\":[[-0.2,-0.2,0,0,0,1,0,1],[0.2,-0.2,0,0,0,1,1,1],"
                                                "[0.2,0.2,0,0,0,1,1,0]],\"primitives\":[{\"indices\":[0,1,2]}]}");
  runtime.project.put("lod.scene", "scene 1 Lod\nentity hero\n Transform3D\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n"
    " Lod3D dist_1=5.3 dist_2=50 mesh_1=assets/small.mesh.json\n"
    "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n");
  ASSERT_TRUE(runtime.load("lod.scene")) << runtime.error.message;
  Screen truth, shown;
  sdk::Error3D error = sdk::Error3D::None;
  auto camera = camera_at(0);
  camera.projection = sdk::Projection3D::Flat;
  for(const float height : {6.0f, 6.2f}) {
    camera.view_height = height;
    ASSERT_TRUE(runtime.scene.render(truth.surface, error, &camera));
    const size_t red = size_t(std::count_if(truth.pixels.begin(), truth.pixels.end(), [](uint16_t pixel) { return pixel & 31; }));
    // The mesh for a near view is two metres wide.
    const float metre = float(truth.surface.bounds.h) / height;
    EXPECT_EQ(float(red) > metre * metre, height < 6.1f);
    for(const auto mode : {sdk::ReprojectionMode3D::Off, sdk::ReprojectionMode3D::Overlap, sdk::ReprojectionMode3D::Always}) {
      if(mode != sdk::ReprojectionMode3D::Off && !sdk::Reprojection3D::available()) continue;
      sdk::Reprojection3D reprojection(runtime.scene, traced(mode));
      for(int i = 0; i < 2; ++i) ASSERT_TRUE(reprojection.render(shown.surface, camera, {}, error)) << sdk::error_text(error);
      reprojection.stop();
      EXPECT_EQ(differing(shown, truth), 0u) << int(mode) << " " << height;
    }
  }
}

TEST(Reprojection3DGuardBand, ASmallMoveWarpsWithoutEdgeHoles) {
  const int scale = sdk::Renderer3D::output_scale();
  const int sw = sdk::Renderer3D::screen_width() / scale, sh = sdk::Renderer3D::screen_height() / scale;
  if(sdk::Renderer3D::render_width() == sw && sdk::Renderer3D::render_height() == sh) GTEST_SKIP() << "built without a guard band";
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  auto settings = traced(sdk::ReprojectionMode3D::Always);
  settings.max_fill_span_px = 0;
  settings.max_missing_fraction = 0;
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  Screen screen, truth;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(screen.surface, camera_at(0), {}, error)) << sdk::error_text(error);
  // Smaller than the guard band's columns at the backdrop's distance.
  const auto next = camera_at(0.2f);
  ASSERT_TRUE(reprojection.render(screen.surface, next, {}, error)) << sdk::error_text(error);
  reprojection.stop();
  ASSERT_EQ(reprojection.trace()[1].kind, sdk::ReprojectionFrameKind3D::Warp);
  // The leading edge came from the guard band, not from the fill.
  EXPECT_EQ(reprojection.trace()[1].edge_px, 0u);
  ASSERT_TRUE(runtime.scene.render(truth.surface, error, &next));
  EXPECT_LT(differing_colours(screen, truth), truth.pixels.size() / 50);
}

TEST(Reprojection3DScene, QualityRefreshShowsTheCurrentViewAndDoesNotRejectAStationaryCamera) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  auto settings = traced(sdk::ReprojectionMode3D::Always);
  settings.max_fill_span_px = 1;
  settings.max_missing_fraction = 0.0001f;
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  Screen shown, truth;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(shown.surface, camera_at(0), {}, error));
  const auto next = camera_at(0.75f);
  ASSERT_TRUE(reprojection.render(shown.surface, next, {}, error)) << sdk::error_text(error);
  ASSERT_EQ(reprojection.trace()[1].kind, sdk::ReprojectionFrameKind3D::QualityRefresh);
  EXPECT_GT(reprojection.trace()[1].missing_pixels, 0u);
  ASSERT_TRUE(runtime.scene.render(truth.surface, error, &next));
  EXPECT_EQ(differing(shown, truth), 0u);
  ASSERT_TRUE(reprojection.render(shown.surface, next, {}, error));
  EXPECT_EQ(reprojection.trace()[2].kind, sdk::ReprojectionFrameKind3D::Warp);
  EXPECT_EQ(differing(shown, truth), 0u);
}

TEST(Reprojection3DScene, QualityRefreshRemovesCameraPredictionBeforeRendering) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  auto settings = traced(sdk::ReprojectionMode3D::Always);
  settings.max_fill_span_px = 1;
  settings.max_missing_fraction = 0.0001f;
  settings.lead_ms = 100;
  // Isolate quality from the separate camera-cut check, even on very fast hosts.
  settings.jump_distance = 1000000;
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  Screen shown, truth;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(shown.surface, camera_at(0), {}, error));
  ASSERT_TRUE(reprojection.render(shown.surface, camera_at(0.5f), {}, error));
  const auto next = camera_at(1);
  ASSERT_TRUE(reprojection.render(shown.surface, next, {}, error));
  EXPECT_EQ(reprojection.trace()[2].kind, sdk::ReprojectionFrameKind3D::QualityRefresh);
  reprojection.stop();
  ASSERT_TRUE(runtime.scene.render(truth.surface, error, &next));
  EXPECT_EQ(differing(shown, truth), 0u);
}

TEST(Reprojection3DScene, WaitServiceKeepsRunningOnTheCallingThreadDuringFreshRenders) {
  if(!sdk::Reprojection3D::available()) GTEST_SKIP() << "no threads in this build";
  struct Service {
    std::thread::id owner = std::this_thread::get_id();
    unsigned calls = 0;
    bool wrong_thread = false;
    static void pump(void *context) noexcept {
      auto &self = *static_cast<Service *>(context);
      ++self.calls;
      self.wrong_thread = self.wrong_thread || std::this_thread::get_id() != self.owner;
    }
  } service;
  Runtime runtime;
  ASSERT_TRUE(runtime.load());
  auto settings = traced(sdk::ReprojectionMode3D::Always);
  settings.max_fill_span_px = 1;
  settings.max_missing_fraction = 0.0001f;
  settings.wait_service = {&service, Service::pump};
  sdk::Reprojection3D reprojection(runtime.scene, settings);
  Screen shown;
  sdk::Error3D error = sdk::Error3D::None;
  ASSERT_TRUE(reprojection.render(shown.surface, camera_at(0), {}, error));
  EXPECT_GT(service.calls, 0u);
  const unsigned before = service.calls;
  const auto next = camera_at(0.75f);
  ASSERT_TRUE(reprojection.render(shown.surface, next, {}, error));
  ASSERT_EQ(reprojection.trace()[1].kind, sdk::ReprojectionFrameKind3D::QualityRefresh);
  EXPECT_GT(service.calls, before);
  const unsigned after = service.calls;
  ASSERT_TRUE(reprojection.render(shown.surface, next, {}, error));
  EXPECT_EQ(service.calls, after);
  EXPECT_FALSE(service.wrong_thread);
}
