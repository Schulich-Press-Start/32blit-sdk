#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <stdexcept>
#include <utility>
#include <nlohmann/json.hpp>
#include "graphics/surface.hpp"
#include "../world/sprite_clips.hpp"
#include "scene_3d_assets.hpp"

namespace sdk {
  struct NativeMapAsset;
  /// @brief Error thrown by ProjectAssets when a file cannot be resolved, read or decoded; what() gives the reason.
  class ProjectAssetError : public std::runtime_error {
  public:
    /// @brief Make an error about @p path with message @p reason.
    ProjectAssetError(std::string_view path, const std::string &reason);
    /// @brief Project-relative name of the file that failed.
    const std::string path;
  };

  /// @brief Decoded RGBA image shared by sprites, maps and textures.
  struct ImageAsset {
    /// @brief Releases pixels allocated by the image decoder.
    struct FreePixels {
      /// @brief Free @p pixels.
      void operator()(uint8_t *pixels) const;
    };
    /// @brief Owner of decoder-allocated RGBA pixels.
    using Pixels = std::unique_ptr<uint8_t, FreePixels>;

    /// @brief Take ownership of @p width x @p height RGBA pixels and wrap them in a surface.
    ImageAsset(Pixels pixels, int width, int height);
    ImageAsset(const ImageAsset &) = delete;
    ImageAsset &operator=(const ImageAsset &) = delete;

    /// @brief RGBA pixels, 4 bytes each, row-major.
    Pixels pixels;
    /// @brief RGBA surface that borrows pixels; the asset must outlive every draw using it.
    blit::Surface surface;
    /// @brief Bytes held, including the pixels.
    const size_t byte_cost;
  };

  /// @brief Sprite sheet loaded by ProjectAssets::sprite().
  struct SpriteAsset {
    /// @brief Frame size and named clips from the .sprite.json descriptor.
    SpriteClips clips;
    /// @brief The sheet image; its size is a whole number of frames on each axis.
    std::shared_ptr<ImageAsset> image;
    /// @brief Exclusive descriptor cost; account image->byte_cost once per distinct image.
    size_t byte_cost = 0;
  };

  /// @brief A decal image packed for a 3D billboard, loaded by ProjectAssets::decal3d().
  /// Unlike an opaque mesh texture, a decal keeps the image's alpha: that alpha *is* the
  /// decal's silhouette, which is why it cannot reuse texture3d()'s opaque RGB565 form.
  struct DecalAsset3D {
    /// @brief The image packed into RGB565 and alpha planes.
    TexturePixels3D texture;
    /// @brief Exclusive packed planes/owner cost.
    size_t byte_cost = 0;
  };

  /// @brief Sprite sheet packed for 3D billboards, loaded by ProjectAssets::sprite3d().
  struct SpriteAsset3D {
    /// @brief The 2D sprite it was converted from.
    std::shared_ptr<const SpriteAsset> sprite;
    /// @brief The sheet packed into RGB565 and alpha planes.
    TexturePixels3D texture;
    /// @brief Prepared frame timings by clip name.
    std::map<std::string_view, detail::PreparedFrameTimes, std::less<>> timings;
    /// @brief Exclusive packed planes/owner; account sprite and its image separately.
    size_t byte_cost = 0;
  };

  /// @brief Loads and caches a project's files by project-relative path.
  /// One service per project generation. Owners pin resources; this index never does: a resource is
  /// shared while someone holds it and reloaded after every holder releases it.
  /// Loading and path resolution belong to preparation, never Render/Update.
  /// Every loader throws ProjectAssetError when a path is not project-relative (using '/'), escapes the
  /// project, is missing or not a regular file, or the content is invalid or over a limit.
  class ProjectAssets {
  public:
    /// @brief Largest file, and largest converted asset, in bytes.
    static constexpr size_t asset_limit = 16 * 1024 * 1024;
    /// @brief Most resolved names path() remembers; the oldest by name is dropped first.
    static constexpr size_t path_cache_limit = 256;
    /// @brief Counters for tests and profiling.
    struct Stats {
      /// @brief Files read from disk.
      uint64_t read_count = 0;
      /// @brief JSON documents and images decoded.
      uint64_t decode_count = 0;
      /// @brief Names currently in the path cache.
      size_t path_cache_count = 0;
    };

