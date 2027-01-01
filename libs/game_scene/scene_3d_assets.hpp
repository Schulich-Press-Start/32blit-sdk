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

  /// @brief RGB565 texture with optional cutout coverage loaded by ProjectAssets::texture3d().
  /// Owned validated values, with no pinned descriptor DOM or decoded RGBA image.
  /// byte_cost is exclusive: shared dependencies are accounted once by identity.
  struct TextureAsset3D {
    /// @brief width x height RGB565 pixels, row-major.
    std::vector<uint16_t> pixels;
    /// @brief Coverage per pixel; empty when the image is fully opaque.
    std::vector<uint8_t> alpha;
    uint16_t width = 0, height = 0;
    /// @brief Exclusive bytes held by this texture.
    size_t byte_cost = 0;
  };
  /** @var TextureAsset3D::width
      @brief Width in pixels: a power of two from 1 to 2048. */
  /** @var TextureAsset3D::height
      @brief Height in pixels: a power of two from 1 to 2048. */

  /// @brief The shiny part of a .material.json: what the surface mirrors.
  struct MaterialReflection3D {
    /// @brief The look; never ReflectionLook3D::Material.
    ReflectionLook3D look = ReflectionLook3D::None;
    /// @brief Project-relative panorama of the Picture look; empty for the others.
    std::string picture;
    /// @brief How much of the surface is mirror, from 0 to 1.
    float strength = 1;
    /// @brief Colour multiplied with the mirrored picture.
    Color3D tint{};
  };

  /// @brief Surface material loaded by ProjectAssets::material3d().
  struct MaterialAsset3D {
    /// @brief Base RGB color, each channel 0 to 255.
    Color3D color{};
    /// @brief Optional texture; empty for an untextured material.
    std::shared_ptr<const TextureAsset3D> texture;
    /// @brief What the surface mirrors.
    MaterialReflection3D reflection{};
    /// @brief The panorama that reflection.picture names.
    std::shared_ptr<const TextureAsset3D> reflection_picture;
    /// @brief Exclusive bytes; both textures are accounted separately.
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

  /// @brief The two bones one skinned vertex follows, and how much each pulls it.
  /// Bone indices are slots in the SkeletonAsset3D that the Animator3D loads, and always 0 to 31.
  /// A vertex with no skin data is drawn rigidly by the entity's own transform.
  struct SkinVertex3D {
    /// @brief Bone slots, ordered by weight; `bones[1]` may repeat `bones[0]` for a rigid vertex.
    uint8_t bones[2] = {0, 0};
    /// @brief Weights in 256ths; always sums to 255, so a fully weighted vertex is exact.
    uint8_t weights[2] = {255, 0};
  };
  /** @var SkinVertex3D::bones
      @brief The two bone slots this vertex blends between, heaviest first. */
  /** @var SkinVertex3D::weights
      @brief The two weights in 256ths; they sum to 255. */
  /// @brief How one bone sits when it is not animated.
  struct BoneRest3D {
    /// @brief Bone name from the descriptor, empty when the author left it out.
    std::string name;
    /// @brief Index of the parent bone, or -1 for a root. Always lower than this bone's index,
    /// so a skeleton can never contain a cycle.
    int8_t parent = -1;
    /// @brief Rest pose: translate, then rotate, then scale, in the skeleton's own space.
    Transform3DValue rest{};
    /// @brief Inverse of the pose this bone had when the mesh was bound, as a row-major 3x4
    /// affine matrix: rest-space into bone space. Unset in a descriptor means "the inverse of rest".
    bool has_bind = false;
    /// @brief The 12 entries, row-major, only meaningful when has_bind is true.
    float bind[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
  };
  /** @var BoneRest3D::has_bind
      @brief Whether the descriptor named an explicit inverse bind matrix. */
  /** @var BoneRest3D::bind
      @brief Row-major 3x4 inverse bind matrix: skeleton space into this bone's bound space. */
  /// @brief A skeleton loaded by ProjectAssets::skeleton3d(): 1 to 32 bones in parent-first order.
  struct SkeletonAsset3D {
    /// @brief Bones, each indexed by its position here; a mesh's bone_indices name these slots.
    std::vector<BoneRest3D> bones;
    /// @brief Exclusive bytes held by this skeleton.
    size_t byte_cost = 0;
  };
  /// @brief One keyframe of a clip: the full pose of one bone at one time.
  struct BoneKey3D {
    /// @brief Seconds from the start of the clip; strictly increasing within a track.
    float time = 0;
    /// @brief Pose to hold or blend toward.
    Transform3DValue pose{};
  };
  /// @brief One bone's animation within a clip.
  struct BoneTrack3D {
    /// @brief Skeleton slot animated, 0 to 31.
    uint8_t bone = 0;
    /// @brief 1 to 256 keys in increasing time order; position and scale interpolate linearly,
    /// rotation by shortest-arc spherical blend.
    std::vector<BoneKey3D> keys;
  };
  /// @brief A named animation sequence.
  struct AnimationClip3D {
    /// @brief Name an Animator3D names in its `clip` field.
    std::string name;
    /// @brief Length in seconds; at least the last key's time, and greater than zero.
    float duration = 0;
    /// @brief 1 to 32 tracks, one per animated bone; a bone with no track holds its rest pose.
    std::vector<BoneTrack3D> tracks;
  };
  /// @brief Animations loaded by ProjectAssets::animation3d(): the clips one skeleton can play.
  struct AnimationAsset3D {
    /// @brief 1 to 16 clips, looked up by name; duplicate names are rejected at load.
    std::vector<AnimationClip3D> clips;
    /// @brief Exclusive bytes held by these clips.
    size_t byte_cost = 0;
  };

  /// @brief Static mesh loaded by ProjectAssets::mesh3d().
  struct MeshAsset3D {
    /// @brief 3 to 65535 vertices with unit normals.
    std::vector<Vertex3D> vertices;
    /// @brief Optional descriptor "colors": one RGB per vertex, or empty when the mesh has none.
    std::vector<Color3D> colors;
    /// @brief Optional descriptor "skin": one entry per vertex, or empty when nothing is skinned.
    /// A skinned mesh drawn by a scene with no Animator3D is drawn in its rest pose.
    std::vector<SkinVertex3D> skin;
    /// @brief 1 to 64 primitives sharing at most 196605 indices in total.
    std::vector<MeshPrimitive3D> primitives;
    /// @brief Exclusive bytes; materials and textures are accounted separately.
    size_t byte_cost = 0;
  };
}
