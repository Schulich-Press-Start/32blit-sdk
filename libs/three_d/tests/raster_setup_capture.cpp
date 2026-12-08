#include "raster_setup_fixture.hpp"

#include <cassert>
#include <cstdlib>
#include <limits>

namespace {
using blit_checks::raster_setup::Capture;

// Single-thread fixture only. Bases cover the same width*height buffers used by
// the rasterizer; packet/texture storage must remain alive through replay.
Capture *current_capture = nullptr;
size_t current_pixels = 0;

struct CaptureScope {
  Capture *previous;
  size_t previous_pixels;

  CaptureScope(Capture &capture, size_t pixels)
      : previous(current_capture), previous_pixels(current_pixels) {
    current_capture = &capture;
    current_pixels = pixels;
  }
  ~CaptureScope() {
    current_capture = previous;
    current_pixels = previous_pixels;
  }
};
}

namespace sdk::textured_span_detail {
template<bool Flat>
inline void capture_draw_selected(uint16_t *&depth, uint16_t *&frame, int count,
    State &state, const Steps &steps, const Texture &texture,
    const Weights &weights) noexcept {
  assert(current_capture);
  Capture &capture = *current_capture;
  const auto depth_offset = depth - capture.depth_base;
  const auto frame_offset = frame - capture.frame_base;
  assert(count > 0 && count <= std::numeric_limits<uint16_t>::max());
  assert(depth_offset >= 0 && frame_offset >= 0);
  assert(static_cast<size_t>(depth_offset) + count <= current_pixels);
  assert(static_cast<size_t>(frame_offset) + count <= current_pixels);
  if (capture.count < capture.capacity) {
    capture.packets[capture.count++] = {
        static_cast<uint32_t>(depth_offset), static_cast<uint32_t>(frame_offset),
        capture.triangle, static_cast<uint16_t>(count), Flat,
        state, steps, texture, weights};
  } else {
    capture.overflow = true;
  }
  // Always execute the original kernel, even when recording is exhausted.
  draw_selected<Flat>(depth, frame, count, state, steps, texture, weights);
}
}

#define draw_selected capture_draw_selected
#define fillTriangleTextured fillTriangleTexturedCaptured
#include "Rendering/Pipeline/Rasterizer/Textured.hpp"
#undef fillTriangleTextured
#undef draw_selected

namespace blit_checks::raster_setup {
bool capture_triangle(const Triangle &triangle, const pip3D::Texture &texture,
    uint16_t *pixels, pip3D::ZBuffer &depth, const pip3D::DisplayConfig &config,
    Capture &capture) {
  assert(config.width > 0 && config.height > 0);
  const size_t pixel_count = static_cast<size_t>(config.width) * config.height;
  assert(pixel_count <= std::numeric_limits<uint32_t>::max());
  assert(capture.depth_base == depth.data() && capture.frame_base == pixels);
  assert(capture.depth_base && capture.frame_base);
  assert(capture.count <= capture.capacity);
  assert(capture.capacity == 0 || capture.packets);
  const CaptureScope scope(capture, pixel_count);
  const auto &a = triangle.vertex[0];
  const auto &b = triangle.vertex[1];
  const auto &c = triangle.vertex[2];
  return pip3D::Rasterizer::fillTriangleTexturedCaptured(
      a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z,
      a.u, a.v, b.u, b.v, c.u, c.v, a.w, b.w, c.w,
      a.r, a.g, a.b, b.r, b.g, b.b, c.r, c.g, c.b,
      texture, pixels, &depth, config);
}

void replay(const Capture &capture, uint16_t *depth, uint16_t *pixels) {
  // A truncated packet stream is not a replay, including in release builds.
  if (capture.overflow)
    std::abort();
  assert(capture.count <= capture.capacity);
  assert(capture.count == 0 || (capture.packets && depth && pixels));
  for (size_t i = 0; i < capture.count; ++i) {
    const Packet &packet = capture.packets[i];
    auto state = packet.state;
    auto *packet_depth = depth + packet.depth_offset;
    auto *packet_frame = pixels + packet.frame_offset;
    if (packet.flat)
      sdk::textured_span_detail::draw_selected<true>(packet_depth, packet_frame,
          packet.count, state, packet.steps, packet.texture, packet.weights);
    else
      sdk::textured_span_detail::draw_selected<false>(packet_depth, packet_frame,
          packet.count, state, packet.steps, packet.texture, packet.weights);
  }
}
}