    /// @brief Open the project at @p root.
    /// @throws ProjectAssetError when @p root is not an existing directory.
    explicit ProjectAssets(const std::filesystem::path &root);
    ProjectAssets(const ProjectAssets &) = delete;
    ProjectAssets &operator=(const ProjectAssets &) = delete;

    /// @brief The canonical project directory.
    const std::filesystem::path &root() const { return root_; }
    /// @brief Resolve a project-relative name to an absolute path inside the project.
    /// Missing paths may resolve. Only path() accepts "." to resolve the root.
    /// Resource lookups revalidate current confinement and regular-file status,
    /// including live owner cache hits. Held owners remain generation snapshots.
    /// Filesystem mutation must not race loading (resolution and open are separate).
    /// @throws ProjectAssetError when @p name is absolute, uses '\\' or ':', contains control characters,
    /// or leaves the project (including through links).
    std::filesystem::path path(std::string_view name);
    /// @brief Read a file as bytes.
    /// @param limit Largest accepted size in bytes, also checked on cache hits.
    std::shared_ptr<const std::string> text(std::string_view name, size_t limit = asset_limit);
    /// @brief Read and parse a JSON file.
    /// @param limit Largest accepted file size in bytes.
    std::shared_ptr<const nlohmann::json> json(std::string_view name, size_t limit = asset_limit);
    /// @brief Decode a PNG or JPEG of at most 2048 x 2048 pixels to RGBA.
    /// @param color_key RGB as 0xRRGGBB whose pixels become transparent, or -1 for none; each key is cached separately.
    std::shared_ptr<ImageAsset> image(std::string_view name, int color_key = -1);
    /// @brief Load `stem.sprite.json` and its sheet image.
    /// @throws ProjectAssetError also when the frame size does not divide the image into whole cells.
    std::shared_ptr<const SpriteAsset> sprite(std::string_view stem);
    /// @brief Load a native .map with prepare_native_map(), its tilesets and page images.
    std::shared_ptr<const NativeMapAsset> tilemap(std::string_view path);
    /// @brief Load sprite() and pack its sheet for 3D billboards.
    std::shared_ptr<const SpriteAsset3D> sprite3d(std::string_view stem);
    /// @brief Load a power-of-two image (1 to 2048 pixels per side) as RGB565 with optional cutout coverage.
    std::shared_ptr<const TextureAsset3D> texture3d(std::string_view image_path);
    /// @brief Load an image as a decal: RGB565 plus the image's own alpha, so coverage survives.
    /// @throws ProjectAssetError for the same path, size and decoding problems texture3d() reports.
    std::shared_ptr<const DecalAsset3D> decal3d(std::string_view image_path);
    /// @brief Load a material descriptor: an optional RGB "color" and an optional "texture" image.
    std::shared_ptr<const MaterialAsset3D> material3d(std::string_view descriptor_path);
    /// @brief Load a .mesh.json descriptor and its materials: 3 to 65535 [x,y,z,nx,ny,nz,u,v] vertices,
    /// optional per-vertex colors, and 1 to 64 nondegenerate triangle primitives with at most 196605 indices.
    std::shared_ptr<const MeshAsset3D> mesh3d(std::string_view descriptor_path);
    /// @brief Check new material descriptor contents as if they were saved at @p descriptor_path, without reading or
    /// caching that file. Referenced textures load from the project as usual.
    /// @param descriptor_path Project-relative path the contents will be saved to; the file need not exist yet.
    /// @param contents JSON text of the descriptor.
    /// @throws ProjectAssetError for the same path and content problems material3d() reports.
    void check_material3d(std::string_view descriptor_path, std::string_view contents);
    /// @brief Read the optional reflection fields of a parsed .material.json, without loading the picture.
    /// @param descriptor The whole descriptor.
    /// @param descriptor_path Named in the error.
    /// @return The settings; the defaults mirror nothing.
    /// @throws ProjectAssetError for an unknown look or a value out of range.
    static MaterialReflection3D material_reflection3d(const nlohmann::json &descriptor, std::string_view descriptor_path);
    /// @brief Write reflection fields that material_reflection3d() reads back. A look of None removes them all.
    /// @param descriptor The descriptor to change; its other fields stay as they are.
    /// @param reflection The settings; a Picture look needs its picture.
    static void set_material_reflection3d(nlohmann::json &descriptor, const MaterialReflection3D &reflection);
    /// @brief Check new .mesh.json contents as if they were saved at @p descriptor_path; same rules as check_material3d().
    /// Referenced materials and their textures load from the project as usual.
    void check_mesh3d(std::string_view descriptor_path, std::string_view contents);
    /// @brief Load a .skel.json descriptor: 1 to 32 bones in parent-first order, each with a rest
    /// transform and an optional explicit inverse bind matrix.
    std::shared_ptr<const SkeletonAsset3D> skeleton3d(std::string_view descriptor_path);
    /// @brief Load a .anim3d.json descriptor: 1 to 16 named clips, each with per-bone keyframe tracks.
    std::shared_ptr<const AnimationAsset3D> animation3d(std::string_view descriptor_path);
    /// @brief Check new .skel.json contents as if they were saved at @p descriptor_path; same rules as check_mesh3d().
    void check_skeleton3d(std::string_view descriptor_path, std::string_view contents);
    /// @brief Check new .anim3d.json contents as if they were saved at @p descriptor_path; same rules as check_mesh3d().
    void check_animation3d(std::string_view descriptor_path, std::string_view contents);
    /// @brief Authoring-only: use a text instead of a file's contents. The file need not exist.
    /// @param name Project-relative path of a text asset. Assets that were loaded from it before keep what they had.
    /// @param contents The text; empty goes back to the file.
    void substitute(std::string_view name, std::string contents);
    /// @brief Current counters.
    Stats stats() const { return {read_count_, decode_count_, paths_.size()}; }

