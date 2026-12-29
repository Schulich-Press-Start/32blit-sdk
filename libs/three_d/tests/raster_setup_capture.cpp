#include "raster_setup_fixture.hpp"
#include "BlitPerspectiveSpan.hpp"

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

namespace {
using namespace sdk::textured_span_detail;
using blit_checks::raster_setup::Kernel;
using blit_checks::raster_setup::Packet;

Packet *record_packet(uint16_t *depth, uint16_t *frame, int count, bool flat,
    const State &state, const Steps &steps, const Texture &texture,
    const Weights &weights, Kernel kernel) noexcept {
  assert(current_capture);
  Capture &capture = *current_capture;
  const auto depth_offset = depth - capture.depth_base;
  const auto frame_offset = frame - capture.frame_base;
  assert(count > 0 && count <= 16);
  assert(depth_offset >= 0 && frame_offset >= 0);
  assert(static_cast<size_t>(depth_offset) + count <= current_pixels);
  assert(static_cast<size_t>(frame_offset) + count <= current_pixels);
  if (capture.count == capture.capacity) {
    capture.overflow = true;
    return nullptr;
  }
  Packet &packet = capture.packets[capture.count++];
  packet = {static_cast<uint32_t>(depth_offset), static_cast<uint32_t>(frame_offset),
      capture.triangle, static_cast<uint16_t>(count), flat,
      state, steps, texture, weights, kernel, {}};
  return &packet;
}

template<class Addresses>
struct RecordingAddresses {
  static constexpr bool fixed = false;
  Addresses &source;
  uint32_t *values;
  unsigned offset = 0;
  uint32_t one() noexcept { return values[offset] = source.one(); }
  void advance(unsigned count) noexcept { source.advance(count); offset += count; }
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
  uint32x4_t four() noexcept {
    const auto value = source.four();
    vst1q_u32(values + offset, value);
    return value;
  }
#endif
};

struct SavedAddresses {
  static constexpr bool fixed = false;
  const uint32_t *values;
  unsigned offset = 0;
  uint32_t one() const noexcept { return values[offset]; }
  void advance(unsigned count) noexcept { offset += count; }
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
  uint32x4_t four() const noexcept { return vld1q_u32(values + offset); }
#endif
};
}

namespace sdk::textured_span_detail {
template<bool Flat>
inline void capture_draw_selected(uint16_t *&depth, uint16_t *&frame, int count,
    State &state, const Steps &steps, const Texture &texture,
    const Weights &weights) noexcept {
  record_packet(depth, frame, count, Flat, state, steps, texture, weights, Kernel::Fixed);
  draw_selected<Flat>(depth, frame, count, state, steps, texture, weights);
}
}

namespace sdk::mapped_span_detail {
template<bool Scalar, bool Flat, class Addresses>
inline void capture_mapped(uint16_t *&depth, uint16_t *&frame, int count,
    State &state, const Steps &steps, const Texture &texture,
    const Weights &weights, Addresses &addresses) noexcept {
  Packet *packet = record_packet(depth, frame, count, Flat, state, steps, texture,
      weights, Scalar ? Kernel::MappedScalar : Kernel::MappedVector);
  if (packet) {
    RecordingAddresses<Addresses> recording{addresses, packet->addresses};
    if constexpr (Scalar)
      draw_scalar_with_addresses<Flat>(depth, frame, count, state, steps, texture, weights, recording);
    else
      draw_with_addresses<Flat>(depth, frame, count, state, steps, texture, weights, recording);
  } else {
    // Recording exhaustion must never change actual rasterizer writes.
    if constexpr (Scalar)
      draw_scalar_with_addresses<Flat>(depth, frame, count, state, steps, texture, weights, addresses);
    else
      draw_with_addresses<Flat>(depth, frame, count, state, steps, texture, weights, addresses);
  }
}
template<bool Flat, class Addresses>
inline void capture_draw_scalar_with_addresses(uint16_t *&depth, uint16_t *&frame, int count,
    State &state, const Steps &steps, const Texture &texture,
    const Weights &weights, Addresses &addresses) noexcept {
  capture_mapped<true, Flat>(depth, frame, count, state, steps, texture, weights, addresses);
}
template<bool Flat, class Addresses>
inline void capture_draw_with_addresses(uint16_t *&depth, uint16_t *&frame, int count,
    State &state, const Steps &steps, const Texture &texture,
    const Weights &weights, Addresses &addresses) noexcept {
  capture_mapped<false, Flat>(depth, frame, count, state, steps, texture, weights, addresses);
}
}

#define draw_selected capture_draw_selected
#define draw_scalar_with_addresses capture_draw_scalar_with_addresses
#define draw_with_addresses capture_draw_with_addresses
#define fillTriangleTextured fillTriangleTexturedCaptured
#include "Rendering/Pipeline/Rasterizer/Textured.hpp"
#undef fillTriangleTextured
#undef draw_with_addresses
#undef draw_scalar_with_addresses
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
    if (packet.kernel == Kernel::Fixed) {
      if (packet.flat)
        sdk::textured_span_detail::draw_selected<true>(packet_depth, packet_frame,
            packet.count, state, packet.steps, packet.texture, packet.weights);
      else
        sdk::textured_span_detail::draw_selected<false>(packet_depth, packet_frame,
            packet.count, state, packet.steps, packet.texture, packet.weights);
    } else {
      SavedAddresses addresses{packet.addresses};
      if (packet.kernel == Kernel::MappedScalar) {
        if (packet.flat)
          sdk::mapped_span_detail::draw_scalar_with_addresses<true>(packet_depth, packet_frame,
              packet.count, state, packet.steps, packet.texture, packet.weights, addresses);
        else
          sdk::mapped_span_detail::draw_scalar_with_addresses<false>(packet_depth, packet_frame,
              packet.count, state, packet.steps, packet.texture, packet.weights, addresses);
      } else {
        if (packet.flat)
          sdk::mapped_span_detail::draw_with_addresses<true>(packet_depth, packet_frame,
              packet.count, state, packet.steps, packet.texture, packet.weights, addresses);
        else
          sdk::mapped_span_detail::draw_with_addresses<false>(packet_depth, packet_frame,
              packet.count, state, packet.steps, packet.texture, packet.weights, addresses);
      }
    }
  }
}
}
