#pragma once
#include "affine_3d.hpp"

/// @file particle_list_3d.hpp
/// @brief Everything see-through an effect draws in one frame: dots, pictures and meshes.

namespace sdk {

/// @brief How a picture stands in the world.
enum class ParticleFacing3D : uint8_t {
  /// @brief Faces the camera.
  Camera = 0,
  /// @brief Stands along `axis` and turns about it toward the camera.
  Upright = 1,
  /// @brief Lies still, with its front toward `axis`.
  Flat = 2,
  /// @brief Lies along `axis`, which is also how much longer it gets, and turns about it toward the camera.
  Stretch = 3
};

/// @brief One see-through picture to draw, for example a ring on the ground or a flash.
struct ParticleImage3DValue {
  /// @brief The picture. Its pixels are not copied: keep them unchanged until the next set_particles().
  /// Pictures up to 256x256 draw fastest.
  Texture3DView picture{};
  /// @brief Left of the part to show, in pixels.
  uint16_t source_x = 0;
  /// @brief Top of the part to show, in pixels.
  uint16_t source_y = 0;
  /// @brief Width of the part to show; 0 shows the whole picture.
  uint16_t source_width = 0;
  /// @brief Height of the part to show; 0 shows the whole picture.
  uint16_t source_height = 0;
  /// @brief Centre in the world. With Stretch, the front end.
  Vec3D position{};
  /// @brief Half the width in world units.
  float half_width = .5f;
  /// @brief Half the height in world units.
  float half_height = .5f;
  /// @brief How it stands.
  ParticleFacing3D facing = ParticleFacing3D::Camera;
  /// @brief See `facing`.
  Vec3D axis{0, 1, 0};
  /// @brief Direction of the right edge of a Flat picture before it turns.
  Vec3D right{1, 0, 0};
  /// @brief Angle in degrees, counterclockwise. Upright and Stretch ignore it.
  float turn = 0;
  /// @brief Tint multiplied with the picture.
  Color3D color{};
  /// @brief Opacity, 0 to 255.
  uint8_t opacity = 255;
  /// @brief How much it shines: 0 covers what is behind it, 255 only adds light.
  uint8_t glow = 0;
  /// @brief Shift the whole picture sideways, in picture widths. It repeats at its edges.
  float scroll_u = 0;
  /// @brief Shift the whole picture down, in picture heights.
  float scroll_v = 0;
  /// @brief As Particle3DValue::closer.
  float closer = 1;
  /// @brief As Particle3DValue::held_in_front.
  bool held_in_front = false;
};

/// @brief One see-through mesh to draw, for example a shield. It is not lit and shows both sides.
struct ParticleMesh3DValue {
  /// @brief Vertices; not copied, like the picture.
  const Vertex3D *vertices = nullptr;
  /// @brief Entries in vertices.
  size_t vertex_count = 0;
  /// @brief Triangle list; not copied.
  const uint32_t *indices = nullptr;
  /// @brief Entries in indices; divisible by three.
  size_t index_count = 0;
  /// @brief The picture on it, which may repeat; null pixels give a plain colour.
  Texture3DView picture{};
  /// @brief Where it stands.
  Affine3D pose{};
  /// @brief Tint multiplied with the picture.
  Color3D color{};
  /// @brief Opacity, 0 to 255.
  uint8_t opacity = 255;
  /// @brief How much it shines: 0 covers what is behind it, 255 only adds light.
  uint8_t glow = 0;
  /// @brief Shift the picture sideways, in picture widths.
  float scroll_u = 0;
  /// @brief Shift the picture down, in picture heights.
  float scroll_v = 0;
  /// @brief As Particle3DValue::closer.
  float closer = 1;
  /// @brief As Particle3DValue::held_in_front.
  bool held_in_front = false;
};

/// @brief What one frame draws. They are sorted together by distance.
struct ParticleList3D {
  /// @brief Dots, clouds and sparks.
  const Particle3DValue *particles = nullptr;
  /// @brief Entries in particles.
  size_t particle_count = 0;
  /// @brief Pictures.
  const ParticleImage3DValue *images = nullptr;
  /// @brief Entries in images.
  size_t image_count = 0;
  /// @brief Meshes.
  const ParticleMesh3DValue *meshes = nullptr;
  /// @brief Entries in meshes.
  size_t mesh_count = 0;
  /// @brief Test whether there is nothing to draw.
  /// @return true without any entry.
  bool empty() const noexcept { return !particle_count && !image_count && !mesh_count; }
};

}
