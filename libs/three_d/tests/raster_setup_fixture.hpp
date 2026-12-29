#pragma once

#include <cstddef>
#include <cstdint>

#include "Core/Platform.hpp"
#include "Core/Color.hpp"
#include "Rendering/Buffers/ZBuffer.hpp"
#include "Rendering/Resources/Texture.hpp"
#include "BlitTexturedSpan.hpp"

// Private procedural benchmark types, not part of the SDK/game interface.
namespace blit_checks::raster_setup {

struct Vertex {
  float x, y, z;
  float u, v, w;
  float r, g, b;
};

struct Triangle {
  Vertex vertex[3];
};

enum class Kernel : uint8_t { Fixed, MappedScalar, MappedVector };

struct Packet {
  uint32_t depth_offset;
  uint32_t frame_offset;
  uint32_t triangle;
  uint16_t count;
  bool flat;
  sdk::textured_span_detail::State state;
  sdk::textured_span_detail::Steps steps;
  sdk::textured_span_detail::Texture texture;
  sdk::textured_span_detail::Weights weights;
  Kernel kernel;
  // Test-only: only depth-accepted samples are recorded.
  uint32_t addresses[16];
};

struct Capture {
  Packet *packets;
  size_t capacity;
  uint16_t *depth_base;
  uint16_t *frame_base;
  size_t count = 0;
  uint32_t triangle = 0;
  bool overflow = false;
};

// Normal production rasterizer, compiled without recording hooks.
bool draw_triangle(const Triangle &triangle, const pip3D::Texture &texture,
    uint16_t *pixels, pip3D::ZBuffer &depth, const pip3D::DisplayConfig &config);

// Recording is isolated in a separately named, test-only rasterizer clone.
// This also performs the real writes; overflow is reported, never hidden.
bool capture_triangle(const Triangle &triangle, const pip3D::Texture &texture,
    uint16_t *pixels, pip3D::ZBuffer &depth, const pip3D::DisplayConfig &config,
    Capture &capture);

void replay(const Capture &capture, uint16_t *depth, uint16_t *pixels);

}
