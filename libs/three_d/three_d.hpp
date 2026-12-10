#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>

namespace blit { struct Surface; }
namespace sdk {

struct Affine3D;
/// Recoverable validation/resource errors. With exceptions disabled, exhaustion
/// of the platform's underlying STL heap remains a fatal runtime condition.
enum class Error3D : uint8_t {
  None, SessionActive, InvalidConfig, InvalidMesh, InvalidTexture,
  InvalidHandle, ResourceInUse, CapacityExceeded, ResourceBudgetExceeded,
  InvalidTransform, InvalidCamera, InvalidLight, InvalidSurface, OutOfMemory,
  InvalidRenderOptions
};
const char* error_text(Error3D error) noexcept;
struct Vec3D { float x=0, y=0, z=0; };
struct Color3D { uint8_t r=255, g=255, b=255; };
struct Transform3DValue {
  Vec3D position{};
  float rotation_x=0, rotation_y=0, rotation_z=0, rotation_w=1;
  Vec3D scale{1,1,1};
};
struct Camera3DValue {
  Vec3D position{0,0,-5}, target{0,0,0}, up{0,1,0};
  float fov_degrees=60, near_plane=0.1f, far_plane=100;
  /// Zero uses the compiled render aspect. A positive finite override changes
  /// projection/culling, never output size; scale the image to that display aspect.
  /// Values with an unrepresentable projection/frustum return InvalidCamera.
  float aspect_ratio=0;
};
/// Opt-in mesh projection onto a horizontal ground receiver. No raised-surface
/// or self-shadow maps; upward/parallel directional lights produce no shadow.
struct DirectionalShadow3DValue {
  bool enabled=false;
  float plane_y=0, opacity=.3f;
  Color3D color{0,0,0};
};
struct Vertex3D {
  Vec3D position{}, normal{0,1,0};
  float u=0, v=0;
};
struct Mesh3DView {
  const Vertex3D* vertices=nullptr;
  size_t vertex_count=0;
  const uint32_t* indices=nullptr;
  size_t index_count=0; // Triangle list: divisible by three.
};
struct Texture3DView {
  const uint16_t* pixels=nullptr; // SDK RGB565: red-low, blue-high; copied during creation.
  uint16_t width=0, height=0; // Powers of two.
  const uint8_t* alpha=nullptr; // Billboard 8-bit coverage; null is opaque, including black. Meshes remain opaque.
};
struct Handle3D {
  uint64_t owner=0;
  uint32_t generation=0;
  uint16_t slot=0;
  explicit operator bool() const noexcept { return owner!=0 && generation!=0; }
};
struct Mesh3D { Handle3D value{}; explicit operator bool() const noexcept { return bool(value); } };
struct Texture3D { Handle3D value{}; explicit operator bool() const noexcept { return bool(value); } };
struct Instance3D { Handle3D value{}; explicit operator bool() const noexcept { return bool(value); } };
struct Billboard3D { Handle3D value{}; explicit operator bool() const noexcept { return bool(value); } };
enum class LightingMode3D : uint32_t { Unlit=0, Flat=1, Gouraud=2 };
enum class TextureMapping3D : uint32_t { Perspective=0, Affine=1 };
enum class TextureFilter3D : uint32_t { Nearest=0, PixelArt=1 };
struct MeshRenderOptions3D {
  LightingMode3D lighting=LightingMode3D::Gouraud;
  TextureMapping3D texture_mapping=TextureMapping3D::Perspective;
  bool double_sided=true;
  TextureFilter3D filter=TextureFilter3D::Nearest;
};
/// @brief How a billboard turns toward the camera. uint32_t storage so components can register it.
enum class BillboardMode3D : uint32_t { Fixed=0, AxialY=1, Camera=2 };
/// @brief How billboard alpha is applied: a hard cutoff, or blending.
enum class BillboardBlend3D : uint32_t { Cutout=0, Alpha=1 };
struct Billboard3DValue {
  BillboardMode3D mode=BillboardMode3D::AxialY;
  float width=1, height=1, pivot_x=.5f, pivot_y=0;
  uint16_t source_x=0, source_y=0, source_width=0, source_height=0;
  Color3D color{};
  uint8_t opacity=255, alpha_cutoff=128;
  BillboardBlend3D blend=BillboardBlend3D::Cutout;
  bool lit=false, visible=true, flip_x=false;
  TextureFilter3D filter=TextureFilter3D::Nearest;
  float clip_bottom=0; // Fraction of the original frame removed; top, scale and pivot stay fixed.
};
struct Config3D {
  uint16_t max_meshes=16, max_textures=16, max_instances=64;
  size_t resource_budget_bytes=256*1024; // Owned geometry/texture payload, not total RAM.
  Color3D clear_color{32,39,52};
  uint16_t max_billboards=64;
};
struct Stats3D {
  size_t resource_bytes=0;
  uint16_t meshes=0, textures=0, instances=0;
  uint32_t submitted_triangles=0;
  uint16_t billboards=0;
};

/// Optional software-rendering session. Only one active session per process is
/// supported because upstream shares rasterizer/job state. No display HAL is
/// created: render() writes to a caller-owned SDK RGB565 Surface.
class Renderer3D {
public:
  static std::unique_ptr<Renderer3D> create(const Config3D& config, Error3D& error);
  static uint16_t render_width() noexcept;
  static uint16_t render_height() noexcept;
  ~Renderer3D();
  Renderer3D(const Renderer3D&)=delete;
  Renderer3D& operator=(const Renderer3D&)=delete;
  Renderer3D(Renderer3D&&)=delete;
  Renderer3D& operator=(Renderer3D&&)=delete;