    /// @brief Bytes held by a text loaded through this service.
    /// Metadata travels with the shared ownership, even after the service dies.
    static size_t byte_cost(const std::shared_ptr<const std::string> &asset);
    /// @brief Bytes held by a JSON document loaded through this service; same rules as the text overload.
    static size_t byte_cost(const std::shared_ptr<const nlohmann::json> &asset);

  private:
    template<class T> struct Entry {
      std::weak_ptr<T> resource;
      size_t source_size = 0;
    };
    void prune();
    std::filesystem::path resource_path(std::string_view name);
    std::string read(const std::filesystem::path &path, std::string_view name, size_t limit);
    MaterialAsset3D convert_material3d(const nlohmann::json &descriptor, std::string_view name);
    MeshAsset3D convert_mesh3d(const nlohmann::json &descriptor, std::string_view name);
    SkeletonAsset3D convert_skeleton3d(const nlohmann::json &descriptor, std::string_view name);
    AnimationAsset3D convert_animation3d(const nlohmann::json &descriptor, std::string_view name);

    const std::filesystem::path root_;
    std::map<std::string, std::filesystem::path, std::less<>> paths_;
    std::map<std::string, std::string, std::less<>> substitutes_;
    std::map<std::filesystem::path, Entry<const std::string>> texts_;
    std::map<std::filesystem::path, Entry<const nlohmann::json>> jsons_;
    std::map<std::pair<std::filesystem::path, int>, std::weak_ptr<ImageAsset>> images_;
    std::map<std::filesystem::path, std::weak_ptr<const SpriteAsset>> sprites_;
    std::map<std::filesystem::path, std::weak_ptr<const NativeMapAsset>> tilemaps_;
    std::map<std::filesystem::path, std::weak_ptr<const SpriteAsset3D>> sprites3d_;
    std::map<std::filesystem::path, std::weak_ptr<const TextureAsset3D>> textures3d_;
    std::map<std::filesystem::path, std::weak_ptr<const DecalAsset3D>> decals3d_;
    std::map<std::filesystem::path, std::weak_ptr<const MaterialAsset3D>> materials3d_;
    std::map<std::filesystem::path, std::weak_ptr<const MeshAsset3D>> meshes3d_;
    std::map<std::filesystem::path, std::weak_ptr<const SkeletonAsset3D>> skeletons3d_;
    std::map<std::filesystem::path, std::weak_ptr<const AnimationAsset3D>> animations3d_;
    uint64_t read_count_ = 0;
    uint64_t decode_count_ = 0;
  };
}
