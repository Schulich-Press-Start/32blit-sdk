#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../three_d/three_d.hpp"

namespace blit { struct Surface; }

namespace sdk {
  /// @brief CPU-owned RGB565 and independent alpha planes, padded to power-of-two sides.
  /// Padding is transparent; source dimensions retain the original pixel grid without resampling.
  struct TexturePixels3D {
    uint16_t width = 0, height = 0, source_width = 0, source_height = 0;
    /// @brief width x height RGB565 pixels, row-major; padding is 0.
    std::vector<uint16_t> pixels;
    /// @brief width x height alpha values (0 to 255), row-major; padding is 0.
    std::vector<uint8_t> alpha;
    /// @brief Exclusive storage in bytes, including this value but no shared owner overhead.
    size_t byte_cost = 0;
  };
  /** @var TexturePixels3D::width
      @brief Padded width: the source width rounded up to a power of two. */
  /** @var TexturePixels3D::height
      @brief Padded height: the source height rounded up to a power of two. */
  /** @var TexturePixels3D::source_width
      @brief Width of the source image in pixels, 1 to 2048. */
  /** @var TexturePixels3D::source_height
      @brief Height of the source image in pixels, 1 to 2048. */

  /// @brief Pack a surface into @p destination's RGB565 and alpha planes, padded to power-of-two sides.
  /// Accepts RGBA or SDK RGB565 surfaces up to 2048 x 2048 pixels; RGB565 sources are fully opaque.
  /// Repacking identical padded dimensions reuses both plane allocations.
  /// @throws std::domain_error before changing @p destination when the dimensions, pixel format or
  /// strides are invalid, or the planes would exceed ProjectAssets::asset_limit.
  void prepare_texture_pixels3d(const blit::Surface &source, TexturePixels3D &destination);

  /// @brief Opaque RGB565 texture loaded by ProjectAssets::texture3d().
  /// Owned validated values, with no pinned descriptor DOM or decoded RGBA image.
  /// byte_cost is exclusive: shared dependencies are accounted once by identity.
  struct TextureAsset3D {
    /// @brief width x height RGB565 pixels, row-major.
    std::vector<uint16_t> pixels;
    uint16_t width = 0, height = 0;
    /// @brief Exclusive bytes held by this texture.
    size_t byte_cost = 0;
  };
  /** @var TextureAsset3D::width
      @brief Width in pixels: a power of two from 1 to 2048. */
  /** @var TextureAsset3D::height
      @brief Height in pixels: a power of two from 1 to 2048. */

  /// @brief Surface material loaded by ProjectAssets::material3d().
  struct MaterialAsset3D {
    /// @brief Base RGB color, each channel 0 to 255.
    Color3D color{};
    /// @brief Optional texture; empty for an untextured material.
    std::shared_ptr<const TextureAsset3D> texture;
    /// @brief Exclusive bytes; the texture is accounted separately.
    size_t byte_cost = 0;
  };

  /// @brief One triangle list in a mesh, drawn with one material.
  struct MeshPrimitive3D {
    /// @brief Optional name from the descriptor.
    std::string name;
    /// @brief Vertex indices, three per nondegenerate triangle.
    std::vector<uint32_t> indices;
    /// @brief Material; an empty owner selects the default opaque, white untextured material.
    std::shared_ptr<const MaterialAsset3D> material;
  };

  /// @brief Static mesh loaded by ProjectAssets::mesh3d().
  struct MeshAsset3D {
    /// @brief 3 to 65535 vertices with unit normals.
    std::vector<Vertex3D> vertices;
    /// @brief Optional descriptor "colors": one RGB per vertex, or empty when the mesh has none.
    std::vector<Color3D> colors;
    /// @brief 1 to 64 primitives sharing at most 196605 indices in total.
    std::vector<MeshPrimitive3D> primitives;
    /// @brief Exclusive bytes; materials and textures are accounted separately.
    size_t byte_cost = 0;
  };
}
