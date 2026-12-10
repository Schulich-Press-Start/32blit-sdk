#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../three_d/three_d.hpp"

namespace blit { struct Surface; }

namespace sdk {
  // CPU-owned RGB565 and independent alpha planes. Padding is transparent;
  // source dimensions retain the original pixel grid without resampling.
  struct TexturePixels3D {
    uint16_t width = 0, height = 0, source_width = 0, source_height = 0;
    std::vector<uint16_t> pixels;
    std::vector<uint8_t> alpha;
    // Exclusive storage, including this value but no shared owner overhead.
    size_t byte_cost = 0;
  };

  // Accepts RGBA or SDK RGB565 surfaces up to 2048 x 2048 pixels. Invalid
  // dimensions, strides or budgets throw std::domain_error before mutation.
  // Repacking identical padded dimensions reuses both plane allocations.
  void prepare_texture_pixels3d(const blit::Surface &source, TexturePixels3D &destination);

  // Owned validated values, with no pinned descriptor DOM or decoded RGBA image.
  // byte_cost is exclusive: shared dependencies are accounted once by identity.
  struct TextureAsset3D {
    std::vector<uint16_t> pixels;
    uint16_t width = 0, height = 0;
    size_t byte_cost = 0;
  };

  struct MaterialAsset3D {
    Color3D color{};
    std::shared_ptr<const TextureAsset3D> texture;
    size_t byte_cost = 0;
  };

  struct MeshPrimitive3D {
    std::string name;
    std::vector<uint32_t> indices;
    // An empty owner selects the default opaque, white untextured material.
    std::shared_ptr<const MaterialAsset3D> material;
  };

  struct MeshAsset3D {
    std::vector<Vertex3D> vertices;
    // Optional descriptor "colors": one RGB per vertex, or empty when the mesh has none.
    std::vector<Color3D> colors;
    std::vector<MeshPrimitive3D> primitives;
    size_t byte_cost = 0;
  };
}
