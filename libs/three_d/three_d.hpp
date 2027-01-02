#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include "render_variant.hpp"
#include "upscale_3d.hpp"

namespace blit { struct Surface; }
namespace sdk {

struct Affine3D;
struct Environment3DValue;
struct Sky3DValue;
namespace effects { struct SkyPicture; }
/// @brief Recoverable validation/resource errors. With exceptions disabled, exhaustion
/// of the platform's underlying STL heap remains a fatal runtime condition.
enum class Error3D : uint8_t {
  None, SessionActive, InvalidConfig, InvalidMesh, InvalidTexture,
  InvalidHandle, ResourceInUse, CapacityExceeded, ResourceBudgetExceeded,
  InvalidTransform, InvalidCamera, InvalidLight, InvalidSurface, OutOfMemory,
  InvalidRenderOptions, InvalidEnvironment
};
BLIT3D_VARIANT_BEGIN
/// @brief Describe an error for logs and on-screen diagnostics.
/// @param error The error.
/// @return A static English string.
const char* error_text(Error3D error) noexcept;
BLIT3D_VARIANT_END
/// @brief A point or direction in world units; right-handed, y up.
struct Vec3D {
  /// @brief X component.
  float x=0;
  /// @brief Y component; positive y is up.
  float y=0;
  /// @brief Z component.
  float z=0;
};
/// @brief 8-bit RGB colour.
struct Color3D {
  /// @brief Red, 0 to 255.
  uint8_t r=255;
  /// @brief Green, 0 to 255.
  uint8_t g=255;
  /// @brief Blue, 0 to 255.
  uint8_t b=255;
};
/// @brief A pose: translate, then rotate by a unit quaternion (x, y, z, w), then scale.
struct Transform3DValue {
  /// @brief Position in world units.
  Vec3D position{};
  /// @brief Quaternion x component.
  float rotation_x=0;
  /// @brief Quaternion y component.
  float rotation_y=0;
  /// @brief Quaternion z component.
  float rotation_z=0;
  /// @brief Quaternion w component; the default (0, 0, 0, 1) is no rotation. Normalised on use.
  float rotation_w=1;
  /// @brief Scale on each local axis.
  Vec3D scale{1,1,1};
};
/// @brief How a camera turns the world into a picture. uint32_t storage so components can register it.
enum class Projection3D : uint32_t {
  /// @brief Things get smaller with distance, as through a lens.
  Perspective=0,
  /// @brief An orthographic view: everything keeps its size whatever its distance, for side views, maps seen
  /// from above and isometric scenes.
  Flat=1
};
/// @brief A look-at camera.
struct Camera3DValue {
  /// @brief Eye position in world units.
  Vec3D position{0,0,-5};
  /// @brief Point looked at.
  Vec3D target{0,0,0};
  /// @brief Up direction.
  Vec3D up{0,1,0};
  /// @brief Vertical field of view in degrees. Of a Flat camera it only sets how much of the sky shows.
  float fov_degrees=60;
  /// @brief Near clip distance in world units.
  float near_plane=0.1f;
  /// @brief Far clip distance in world units.
  float far_plane=100;
  /// @brief Zero uses the compiled render aspect. A positive finite override changes
  /// projection/culling, never output size; scale the image to that display aspect.
  /// Values with an unrepresentable projection/frustum return InvalidCamera.
  float aspect_ratio=0;
  /// @brief Perspective, or a flat (orthographic) view. Renderer3D does not draw water for a Flat camera
  /// yet; it leaves it out.
  Projection3D projection=Projection3D::Perspective;
  /// @brief World units from the top to the bottom of a Flat camera's picture. Moving such a camera back does
  /// not change the size of anything, only what lies between near_plane and far_plane.
  float view_height=10;
};
/// @brief Opt-in mesh projection onto a horizontal ground receiver. No raised-surface
/// or self-shadow maps; upward/parallel directional lights produce no shadow.
struct DirectionalShadow3DValue {
  /// @brief Draw shadows for instances with set_cast_shadows(true).
  bool enabled=false;
  /// @brief Height of the ground receiver in world units.
  float plane_y=0;
  /// @brief Shadow opacity from 0 to 1.
  float opacity=.3f;
  /// @brief Shadow colour.
  Color3D color{0,0,0};
};
/// @brief A soft round shadow lying on a surface under an object, for Renderer3D::set_round_shadows().
/// It needs no light and no shadow mesh. find_round_shadow3d() in round_shadow_3d.hpp works one out
/// from the ground below an object.
struct RoundShadow3DValue {
  /// @brief Centre on the surface, in world units.
  Vec3D position{};
  /// @brief The direction the surface faces; need not be normalised. The shadow lies flat against it.
  Vec3D normal{0,1,0};
  /// @brief Distance from the centre to where the shadow has faded out, in world units.
  float radius=.5f;
  /// @brief Darkness in the middle, 0 to 1.
  float opacity=.5f;
  /// @brief Shadow colour.
  Color3D color{0,0,0};
};
/// @brief Most spot lights a renderer shines at once.
constexpr uint8_t max_spot_lights3d=4;
/// @brief Narrowest and widest spot light cone in degrees, from one edge to the other.
constexpr float min_spot_angle3d=1,max_spot_angle3d=160;
/** @var max_spot_angle3d
    @brief Widest spot light cone in degrees. */
/// @brief A cone of light for Renderer3D::set_spot_light: a flashlight, a headlight or a lamp over a floor.
///
/// The light is added to the finished picture of meshes, ground shadows and cutout billboards, so its edge is
/// smooth on any surface, even a wall of two triangles. It casts no shadows: it shines through walls and lights
/// surfaces that face away from it. It scales the colours it falls on, so it cannot bring back detail from a
/// surface that is completely black without it.
struct SpotLight3DValue {
  /// @brief Where the lamp is, in world units.
  Vec3D position{};
  /// @brief Direction the light shines along; need not be normalised.
  Vec3D direction{0,0,-1};
  /// @brief Light colour.
  Color3D color{};
  /// @brief Distance at which the light fades to nothing, in world units.
  float range=10;
  /// @brief Brightness multiplier, 0 to 1000; 0 switches the light off.
  float intensity=1;
  /// @brief Width of the cone in degrees, from one edge to the other: min_spot_angle3d to max_spot_angle3d.
  float angle=40;
  /// @brief How much of the cone fades toward its edge, from 0 (a sharp edge) to 1 (from the middle).
  float softness=.5f;
};
/// @brief One mesh vertex.
struct Vertex3D {
  /// @brief Position in model units.
  Vec3D position{};
  /// @brief Vertex normal, used by Gouraud lighting.
  Vec3D normal{0,1,0};
  /// @brief Horizontal texture coordinate; 0 to 1 covers the texture once.
  float u=0;
  /// @brief Vertical texture coordinate.
  float v=0;
};
/// @brief Borrowed mesh data for create_mesh; copied during creation.
struct Mesh3DView {
  /// @brief Vertex array.
  const Vertex3D* vertices=nullptr;
  /// @brief Entries in vertices.
  size_t vertex_count=0;
  /// @brief Triangle list of vertex indices.
  const uint32_t* indices=nullptr;
  /// @brief Entries in indices; divisible by three.
  size_t index_count=0;
  /// @brief Optional per-vertex colours, vertex_count entries; null for none. Each colour multiplies the
  /// instance colour: Gouraud blends them across a face, Flat and Unlit use each face's corner average.
  const Color3D* colors=nullptr;
  /// @brief Keep the original UV range so set_mesh_uv_offset() can shift this mesh.
  bool scrollable_uv=false;
};
/// @brief Borrowed texture data for create_texture; copied during creation.
struct Texture3DView {
  /// @brief SDK RGB565: red-low, blue-high.
  const uint16_t* pixels=nullptr;
  /// @brief Width in pixels; a power of two.
  uint16_t width=0;
  /// @brief Height in pixels; a power of two.
  uint16_t height=0;
  /// @brief Optional 8-bit coverage; null is fully opaque, including black.
  /// Meshes discard samples below 128; billboards use their configured blend and cutoff.
  const uint8_t* alpha=nullptr;
};
/// @brief A generation-checked reference to a renderer resource. Only the creating renderer accepts it,
/// and destroying the resource makes every copy stale.
struct Handle3D {
  /// @brief Identity of the creating renderer; 0 for an empty handle.
  uint64_t owner=0;
  /// @brief Slot generation at creation; 0 for an empty handle.
  uint32_t generation=0;
  /// @brief Slot index inside the renderer.
  uint16_t slot=0;
  /// @brief true for a non-empty handle (it may still be stale).
  explicit operator bool() const noexcept { return owner!=0 && generation!=0; }
};
/// @brief A mesh created by Renderer3D::create_mesh.
struct Mesh3D {
  /// @brief The underlying handle.
  Handle3D value{};
  /// @brief true for a non-empty handle.
  explicit operator bool() const noexcept { return bool(value); }
};
/// @brief A texture created by Renderer3D::create_texture.
struct Texture3D {
  /// @brief The underlying handle.
  Handle3D value{};
  /// @brief true for a non-empty handle.
  explicit operator bool() const noexcept { return bool(value); }
};
/// @brief A placed mesh created by Renderer3D::create_instance.
struct Instance3D {
  /// @brief The underlying handle.
  Handle3D value{};
  /// @brief true for a non-empty handle.
  explicit operator bool() const noexcept { return bool(value); }
};
/// @brief A camera-facing quad created by Renderer3D::create_billboard.
struct Billboard3D {
  /// @brief The underlying handle.
  Handle3D value{};
  /// @brief true for a non-empty handle.
  explicit operator bool() const noexcept { return bool(value); }
};
/// @brief Mesh shading: none, one normal per face, or per-vertex lighting interpolated across the face.
enum class LightingMode3D : uint32_t { Unlit=0, Flat=1, Gouraud=2 };
/// @brief Perspective-correct texturing, or cheaper affine texturing that warps on large near faces.
enum class TextureMapping3D : uint32_t { Perspective=0, Affine=1 };
/// @brief Plain nearest-texel sampling, or pixel-art sampling that keeps texel edges crisp when magnified.
enum class TextureFilter3D : uint32_t { Nearest=0, PixelArt=1 };
/// @brief What a shiny surface mirrors. Chrome to DarkSteel are ready-made pictures of a bright studio.
/// uint32_t storage so components can register it.
enum class ReflectionLook3D : uint32_t {
  /// @brief Use the material's own setting. Only MeshRenderer3D::reflection can say this.
  Material=0,
  /// @brief Mirror nothing.
  None=1,
  /// @brief Bright silver with strong contrast.
  Chrome=2,
  /// @brief Warm yellow with pale highlights.
  Gold=3,
  /// @brief Reddish brown with soft pink highlights.
  Copper=4,
  /// @brief Nearly black with cold highlights.
  DarkSteel=5,
  /// @brief The colours of the scene's sky, and its sun.
  Sky=6,
  /// @brief A picture of the project.
  Picture=7
};
/// @brief How a mesh instance mirrors its surroundings. The mirrored picture is prepared in advance:
/// it follows the camera and the object as they turn, but other objects never appear in it.
struct Reflection3DValue {
  /// @brief A picture from Renderer3D::create_reflection(), or an empty handle for a surface that mirrors nothing.
  Texture3D picture{};
  /// @brief How much of the surface is mirror, from 0 to 1. The rest shows the instance's own colour
  /// and texture; 0 draws exactly what an empty picture draws.
  float strength=1;
  /// @brief Colour multiplied with the mirrored picture.
  Color3D tint{};
};
/// @brief Per-instance mesh drawing options.
struct MeshRenderOptions3D {
  /// @brief How faces are lit.
  LightingMode3D lighting=LightingMode3D::Gouraud;
  /// @brief How textures follow perspective.
  TextureMapping3D texture_mapping=TextureMapping3D::Perspective;
  /// @brief Draw back faces too.
  bool double_sided=true;
  /// @brief Texture sampling.
  TextureFilter3D filter=TextureFilter3D::Nearest;
  /// @brief Multiply the mesh's vertex colours in; false draws the mesh as if every vertex were white.
  bool vertex_colors=true;
  /// @brief Use the smaller copies of the texture that Config3D::mipmaps builds; without them this
  /// has no effect. false always samples the full-size texture.
  bool mipmaps=true;
  /// @brief Shiny metal. Flat lighting mirrors with each face's own direction, Gouraud and Unlit with the
  /// vertex normals, so smooth normals give smooth metal. Lights, shadows and vertex colours still
  /// darken it. Costs nothing while the picture is empty.
  Reflection3DValue reflection{};
  /// @brief For what the player holds in front of a perspective camera: the world never covers the instance,
  /// even where a wall is nearer. It keeps its place, so light, fog, its ground shadow and the near plane treat
  /// it as before, and held instances hide each other as usual. A Flat camera ignores it.
  bool held_in_front=false;
};
/// @brief Ambient level a renderer starts with, and the default of set_ambient().
constexpr float default_ambient3d=.65f;
/// @brief How a billboard turns toward the camera. uint32_t storage so components can register it.
enum class BillboardMode3D : uint32_t { Fixed=0, AxialY=1, Camera=2 };
/// @brief How billboard alpha is applied: a hard cutoff, or blending.
enum class BillboardBlend3D : uint32_t { Cutout=0, Alpha=1 };
/// @brief How one billboard is drawn.
struct Billboard3DValue {
  /// @brief How it turns toward the camera.
  BillboardMode3D mode=BillboardMode3D::AxialY;
  /// @brief Width in world units.
  float width=1;
  /// @brief Height in world units.
  float height=1;
  /// @brief Horizontal pivot as a fraction of the width; 0.5 is the centre.
  float pivot_x=.5f;
  /// @brief Vertical pivot as a fraction of the height; 0 is the bottom edge.
  float pivot_y=0;
  /// @brief Left of the texture rectangle in pixels.
  uint16_t source_x=0;
  /// @brief Top of the texture rectangle in pixels.
  uint16_t source_y=0;
  /// @brief Width of the texture rectangle; 0 uses the whole texture.
  uint16_t source_width=0;
  /// @brief Height of the texture rectangle; 0 uses the whole texture.
  uint16_t source_height=0;
  /// @brief Tint multiplied with the texture.
  Color3D color{};
  /// @brief Overall opacity, 0 to 255.
  uint8_t opacity=255;
  /// @brief Coverage below which Cutout discards a texel.
  uint8_t alpha_cutoff=128;
  /// @brief How coverage is applied.
  BillboardBlend3D blend=BillboardBlend3D::Cutout;
  /// @brief Apply scene lighting.
  bool lit=false;
  /// @brief Draw the billboard.
  bool visible=true;
  /// @brief Mirror horizontally.
  bool flip_x=false;
  /// @brief Texture sampling.
  TextureFilter3D filter=TextureFilter3D::Nearest;
  /// @brief Fraction of the original frame removed from the bottom; top, scale and pivot stay fixed.
  float clip_bottom=0;
  /// @brief As MeshRenderOptions3D::held_in_front: only held instances can hide it.
  bool held_in_front=false;
};
/// @brief What one particle looks like.
enum class ParticleShape3D : uint8_t {
  /// @brief A round dot that fades to its edge.
  Soft = 0,
  /// @brief An uneven cloud, for flames and smoke.
  Puff = 1,
  /// @brief A small hard dot, or a streak when `streak` is set.
  Spark = 2
};
/// @brief One particle to draw. ParticleEffect3D (particles_3d.hpp) makes them, or fill them in yourself.
struct Particle3DValue {
  /// @brief Centre in the world.
  Vec3D position{};
  /// @brief Radius in world units.
  float radius=.1f;
  /// @brief From the centre to the far end of its tail, for Spark; zero draws a dot.
  Vec3D streak{};
  /// @brief Colour.
  Color3D color{};
  /// @brief Opacity, 0 to 255.
  uint8_t opacity=255;
  /// @brief How much it shines: 0 covers what is behind it, 255 only adds light.
  uint8_t glow=0;
  /// @brief Shape.
  ParticleShape3D shape=ParticleShape3D::Soft;
  /// @brief Any number; its low three bits pick one of eight versions of Puff.
  uint8_t variant=0;
  /// @brief Compare its depth as if it were this many times closer to the camera, so that scenery does not
  /// hide it.
  float closer=1;
  /// @brief As MeshRenderOptions3D::held_in_front: only held instances can hide it.
  bool held_in_front=false;
};
/// @brief What the renderer reserves for particles.
struct ParticleLimits3D {
  /// @brief Most particles in one frame, up to 4096.
  uint16_t particles=256;
  /// @brief Most pixels all particles of one frame may cover together, counting overlaps. When an effect
  /// comes so close that it needs more, its largest particles are drawn smaller until it fits. 0 allows
  /// as many as the picture has.
  uint32_t pixels=0;
  /// @brief Most see-through pictures in one frame (ParticleImage3DValue), up to 1024.
  uint16_t images=0;
  /// @brief Most see-through meshes in one frame (ParticleMesh3DValue), up to 1024.
  uint16_t meshes=0;
  /// @brief Most triangles of all those meshes together, up to 4096.
  uint16_t mesh_triangles=0;
};
struct ParticleList3D;
/// @brief Fixed renderer limits, reserved at creation.
struct Config3D {
  /// @brief Most live meshes.
  uint16_t max_meshes=16;
  /// @brief Most live textures.
  uint16_t max_textures=16;
  /// @brief Most live instances.
  uint16_t max_instances=64;
  /// @brief Owned geometry/texture payload in bytes, not total RAM.
  size_t resource_budget_bytes=256*1024;
  /// @brief Background colour render() clears to.
  Color3D clear_color{32,39,52};
  /// @brief Most live billboards.
  uint16_t max_billboards=64;
  /// @brief Build smaller copies of every texture, which keep fine textures calm where meshes are far
  /// away or seen at a low angle. Costs some frame time and adds a third to a texture's bytes. The
  /// copies only use what the budget has left: creating a resource that would not fit drops them
  /// again, largest first.
  bool mipmaps=false;
  /// @brief Most round shadows set_round_shadows() takes, about 150 bytes each.
  uint16_t max_round_shadows=32;
};
/// @brief Renderer counters.
struct Stats3D {
  /// @brief Bytes counted against Config3D::resource_budget_bytes.
  size_t resource_bytes=0;
  /// @brief Live meshes.
  uint16_t meshes=0;
  /// @brief Live textures.
  uint16_t textures=0;
  /// @brief Live instances.
  uint16_t instances=0;
  /// @brief Faces of the live mesh instances plus two per live billboard. It counts
  /// neither triangles the last render culled nor ground-shadow triangles (a caster can
  /// project up to four per face), so it is not a measure of raster work: compare render
  /// time when shadows are involved.
  uint32_t submitted_triangles=0;
  /// @brief Live billboards.
  uint16_t billboards=0;
  /// @brief Horizontal bands the last completed render copied from the previous frame instead of drawing;
  /// always 0 unless Renderer3D::set_band_reuse() is on. The frame has BLIT3D_BANDS bands.
  uint16_t reused_bands=0;
  /// @brief Particles the last render drew; those outside the picture are not counted.
  uint16_t particles=0;
  /// @brief Particles it drew smaller to stay within ParticleLimits3D::pixels.
  uint16_t shrunk_particles=0;
  /// @brief Pixels they covered, counting overlaps and what scenery hid.
  uint32_t particle_pixels=0;
  /// @brief See-through pictures and meshes the last render drew with its particles.
  uint16_t particle_images=0;
  /// @brief The part of `particle_pixels` that those pictures and meshes covered. One of their pixels takes
  /// about four times as long as one of a particle.
  uint32_t particle_image_pixels=0;
};

BLIT3D_VARIANT_BEGIN
/// @brief Optional software-rendering session. Only one active session per process is
/// supported because upstream shares rasterizer/job state. No display HAL is
/// created: render() writes to a caller-owned SDK RGB565 Surface.
class Renderer3D {
public:
  /// @brief Start the session, reserving every limit in `config`.
  /// @param config Limits and clear colour.
  /// @param error SessionActive when another renderer exists, or InvalidConfig/OutOfMemory.
  /// @return The renderer, or null on failure.
  static std::unique_ptr<Renderer3D> create(const Config3D& config, Error3D& error);
  /// @brief Width of the compiled render frame; render() needs a surface exactly this wide. It differs
  /// from screen_width() in a build with a guard band (BLIT3D_GUARD_BAND) or an output scale.
  /// @return Pixels.
  static uint16_t render_width() noexcept;
  /// @brief Height of the compiled render frame; see render_width().
  /// @return Pixels.
  static uint16_t render_height() noexcept;
  /// @brief Width of the game's screen: BLIT3D_WIDTH times output_scale(). Lay out a HUD from it.
  /// @return Pixels.
  static uint16_t screen_width() noexcept;
  /// @brief Height of the game's screen: BLIT3D_HEIGHT times output_scale().
  /// @return Pixels.
  static uint16_t screen_height() noexcept;
  /// @brief Screen pixels per pixel of the 3D picture, in each direction (BLIT3D_OUTPUT_SCALE). At 2,
  /// Scene3D and Reprojection3D enlarge the picture once and 2D drawing over it has the full resolution.
  /// @return 1 or 2.
  static uint16_t output_scale() noexcept;
  /// @brief End the session, freeing every resource; a new renderer can then be created.
  ~Renderer3D();
  Renderer3D(const Renderer3D&)=delete;
  Renderer3D& operator=(const Renderer3D&)=delete;
  Renderer3D(Renderer3D&&)=delete;
  Renderer3D& operator=(Renderer3D&&)=delete;