  /// Inputs are copied; the caller may release them immediately on success.
  Mesh3D create_mesh(const Mesh3DView& mesh, Error3D& error);
  Texture3D create_texture(const Texture3DView& texture, Error3D& error);
  Instance3D create_instance(Mesh3D mesh, Texture3D texture, Error3D& error);
  Billboard3D create_billboard(Texture3D texture, Error3D& error);
  bool set_billboard(Billboard3D billboard, const Affine3D& transform, const Billboard3DValue& value, Error3D& error);
  bool set_billboard_texture(Billboard3D billboard, Texture3D texture, Error3D& error);
  /// Same-size RGB565/alpha replacement; alpha-plane presence must match creation.
  /// Null alpha costs two bytes per pixel; nonnull costs three. No update allocation.
  bool update_texture(Texture3D texture, const Texture3DView& view, Error3D& error);
  /// An empty texture handle selects untextured geometry.
  bool set_material(Instance3D instance, Texture3D texture, Color3D color, Error3D& error);
  /// Independent per-instance lighting, texture mapping and face culling; no allocation.
  /// Invalid handles/options leave all prior state intact. Billboards are unaffected.
  bool set_render_options(Instance3D instance, const MeshRenderOptions3D& options, Error3D& error);
  bool set_transform(Instance3D instance, const Transform3DValue& transform, Error3D& error);
  /// Full positive-determinant affine pose, including hierarchy shear; no allocation.
  bool set_affine_transform(Instance3D instance, const Affine3D& transform, Error3D& error);
  /// Independent of other instances sharing this mesh. Default false; no allocation.
  bool set_cast_shadows(Instance3D instance, bool enabled, Error3D& error);
  bool set_camera(const Camera3DValue& camera, Error3D& error);
  bool set_directional_light(Vec3D direction, Color3D color, float intensity, Error3D& error);
  /// Finite plane_y within +/-1000000, opacity [0,1]. Failure leaves state intact.
  bool set_directional_shadows(const DirectionalShadow3DValue& shadows, Error3D& error);
  /// Four bounded point-light slots. Intensity zero removes that slot.
  bool set_point_light(uint8_t slot, Vec3D position, Color3D color, float range, float intensity, Error3D& error);
  bool destroy(Instance3D instance, Error3D& error);
  bool destroy(Billboard3D billboard, Error3D& error);
  /// Referenced resources cannot be destroyed; the operation leaves state intact.
  bool destroy(Mesh3D mesh, Error3D& error);
  bool destroy(Texture3D texture, Error3D& error);
  /// Clears owned instances, billboards and resources, invalidating their handles.
  void clear() noexcept;
  bool render(blit::Surface& destination, Error3D& error);
  /// Mesh-only prepared view. Other live instances and all billboards are excluded.
  /// Invalid handles leave the destination unchanged; an empty list draws the background only.
  bool render_instances(blit::Surface& destination, const Instance3D* instances, size_t count, Error3D& error);
  /// Shared mesh/cutout depth, then center-depth-sorted alpha without depth writes.
  /// Alpha uses straight 8-bit coverage with RGB565 channel rounding; intersecting
  /// translucent quads have the usual object-sorted transparency limitation.
  bool render_scene(blit::Surface& destination, const Instance3D* instances, size_t count,
                    const Billboard3D* billboards, size_t billboard_count, Error3D& error);
  Stats3D stats() const noexcept;
private:
  Renderer3D();
  bool render_view(blit::Surface& destination, const Instance3D* instances, size_t count,
                   const Billboard3D* billboards, size_t billboard_count, bool all, Error3D& error);
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// @brief Select a hires RGB565 screen at the compiled 3D render size (Renderer3D::render_width/height).
/// @return False, after logging the failure once, if the port cannot provide that screen.
bool set_screen_mode_3d();
}