  // Every operation below that takes `error` sets it to None on success; on failure it names the
  // reason and, unless stated otherwise, leaves all renderer state unchanged.

  /// @brief Copy a mesh into the renderer; the caller may release the view immediately.
  /// @param mesh Vertices and a triangle list.
  /// @param error Receives the reason on failure.
  /// @return The mesh, or an empty handle on failure.
  Mesh3D create_mesh(const Mesh3DView& mesh, Error3D& error);
  /// @brief Create a mesh whose vertex positions and normals may be updated in place each frame.
  /// Uses the same validation, limits and resource-budget accounting as create_mesh(), with a
  /// fixed per-chunk vertex layout so update_dynamic_mesh() never allocates or rebuilds caches.
  /// @param mesh Initial rest-pose vertices, triangle list and optional vertex colours.
  /// @param error Receives the reason on failure.
  /// @return The dynamic mesh, or an empty handle on failure.
  Mesh3D create_dynamic_mesh(const Mesh3DView& mesh, Error3D& error);
  /// @brief Replace every position and normal of a dynamic mesh in place without allocating.
  /// Topology, UVs and vertex colours stay as created; every live instance using @p mesh has its
  /// transform and shadow caches invalidated automatically.
  /// @param mesh A live handle returned by create_dynamic_mesh().
  /// @param positions Replacement positions in mesh-local metres, length @p vertex_count.
  /// @param normals Replacement non-zero finite normals, length @p vertex_count.
  /// @param vertex_count Must equal the vertex_count passed to create_dynamic_mesh().
  /// @param error Receives the reason on failure.
  /// @return false on failure, leaving the mesh unchanged.
  bool update_dynamic_mesh(Mesh3D mesh, const Vec3D* positions, const Vec3D* normals,
                           size_t vertex_count, Error3D& error) noexcept;
  /// @brief Shift the texture coordinates of all instances of a scrollable mesh without rewriting vertices.
  /// @param mesh Live mesh created with Mesh3DView::scrollable_uv.
  /// @param u Horizontal offset in turns of the texture, from zero to one.
  /// @param v Vertical offset in turns of the texture, from zero to one.
  /// @param error Receives the reason on failure.
  /// @return False for a stale handle, non-scrollable mesh or out-of-range offset.
  bool set_mesh_uv_offset(Mesh3D mesh, float u, float v, Error3D &error) noexcept;
  /// @brief Copy a texture into the renderer; the caller may release the view immediately.
  /// @param texture Power-of-two RGB565 pixels and optional alpha.
  /// @param error Receives the reason on failure.
  /// @return The texture, or an empty handle on failure.
  Texture3D create_texture(const Texture3DView& texture, Error3D& error);
  /// @brief Create one of the built-in pictures for Reflection3DValue::picture. Any number of instances
  /// can share it. It counts as one texture of 16 KB; destroy() frees it.
  /// @param look Chrome, Gold, Copper or DarkSteel.
  /// @param error InvalidRenderOptions for another look, or the reason create_texture() would give.
  /// @return The picture, or an empty handle on failure.
  Texture3D create_reflection(ReflectionLook3D look, Error3D& error);
  /// @brief Create a reflection picture from a panorama: an image that shows everything around one
  /// place. Its middle looks along -Z and its left and right edges meet behind, at +Z. The top row is
  /// straight up and the bottom row straight down. It is stored at 128x64, so small images are enough.
  /// @param panorama Pixels of any size up to 2048x2048; twice as wide as high looks right. Alpha is ignored.
  /// @param error InvalidTexture for missing pixels or a bad size, or the reason create_texture() would give.
  /// @return The picture, or an empty handle on failure.
  Texture3D create_reflection(const Texture3DView& panorama, Error3D& error);
  /// @brief Create a reflection picture with the colours and the sun of a sky, or its painted picture. Clouds
  /// and stars are left out.
  /// @param sky The sky; `enabled` is ignored.
  /// @param error The reason create_texture() would give.
  /// @return The picture, or an empty handle on failure.
  Texture3D create_reflection(const Sky3DValue& sky, Error3D& error);
  /// @brief Repaint a reflection picture after the sky changed; no allocation. An equal sky costs
  /// nothing, so it can be called every frame. While a painted sky turns slowly, every call repaints a part,
  /// so the picture follows a few calls later.
  /// @param reflection A live picture from any create_reflection().
  /// @param sky The sky; `enabled` is ignored.
  /// @param error InvalidHandle for a texture that is not a reflection picture, or a sky picture that is gone.
  /// @return false on failure.
  bool update_reflection(Texture3D reflection, const Sky3DValue& sky, Error3D& error);
  /// @brief Create a painted sky from a panorama: its middle looks along -Z, its left and right edges meet
  /// at +Z, the top row is straight up and the bottom row straight down. A picture four times as wide as high
  /// holds only the half above the horizon; below it, its last row fades into one colour.
  /// @param panorama A width that is a power of two from 16 to 2048, and a height of half or a quarter of it. Alpha is ignored.
  /// @param sky Receives the picture, and its average colours as top, middle, horizon and ground.
  /// @param error InvalidTexture for missing pixels or another size, or the reason create_texture() would give.
  /// @return The picture, or an empty handle on failure. Destroying it also takes it out of the environment.
  Texture3D create_sky_picture(const Texture3DView& panorama, Sky3DValue& sky, Error3D& error);
  /// @brief Create a shape for the clouds from a small image that repeats in both directions: black is clear sky,
  /// light grey the lit rim of a cloud and white its thick, shaded part. It is scaled to 64x64.
  /// @param image Pixels of any size up to 2048x2048; its brightness counts. Alpha is ignored.
  /// @param error InvalidTexture for missing pixels or a bad size, or the reason create_texture() would give.
  /// @return The shape for Sky3DValue::cloud_shape, or an empty handle on failure. Destroying it also takes it out
  /// of the environment.
  Texture3D create_cloud_shape(const Texture3DView& image, Error3D& error);
  /// @brief How a camera sees a sky's picture, for drawing outside render(). Used by Reprojection3D.
  /// @param sky A sky with a live picture.
  /// @param camera The camera.
  /// @param width Width of the frame in pixels.
  /// @param height Height of the frame in pixels.
  /// @param picture Receives the view; it is valid until the picture is destroyed.
  /// @return false without a live picture.
  bool view_sky_picture(const Sky3DValue& sky, const Camera3DValue& camera, int width, int height, effects::SkyPicture& picture) const noexcept;
  /// @brief Place a mesh in the scene; set its pose with set_transform.
  /// @param mesh A live mesh.
  /// @param texture A live texture, or an empty handle for untextured geometry.
  /// @param error Receives the reason on failure.
  /// @return The instance, or an empty handle on failure.
  Instance3D create_instance(Mesh3D mesh, Texture3D texture, Error3D& error);
  /// @brief Add a billboard showing a texture; place and style it with set_billboard.
  /// @param texture A live texture.
  /// @param error Receives the reason on failure.
  /// @return The billboard, or an empty handle on failure.
  Billboard3D create_billboard(Texture3D texture, Error3D& error);
  /// @brief Place and style a billboard.
  /// @param billboard A live billboard.
  /// @param transform Anchor pose in world space.
  /// @param value How it is drawn.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool set_billboard(Billboard3D billboard, const Affine3D& transform, const Billboard3DValue& value, Error3D& error);
  /// @brief Show a different texture on a billboard.
  /// @param billboard A live billboard.
  /// @param texture A live texture.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool set_billboard_texture(Billboard3D billboard, Texture3D texture, Error3D& error);
  /// @brief Same-size RGB565/alpha replacement; alpha-plane presence must match creation.
  /// Reflection pictures have their own update_reflection().
  /// Null alpha costs two bytes per pixel; nonnull costs three. No update allocation.
  /// @param texture A live texture.
  /// @param view New pixels of the same size.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool update_texture(Texture3D texture, const Texture3DView& view, Error3D& error);
  /// @brief Change an instance's texture and tint. An empty texture handle selects untextured geometry.
  /// @param instance A live instance.
  /// @param texture A live texture, or empty.
  /// @param color Tint.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool set_material(Instance3D instance, Texture3D texture, Color3D color, Error3D& error);
  /// @brief Independent per-instance lighting, texture mapping, face culling and reflection; no allocation.
  /// Invalid handles/options leave all prior state intact. Billboards are unaffected.
  /// @param instance A live instance.
  /// @param options The new options.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool set_render_options(Instance3D instance, const MeshRenderOptions3D& options, Error3D& error);
  /// @brief Set an instance's pose.
  /// @param instance A live instance.
  /// @param transform The pose; finite, positive scale and a nonzero quaternion.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool set_transform(Instance3D instance, const Transform3DValue& transform, Error3D& error);
  /// @brief Full positive-determinant affine pose, including hierarchy shear; no allocation.
  /// @param instance A live instance.
  /// @param transform The pose.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool set_affine_transform(Instance3D instance, const Affine3D& transform, Error3D& error);
  /// @brief Independent of other instances sharing this mesh. Default false; no allocation.
  /// @param instance A live instance.
  /// @param enabled true to cast directional shadows.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool set_cast_shadows(Instance3D instance, bool enabled, Error3D& error);
  /// @brief Set the camera used by render().
  /// @param camera The camera.
  /// @param error InvalidCamera for a degenerate view or projection.
  /// @return false on failure.
  bool set_camera(const Camera3DValue& camera, Error3D& error);
  /// @brief Set the single directional light.
  /// @param direction Direction the light travels; need not be normalised.
  /// @param color Light colour.
  /// @param intensity Brightness multiplier, 0 to 1000; 0 turns it off.
  /// @param error InvalidLight for a zero direction or out-of-range intensity.
  /// @return false on failure.
  bool set_directional_light(Vec3D direction, Color3D color, float intensity, Error3D& error);
  /// @brief Finite plane_y within +/-1000000, opacity [0,1]. Failure leaves state intact.
  /// @param shadows The shadow settings.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool set_directional_shadows(const DirectionalShadow3DValue& shadows, Error3D& error);
  /// @brief Choose the round shadows of the next frames; they stay until the next call. No allocation.
  /// Each one darkens only the surface it lies on: where a step or ledge ends, or something else is in
  /// front, its pixels are left alone. They are drawn after the directional shadows and before cutout
  /// billboards, and like those they change no depth. Shadows that overlap add up.
  /// @param shadows Copied; may be null when count is 0.
  /// @param count At most Config3D::max_round_shadows; 0 draws none.
  /// @param error CapacityExceeded for too many, InvalidLight for a value that is not finite, a zero
  /// normal, a radius of 0 or less, or an opacity outside 0 to 1.
  /// @return false on failure, leaving the shadows unchanged.
  bool set_round_shadows(const RoundShadow3DValue* shadows, size_t count, Error3D& error);
  /// @brief Four bounded point-light slots. Intensity zero removes that slot.
  /// @param slot 0 to 3.
  /// @param position World position.
  /// @param color Light colour.
  /// @param range Distance at which the light fades to nothing, in world units.
  /// @param intensity Brightness multiplier.
  /// @param error InvalidLight for a bad slot or value.
  /// @return false on failure.
  bool set_point_light(uint8_t slot, Vec3D position, Color3D color, float range, float intensity, Error3D& error);
  /// @brief Choose what one of the max_spot_lights3d spot lights does in the next frames; no allocation.
  /// A renderer starts with every slot switched off, and then draws exactly what it drew without them.
  /// @param slot 0 to max_spot_lights3d - 1.
  /// @param light The light; an intensity of 0 switches the slot off.
  /// @param error InvalidLight for a bad slot or value.
  /// @return false on failure.
  bool set_spot_light(uint8_t slot, const SpotLight3DValue& light, Error3D& error);
  /// @brief Scale the ambient (sky and ground fill) light on every lit mesh and billboard; no allocation.
  /// @param level 0 (no fill, unlit sides go black) to 2; a renderer starts at default_ambient3d.
  /// @param error InvalidLight for a value outside 0 to 2 or not finite.
  /// @return false on failure.
  bool set_ambient(float level, Error3D& error);
  /// @brief Reserve the memory sky, fog, weather and water need, about 60 KB. Call it while loading a
  /// scene that uses any of them; other scenes pay nothing. Calling it again changes nothing.
  /// @param error OutOfMemory when the memory cannot be allocated.
  /// @return false on failure.
  bool prepare_environment(Error3D& error);
  /// @brief Choose the sky, fog, weather and water (environment_3d.hpp) of the next frames; no allocation.
  /// Meshes and cutout billboards are drawn first, then water, clouds and sun, fog, alpha billboards and
  /// particles (which fade into the fog) and weather. A default value turns everything off. Every changed
  /// value, so also a moving cloud or a falling drop, makes set_band_reuse() draw all bands again.
  /// @param environment What surrounds the scene.
  /// @param error InvalidEnvironment for a value that is not finite or out of range, InvalidHandle for a sky
  /// picture or cloud shape from elsewhere, InvalidConfig when
  /// something is switched on before prepare_environment().
  /// @return false on failure, leaving the environment unchanged.
  bool set_environment(const Environment3DValue& environment, Error3D& error);
  /// @brief How much of the sun's disc the last render left free: meshes, cutout billboards, water, the
  /// horizon and the edge of the screen hide it, clouds and alpha billboards do not. Multiply the
  /// strength of a lens flare by it.
  /// @return From 0 to 1; 0 without a sky and after a change to the view that was not rendered yet.
  float sun_visibility() const noexcept;
  /// @brief Remove an instance; its handle becomes stale.
  /// @param instance A live instance.
  /// @param error Receives the reason on failure.
  /// @return false for an invalid handle.
  bool destroy(Instance3D instance, Error3D& error);
  /// @brief Remove a billboard; its handle becomes stale.
  /// @param billboard A live billboard.
  /// @param error Receives the reason on failure.
  /// @return false for an invalid handle.
  bool destroy(Billboard3D billboard, Error3D& error);
  /// @brief Free a mesh. Referenced resources cannot be destroyed; the operation leaves state intact.
  /// @param mesh A live mesh.
  /// @param error ResourceInUse while an instance uses it.
  /// @return false on failure.
  bool destroy(Mesh3D mesh, Error3D& error);
  /// @brief Free a texture. Referenced resources cannot be destroyed.
  /// @param texture A live texture.
  /// @param error ResourceInUse while an instance or billboard uses it, also as a reflection.
  /// @return false on failure.
  bool destroy(Texture3D texture, Error3D& error);
  /// @brief Clears owned instances, billboards and resources, invalidating their handles.
  void clear() noexcept;
  /// @brief Draw every live instance and billboard.
  /// @param destination An RGB565 surface of at least render_width() x render_height().
  /// @param error Receives the reason on failure.
  /// @return false, leaving the destination unchanged, on failure.
  bool render(blit::Surface& destination, Error3D& error);
  /// @brief Mesh-only prepared view. Other live instances and all billboards are excluded.
  /// Invalid handles leave the destination unchanged; an empty list draws the background only.
  /// @param destination An RGB565 surface of at least render_width() x render_height().
  /// @param instances Instances to draw.
  /// @param count Entries in instances.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool render_instances(blit::Surface& destination, const Instance3D* instances, size_t count, Error3D& error);
  /// @brief Shared mesh/cutout depth, then center-depth-sorted alpha without depth writes.
  /// Alpha uses straight 8-bit coverage with RGB565 channel rounding; intersecting
  /// translucent quads have the usual object-sorted transparency limitation.
  /// @param destination An RGB565 surface of at least render_width() x render_height().
  /// @param instances Instances to draw.
  /// @param count Entries in instances.
  /// @param billboards Billboards to draw.
  /// @param billboard_count Entries in billboards.
  /// @param error Receives the reason on failure.
  /// @return false on failure.
  bool render_scene(blit::Surface& destination, const Instance3D* instances, size_t count,
                    const Billboard3D* billboards, size_t billboard_count, Error3D& error);
  /// @brief Reserve what drawing particles needs: about 13 KB plus 130 bytes for each particle, 350 for each
  /// picture and 170 for each triangle. Call it while loading. Another call can raise the numbers and
  /// replaces the pixel limit.
  /// @param limits How many particles, pictures, meshes and pixels one frame may have.
  /// @param error InvalidConfig for more than the limits allow, OutOfMemory when it cannot be allocated.
  /// @return false on failure.
  bool prepare_particles(const ParticleLimits3D& limits, Error3D& error);
  /// @brief Choose the particles of the next frames; they are copied and nothing is allocated. Every
  /// render draws them until the next call. They are hidden by meshes and cutout billboards, sorted
  /// together with alpha billboards by distance, fade into fog and where they meet a surface, and
  /// neither cast shadows nor receive light.
  /// @param particles The particles in any order; null with a count of 0.
  /// @param count How many.
  /// @param error CapacityExceeded for more than prepare_particles() reserved, InvalidTransform for a
  /// value that is not finite or a negative radius.
  /// @return false on failure, leaving the particles unchanged.
  bool set_particles(const Particle3DValue* particles, size_t count, Error3D& error);
  /// @brief Choose the particles, see-through pictures and see-through meshes (particle_list_3d.hpp) of the
  /// next frames, as above. The values are copied. The pixels, vertices and indices they point to are not:
  /// keep those unchanged until the next call. Flat pictures and meshes are never drawn smaller to stay
  /// within the pixel limit; they only leave less of it to the others.
  /// @param list What to draw.
  /// @param error As above, and InvalidTexture for a picture whose size is not a power of two or whose part
  /// lies outside it, InvalidMesh for indices that do not form triangles.
  /// @return false on failure, leaving everything unchanged.
  bool set_particles(const ParticleList3D& list, Error3D& error);
  /// @brief Opt-in full-frame depth copy, e.g. for image-based reprojection. Enabling allocates
  /// render_width()*render_height() uint16_t values; each render then also copies every band's
  /// depth (2 bytes per pixel). Disabling frees the buffer.
  /// @param enabled true to capture.
  /// @param error OutOfMemory when the buffer cannot be allocated.
  /// @return false on failure, leaving capture unchanged.
  bool set_depth_capture(bool enabled, Error3D& error);
  /// @brief Depth of the last render, row stride render_width(). Each value is
  /// 32766 * near_plane / view depth (larger is nearer, linear in screen space); 0 means no
  /// surface (background). Meshes and cutout billboards write depth; alpha billboards and
  /// ground shadows leave it unchanged. The highest bit is set where something with held_in_front shows; the
  /// rest is then its own depth, or 0 where only something see-through is held.
  /// All zero before the first render; unspecified after a failed one.
  /// @return Null while capture is disabled.
  const uint16_t* depth_capture() const noexcept;
  /// @brief The rows of the last render that something with held_in_front can show in.
  /// @param first Receives the first row.
  /// @param end Receives the row after the last one; equal to `first` when nothing was held.
  void held_rows(int& first, int& end) const noexcept;
  /// @brief Opt-in reuse of unchanged horizontal bands, for fixed cameras, menus, dialogue and paused
  /// scenes. The image and the captured depth are identical with it on or off. Enabling allocates
  /// render_width()*render_height() uint16_t values outside Config3D::resource_budget_bytes; render()
  /// itself never allocates. Disabling frees them. Call it while preparing a scene, not every frame.
  ///
  /// A band is drawn as usual after a change, kept on its second identical frame and copied from then
  /// on. A camera, light, ambient or shadow-setting change redraws every band and needs one more frame
  /// before reuse starts again. update_texture() and update_dynamic_mesh() count as changes even when
  /// the new data is equal, so skip those calls for content that did not change.
  /// @param enabled true to reuse bands.
  /// @param error OutOfMemory when the pixels cannot be allocated.
  /// @return false on failure, leaving reuse off.
  bool set_band_reuse(bool enabled, Error3D& error);
  /// @brief How many threads draw a frame: BLIT3D_RENDER_THREADS of this build.
  /// @return 1 or 2.
  static int lanes() noexcept;
  /// @brief Run one task twice at the same time, on this thread and on the second render thread, and
  /// wait for both. Scene3D uses it for screen effects over a finished frame. With one lane the two runs
  /// follow each other. Call it between renders, from the thread that renders, never from a task.
  /// @param task Called with `context` and the lane: 0 on this thread, 1 on the other. It must not
  /// throw, and neither run may write anything the other one uses.
  /// @param context Passed to both runs.
  void run_on_lanes(void (*task)(void* context, int lane), void* context) noexcept;
  /// @brief Current counters.
  /// @return A copy of the stats.
  Stats3D stats() const noexcept;
private:
  Renderer3D();
  bool render_view(blit::Surface& destination, const Instance3D* instances, size_t count,
                   const Billboard3D* billboards, size_t billboard_count, bool all, Error3D& error);
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// @brief Select a hires RGB565 screen at the compiled 3D screen size (Renderer3D::screen_width/height),
/// which is the render size unless the build has a guard band or an output scale.
/// @return False, after logging the failure once, if the port cannot provide that screen.
bool set_screen_mode_3d();
BLIT3D_VARIANT_END
}
