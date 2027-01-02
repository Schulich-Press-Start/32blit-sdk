#pragma once

#include "registry.hpp"
#include "component_choices_3d.hpp"
// CPU value types only; no renderer or HAL linkage.
#include "../three_d/three_d.hpp"
#include "../three_d/environment_3d.hpp"

namespace sdk {
  /// @brief 3D pose: position in world units (metres), rotation as a quaternion stored x, y, z, w
  /// (normalised on use), and scale per local axis. Local to Parent3D when the entity has one.
  struct Transform3D {
    /// @brief Position in world units.
    float x = 0, y = 0, z = 0;
    /// @brief Rotation quaternion.
    float rotation_x = 0, rotation_y = 0, rotation_z = 0, rotation_w = 1;
    /// @brief Scale on each local axis; positive.
    float scale_x = 1, scale_y = 1, scale_z = 1;
  };
  /** @var Transform3D::y
      @brief Position on the y axis in world units. */
  /** @var Transform3D::z
      @brief Position on the z axis in world units. */
  /** @var Transform3D::rotation_y
      @brief Rotation quaternion y component. */
  /** @var Transform3D::rotation_z
      @brief Rotation quaternion z component. */
  /** @var Transform3D::rotation_w
      @brief Rotation quaternion w component; (0, 0, 0, 1) is no rotation. */
  /** @var Transform3D::scale_y
      @brief Scale on the local y axis; positive. */
  /** @var Transform3D::scale_z
      @brief Scale on the local z axis; positive. */

  /// @brief Makes this entity's Transform3D local to another entity's.
  struct Parent3D {
    /// @brief The parent; an invalid handle means world space.
    Entity parent{};
  };

  /// @brief Draws a mesh asset with a material at the entity's Transform3D.
  struct MeshRenderer3D {
    /// @brief Project-relative mesh asset.
    char mesh[path_field_size] = {};
    /// @brief Project-relative material asset.
    char material[path_field_size] = {};
    /// @brief Draw at all.
    bool visible = true;
    /// @brief Cast directional ground shadows.
    bool cast_shadows = false;
    /// @brief Face shading.
    LightingMode3D lighting = LightingMode3D::Gouraud;
    /// @brief How textures follow perspective.
    TextureMapping3D texture_mapping = TextureMapping3D::Perspective;
    /// @brief Draw back faces too.
    bool double_sided = true;
    /// @brief Texture sampling.
    TextureFilter3D filter = TextureFilter3D::Nearest;
    /// @brief Tint multiplied with the material colour, 0 to 255 per channel; white keeps the material colour.
    uint32_t r = 255, g = 255, b = 255;
    /// @brief Draw the texture; false shows only the material colour, tint and vertex colours.
    bool textured = true;
    /// @brief Project-relative texture image to draw instead of the material's, or empty for the material's.
    /// A runtime change must name a texture the scene already loaded (see Scene3D::preload_texture).
    char texture[path_field_size] = {};
    /// @brief Multiply the mesh's vertex colours in; false draws the mesh as if every vertex were white.
    bool vertex_colors = true;
    /// @brief Shiny metal: what the surface mirrors. Material keeps each material's own setting. The
    /// picture is prepared in advance, so other objects never appear in it. A runtime change must name
    /// a look the scene already loaded (see Scene3D::preload_reflection).
    ReflectionLook3D reflection = ReflectionLook3D::Material;
    /// @brief Project-relative panorama that the Picture look mirrors; the other looks ignore it.
    char reflection_picture[path_field_size] = {};
    /// @brief How much of the surface is mirror, from 0 to 1; multiplies the material's strength. The
    /// rest shows the surface's own colour and texture.
    float reflection_strength = 1;
    /// @brief Tint multiplied with what the surface mirrors, 0 to 255 per channel.
    uint32_t reflection_r = 255, reflection_g = 255, reflection_b = 255;
    /// @brief For a gun, sword or torch the player carries in a first-person game: walls and everything else in
    /// the world never cover the mesh, and it stays where it is. Everything below the entity in the Parent3D
    /// hierarchy is held as well: meshes, sprites, UI panels, decals and effects, but not light beams. Held
    /// things hide each other as usual. A Flat camera ignores it.
    bool held_in_front = false;
  };
  /** @var MeshRenderer3D::g
      @brief Green tint, 0 to 255. */
  /** @var MeshRenderer3D::b
      @brief Blue tint, 0 to 255. */
  /** @var MeshRenderer3D::reflection_g
      @brief Green tint of the reflection, 0 to 255. */
  /** @var MeshRenderer3D::reflection_b
      @brief Blue tint of the reflection, 0 to 255. */

  /// @brief A camera looking along -Z of the entity's pose, with perspective or flat.
  struct Camera3D {
    /// @brief Vertical field of view in degrees, and clip distances in world units. Of a Flat camera `fov`
    /// only sets how much of the sky shows.
    float fov = 60, near_plane = .1f, far_plane = 100;
    /// @brief The scene renders through its one active camera.
    bool active = true;
    /// @brief Perspective, or Flat (orthographic): everything keeps its size whatever its distance.
    Projection3D projection = Projection3D::Perspective;
    /// @brief World units between the top and the bottom of the picture of a Flat camera.
    float view_height = 10;
    /// @brief Draw a Flat camera's view from the nearest whole pixel, so that what stands still does not shimmer
    /// while the camera moves. What a CameraRig3D follows, or the object that carries the camera, stays
    /// steady too. If your own code moves the camera after a character, that character can shake by up to a
    /// pixel: use CameraRig3D, or switch this off.
    bool pixel_snap = true;
  };
  /** @var Camera3D::near_plane
      @brief Distance of the near clip plane in world units. */
  /** @var Camera3D::far_plane
      @brief Distance of the far clip plane in world units. */

  /// @brief A directional light shines along -Z of its pose; a point light radiates from its position; a spot
  /// light is a cone from its position along -Z, as in SpotLight3DValue.
  enum class LightKind3D : uint32_t { Directional = 0, Point = 1, Spot = 2 };

  /// @brief A directional, point or spot light at the entity's Transform3D. A scene can hold any number of point
  /// and spot lights; each frame the four strongest point lights and the max_spot_lights3d strongest spot lights
  /// that can reach the view are drawn.
  struct Light3D {
    /// @brief Directional, point or spot.
    LightKind3D kind = LightKind3D::Directional;
    /// @brief Colour, 0 to 255 per channel.
    uint32_t r = 255, g = 255, b = 255;
    /// @brief Brightness multiplier, and a point or spot light's reach in world units.
    float intensity = 1, range = 10;
    /// @brief Contribute light at all.
    bool enabled = true;
    /// @brief A directional light casts ground shadows.
    bool cast_shadows = false;
    /// @brief Exact height of the floor that receives shadows, in world units, and shadow opacity from 0 to 1.
    float shadow_plane_y = 0, shadow_opacity = .3f;
    /// @brief Scene-wide ambient (sky and ground fill) level from 0 to 2, read from the enabled directional light.
    float ambient = default_ambient3d;
    /// @brief Width of a spot light's cone in degrees, and how much of it fades toward the edge, from 0 to 1.
    float angle = 40, softness = .5f;
  };
  /** @var Light3D::softness
      @brief How much of a spot light's cone fades toward its edge, from 0 (sharp) to 1 (from the middle). */
  /** @var Light3D::g
      @brief Green, 0 to 255. */
  /** @var Light3D::b
      @brief Blue, 0 to 255. */
  /** @var Light3D::range
      @brief A point or spot light's reach in world units. */
  /** @var Light3D::shadow_opacity
      @brief Shadow opacity from 0 to 1. */

  /// @brief A soft round shadow on the ground below this entity, for characters and pickups. It finds
  /// the highest Collider3D below, lies flat against stairs and slopes, and fades with height. Over a
  /// gap it drops to whatever lies below, and with nothing within max_height there is none. It needs no
  /// light. The entity's own collider is ignored, and a limp Ragdoll3D carries its shadow along.
  struct RoundShadow3D {
    /// @brief Draw the shadow. An entity whose MeshRenderer3D is not visible has none either.
    bool visible = true;
    /// @brief Distance from the middle to where the shadow has faded out, in metres. Scales with the entity.
    float radius = .5f;
    /// @brief Darkness in the middle while the entity stands on the ground, 0 to 1.
    float opacity = .5f;
    /// @brief Height above the ground at which the shadow is gone, in metres. It fades on the way up.
    float max_height = 4;
    /// @brief Height of the lowest point of the model above the entity's position, in its own units. 0 for a
    /// character that stands on its position; -0.5 for a ball 1 metre wide around it.
    float feet_y = 0;
    /// @brief The collider categories the shadow falls on, one bit per category. The default is all of them.
    uint32_t collision_mask = UINT32_MAX;
  };

  /// @brief Constant motion applied from Update, never from Render.
  struct Motion3D {
    /// @brief Translation in metres per second.
    float velocity_x = 0, velocity_y = 0, velocity_z = 0;
    /// @brief Local XYZ angular velocity in degrees per second.
    float angular_x = 0, angular_y = 0, angular_z = 0;
    /// @brief Apply the motion at all.
    bool enabled = true;
  };
  /** @var Motion3D::velocity_y
      @brief Translation along y in metres per second. */
  /** @var Motion3D::velocity_z
      @brief Translation along z in metres per second. */
  /** @var Motion3D::angular_y
      @brief Angular velocity around the local y axis in degrees per second. */
  /** @var Motion3D::angular_z
      @brief Angular velocity around the local z axis in degrees per second. */

  /// @brief Animated sprite asset drawn as a billboard in world units; billboard overrides orientation only.
  struct Sprite3D {
    /// @brief Project-relative sprite descriptor stem and clip name.
    char asset[path_field_size] = {}, clip[string_field_size] = {};
    /// @brief Size in world units, and pivot as a fraction of the size.
    float width = 1, height = 1, pivot_x = .5f, pivot_y = 0;
    /// @brief How it turns toward the camera.
    BillboardMode3D billboard = BillboardMode3D::AxialY;
    /// @brief Draw at all, mirror horizontally, apply scene lighting.
    bool visible = true, flip_x = false, lit = false;
    /// @brief Tint and opacity, 0 to 255.
    uint32_t r = 255, g = 255, b = 255, opacity = 255;
    /// @brief How coverage is applied.
    BillboardBlend3D blend = BillboardBlend3D::Cutout;
    /// @brief Coverage below which Cutout discards a texel, 0 to 255.
    uint32_t alpha_cutoff = 128;
    /// @brief PixelArt samples a bounded footprint instead of the nearest texel.
    TextureFilter3D filter = TextureFilter3D::Nearest;
    /// @brief Normalized fraction removed from the original frame's bottom.
    float clip_bottom = 0;
  };
  /** @var Sprite3D::clip
      @brief Name of the clip to play. */
  /** @var Sprite3D::height
      @brief Height in world units. */
  /** @var Sprite3D::pivot_x
      @brief Horizontal pivot as a fraction of the width. */
  /** @var Sprite3D::pivot_y
      @brief Vertical pivot as a fraction of the height. */
  /** @var Sprite3D::flip_x
      @brief Mirror the frame horizontally. */
  /** @var Sprite3D::lit
      @brief Apply scene lighting. */
  /** @var Sprite3D::g
      @brief Green tint, 0 to 255. */
  /** @var Sprite3D::b
      @brief Blue tint, 0 to 255. */
  /** @var Sprite3D::opacity
      @brief Opacity, 0 to 255. */

  /// @brief An existing .ui.json layout on a world-space surface; the game owns its actions.
  struct Ui3D {
    /// @brief Project-relative .ui.json layout.
    char asset[path_field_size] = {};
    /// @brief Size in world units, and pivot as a fraction of the size.
    float width = 2, height = 1, pivot_x = .5f, pivot_y = .5f;
    /// @brief How it turns toward the camera.
    BillboardMode3D billboard = BillboardMode3D::Fixed;
    /// @brief Draw at all, accept pointer and navigation input, apply scene lighting.
    bool visible = true, interactive = true, lit = false;
    /// @brief Opacity, 0 to 255.
    uint32_t opacity = 255;
    /// @brief How coverage is applied.
    BillboardBlend3D blend = BillboardBlend3D::Alpha;
    /// @brief Coverage below which Cutout discards a texel, 0 to 255.
    uint32_t alpha_cutoff = 128;
  };
  /** @var Ui3D::height
      @brief Height in world units. */
  /** @var Ui3D::pivot_x
      @brief Horizontal pivot as a fraction of the width. */
  /** @var Ui3D::pivot_y
      @brief Vertical pivot as a fraction of the height. */
  /** @var Ui3D::interactive
      @brief Accept pointer and navigation input. */
  /** @var Ui3D::lit
      @brief Apply scene lighting. */

  /// @brief A box of the level a camera can be inside, used to decide what may be drawn.
  /// A zone is purely spatial: any other system that wants to know whether a room is on
  /// screen adds its own component to the same entity and asks the scene, so the zone
  /// itself never grows lighting, audio or gameplay fields. Scene3D draws only the zones the
  /// camera can reach through open portals; docs/3DPerformance.md has the cost and the gain.
  struct Zone3D {
    /// @brief Half-extents in world units, so the box is 2x half_x wide, tall and deep.
    float half_x = 4, half_y = 2, half_z = 4;
    /// @brief Draw whatever this zone holds even when no portal path reaches it.
    /// A scene's courtyard, sky and any other outdoor region need this, because an
    /// outside camera has no containing zone and therefore reaches nothing.
    bool always_visible = false;
  };
  /** @var Zone3D::half_x
      @brief Half-extent on x in world units; positive. */
  /** @var Zone3D::half_y
      @brief Half-extent on y in world units; positive. */
  /** @var Zone3D::half_z
      @brief Half-extent on z in world units; positive. */
  /** @var Zone3D::always_visible
      @brief Stay drawn whatever the portal pass decides. */

  /// @brief A doorway between two Zone3D entities; the only way a zone gets reached.
  /// The entity's Transform3D gives the opening's centre, and its rotation gives the
  /// plane the opening lies in, so a wall running across a room's mouth is one entity.
  struct Portal3D {
    /// @brief The zone the camera can already see, and the zone this opening leads to.
    /// Either may be invalid, which leaves that side unzoned.
    Entity zone_a{}, zone_b{};
    /// @brief Opening size in world units, centred on the entity.
    float width = 2, height = 2;
    /// @brief Open, so the far zone may be reached; false seals it. Live-mutable at
    /// runtime for a door, and toggling allocates nothing.
    bool open = true;
  };
  /** @var Portal3D::zone_a
      @brief First zone. */
  /** @var Portal3D::zone_b
      @brief Zone on the far side of the opening. */
  /** @var Portal3D::width
      @brief Opening width in world units; positive. */
  /** @var Portal3D::height
      @brief Opening height in world units; positive. */
  /** @var Portal3D::open
      @brief Reachable in both directions. */

  /// @brief How a CameraRig3D holds its camera: at the character's eyes, or behind it on a pivot.
  enum class CameraRigMode3D : uint32_t { FirstPerson = 0, ThirdPersonOrbit = 1 };

  /// @brief Keeps a Camera3D on a character and aims it, so a game only reads input into yaw and pitch.
  /// Put it on the entity that already carries the scene's active Camera3D and name the character it
  /// follows. update() writes the camera's Transform3D from the rig, so the next render draws through
  /// the new view and nothing in the game has to build a quaternion, resolve a wall or ease a camera.
  /// FirstPerson puts the eye at the character's feet plus eye_height and turns with yaw and pitch.
  /// ThirdPersonOrbit swings the eye around the character at orbit_distance, and with collide_walls it
  /// pulls in to the nearest wall instead of letting the level come between the player and the view -
  /// the push-in is a sphere_cast_3d against the colliders the camera's own query mask selects, so a
  /// mesh the level forgot to give a Collider3D is not a wall to the camera either.
  /// smoothing eases the eye towards where the rig asks for it, in 1/s; 0 snaps, which is what an
  /// author who wants no lag sets, and a Slice A first-person view is usually 0.
  struct CameraRig3D {
    /// @brief FirstPerson or ThirdPersonOrbit.
    CameraRigMode3D mode = CameraRigMode3D::FirstPerson;
    /// @brief The character this view follows. Empty in FirstPerson means the camera's own
    /// Transform3D is the anchor, so a level that already pins the camera to the player works too.
    Entity target{};
    /// @brief Look angle around the vertical axis, in degrees; the game writes controller or mouse input here.
    float yaw = 0;
    /// @brief Look angle up and down, in degrees, clamped to min_pitch and max_pitch.
    float pitch = 0;
    /// @brief Lowest pitch in degrees; -90 looks straight down.
    float min_pitch = -80;
    /// @brief Highest pitch in degrees; 90 looks straight up.
    float max_pitch = 80;
    /// @brief Eye height above the character's feet, in world units.
    float eye_height = 1.4f;
    /// @brief Distance behind the character in ThirdPersonOrbit, in world units.
    float orbit_distance = 3.5f;
    /// @brief How quickly the eye reaches where the rig asks for it, in 1/s; 0 snaps to it.
    float smoothing = 12;
    /// @brief Pull the eye in to the nearest wall instead of drawing the level in front of the player.
    bool collide_walls = true;
    /// @brief Run the rig at all. False leaves the camera exactly where the game or an author put it.
    bool enabled = true;
  };
/** @var CameraRig3D::yaw
    @brief Look angle around the vertical axis in degrees. */
/** @var CameraRig3D::pitch
    @brief Look angle up and down in degrees, clamped to min_pitch and max_pitch. */
/** @var CameraRig3D::min_pitch
    @brief Lowest allowed pitch in degrees. */
/** @var CameraRig3D::max_pitch
    @brief Highest allowed pitch in degrees. */
/** @var CameraRig3D::eye_height
    @brief Eye height above the followed character's feet, in world units. */
/** @var CameraRig3D::orbit_distance
    @brief Pivot distance for ThirdPersonOrbit, in world units. */
/** @var CameraRig3D::smoothing
    @brief Ease rate in 1/s; 0 snaps the eye to where the rig asks for it. */
/** @var CameraRig3D::collide_walls
    @brief Pull the eye in to the nearest wall in ThirdPersonOrbit. */
/** @var CameraRig3D::enabled
    @brief Run the rig at all. */

  /// @brief Distance-swapped meshes for one MeshRenderer3D, so distant geometry costs less.
  /// A level authored at one level of detail draws a 200-triangle barrel at forty metres and
  /// at four metres. This component names the cheaper meshes and how far away they start, on
  /// the same entity as the MeshRenderer3D whose `mesh` is the nearest (finest) version. All
  /// the meshes are loaded when the scene loads, so switching is a handle swap: no file is
  /// read, nothing is allocated and no instance is rebuilt while the game runs. The distance
  /// is from the frame's camera to the entity, so it works outdoors as well as indoors, and
  /// independently of Zone3D.
  struct Lod3D {
    /// @brief Distance in metres past which mesh_1 is drawn instead of MeshRenderer3D::mesh.
    float dist_1 = 20;
    /// @brief Distance in metres past which mesh_2 is drawn instead of mesh_1.
    float dist_2 = 60;
    /// @brief Project-relative mesh used from dist_1 to dist_2; empty keeps the nearest mesh.
    char mesh_1[path_field_size] = {};
    /// @brief Project-relative mesh used beyond dist_2; empty keeps mesh_1.
    char mesh_2[path_field_size] = {};
  };
  /** @var Lod3D::dist_1
      @brief Distance in metres past which mesh_1 replaces MeshRenderer3D::mesh; positive. */
  /** @var Lod3D::dist_2
      @brief Distance in metres past which mesh_2 replaces mesh_1; greater than dist_1. */
  /** @var Lod3D::mesh_1
      @brief Mesh drawn from dist_1 to dist_2; empty means the nearest mesh is kept. */
  /** @var Lod3D::mesh_2
      @brief Mesh drawn beyond dist_2; empty means mesh_1 is kept. */

  /// @brief A flat textured quad stuck to the surface it is placed on: scorch marks, footprints,
  /// bullet hits, signs and decals on the ground. The entity's Transform3D places it - the quad
  /// lies in the entity's local XY plane, its front facing local +Z - so putting one on a wall is
  /// a rotation, not a special case. The image's own alpha is the coverage: a texel below
  /// alpha_cutoff is dropped, so a scorch mark can be any silhouette instead of a rectangle.
  /// Decals draw through the same billboard path sprites use, so their price is the measured
  /// billboard price (docs/3DPerformance.md), and they follow Zone3D visibility like any draw.
  struct Decal3D {
    /// @brief Project-relative PNG/JPEG image; its alpha channel is the decal's coverage.
    char texture[path_field_size] = {};
    /// @brief Size in world units, and pivot as a fraction of the size.
    float width = 0.5f, height = 0.5f, pivot_x = .5f, pivot_y = .5f;
    /// @brief Draw at all, apply scene lighting.
    bool visible = true, lit = false;
    /// @brief Tint and opacity, 0 to 255.
    uint32_t r = 255, g = 255, b = 255, opacity = 255;
    /// @brief Coverage below which a texel is dropped.
    uint32_t alpha_cutoff = 128;
    /// @brief How coverage is applied.
    BillboardBlend3D blend = BillboardBlend3D::Cutout;
    /// @brief Texture sampling.
    TextureFilter3D filter = TextureFilter3D::Nearest;
    /// @brief Distance in world units the quad floats out of the surface along its front, so it
    /// cannot z-fight with the wall or floor it was placed on.
    float depth_bias = 0.01f;
  };
  /** @var Decal3D::texture
      @brief Project-relative image path; the alpha channel becomes billboard coverage. */
  /** @var Decal3D::height
      @brief Height in world units. */
  /** @var Decal3D::pivot_x
      @brief Horizontal pivot as a fraction of the width. */
  /** @var Decal3D::pivot_y
      @brief Vertical pivot as a fraction of the height. */
  /** @var Decal3D::lit
      @brief Apply scene lighting. */
  /** @var Decal3D::g
      @brief Green tint, 0 to 255. */
  /** @var Decal3D::b
      @brief Blue tint, 0 to 255. */
  /** @var Decal3D::opacity
      @brief Opacity, 0 to 255. */
  /** @var Decal3D::alpha_cutoff
      @brief Coverage below which Cutout discards a texel. */
  /** @var Decal3D::depth_bias
      @brief Metres the quad floats out of the surface along its front. */

  /// @brief A prepared PCM voice placed by the entity's Transform3D.
  struct AudioEmitter3D {
    /// @brief Project-relative PCM WAV. An empty path produces no sound.
    char clip[path_field_size] = {};
    /// @brief Distance in metres before falloff begins.
    float min_distance = 1.5f;
    /// @brief Distance in metres where the voice becomes inaudible.
    float max_distance = 18;
    /// @brief Gain from zero to one.
    float volume = 1;
    /// @brief Repeat the clip until stopped.
    bool loop = false;
    /// @brief Start the clip after a successful scene load.
    bool play_on_start = false;
    /// @brief Use distance, room occlusion and stereo pan; otherwise play centered at volume.
    bool spatial = true;
  };

  /// @brief Optional acoustic settings on the same entity as a Zone3D.
  struct AudioZone3D {
    /// @brief Gain multiplier for spatial voices when the room is not visible, from zero to one.
    float occlusion_damp = .45f;
  };

  /// @brief A sky with sun, moon, stars and clouds whose look follows the time of day. One per scene, on
  /// the camera or on an entity without a parent. It needs no Transform3D.
  struct Sky3D {
    /// @brief Draw the sky; false shows the background colour and leaves the light alone.
    bool enabled = true;
    /// @brief Time of day in hours, 0 to 24. While day_seconds is above 0 the scene advances it.
    float time = 10;
    /// @brief Seconds a whole day takes; 0 stops the clock.
    float day_seconds = 0;
    /// @brief Direction the sun sets in, in degrees about y: 0 is -z, positive turns left.
    float sunset_yaw = 0;
    /// @brief Cloud cover from 0 to 1; 0 costs nothing. Above about half the sky turns grey.
    float clouds = .35f;
    /// @brief Cloud speed multiplier; 0 holds them still, and a negative speed reverses them.
    float cloud_speed = 1;
    /// @brief Let the time of day set the directional light's direction and colour. Its intensity, ambient
    /// level and shadow opacity are then multiplied by what suits the time.
    bool drive_light = true;
    /// @brief Strength of the glare from looking at the sun, 0 to 1.
    float lens_flare = 0;
    /// @brief Red part of the upper sky's tint, 0 to 255. White keeps every colour below as it is, and a
    /// strong colour replaces it; the time of day still sets the brightness.
    uint32_t sky_r = 255;
    /// @brief Green part of the upper sky's tint, 0 to 255.
    uint32_t sky_g = 255;
    /// @brief Blue part of the upper sky's tint, 0 to 255.
    uint32_t sky_b = 255;
    /// @brief Red part of the horizon's tint, 0 to 255. Fog with use_sky_color follows it.
    uint32_t horizon_r = 255;
    /// @brief Green part of the horizon's tint, 0 to 255.
    uint32_t horizon_g = 255;
    /// @brief Blue part of the horizon's tint, 0 to 255.
    uint32_t horizon_b = 255;
    /// @brief Red part of the clouds' tint, 0 to 255.
    uint32_t cloud_r = 255;
    /// @brief Green part of the clouds' tint, 0 to 255.
    uint32_t cloud_g = 255;
    /// @brief Blue part of the clouds' tint, 0 to 255.
    uint32_t cloud_b = 255;
    /// @brief Red part of the tint of the clouds' thick, shaded parts, 0 to 255. It comes on top of the clouds' tint.
    uint32_t cloud_shade_r = 255;
    /// @brief Green part of the shaded parts' tint, 0 to 255.
    uint32_t cloud_shade_g = 255;
    /// @brief Blue part of the shaded parts' tint, 0 to 255.
    uint32_t cloud_shade_b = 255;
    /// @brief Size of the clouds, 0.1 to 4; 1 is normal. Small clouds repeat in a visible pattern.
    float cloud_size = 1;
    /// @brief How soft the clouds' edges are: 1 is normal, and 0 is a cartoon with one lit and one shaded tone.
    float cloud_softness = 1;
    /// @brief How much small detail the clouds have, 0 to 1; 0.5 is normal.
    float cloud_detail = .5f;
    /// @brief The clouds' own shape, or empty for the built-in one: a small image that repeats in both directions.
    /// Black is clear sky, light grey the lit rim of a cloud and white its thick, shaded part.
    char cloud_picture[path_field_size] = {};
    /// @brief Red part of the tint below the horizon, where no mesh covers it, 0 to 255.
    uint32_t ground_r = 255;
    /// @brief Green part of the tint below the horizon, where no mesh covers it, 0 to 255.
    uint32_t ground_g = 255;
    /// @brief Blue part of the tint below the horizon, where no mesh covers it, 0 to 255.
    uint32_t ground_b = 255;
    /// @brief A painted sky, or empty: a panorama twice as wide as high, like MeshRenderer3D::reflection_picture, or
    /// its upper half, four times as wide as high. It replaces the colours, sun, moon, stars and, without
    /// picture_clouds, the clouds. The time still sets the light and the place of the lens flare. To switch while the game runs, see
    /// Scene3D::preload_sky_picture.
    char picture[path_field_size] = {};
    /// @brief Blend the picture's pixels instead of showing them as squares; slower.
    bool picture_smooth = false;
    /// @brief Turns the picture about y, in degrees: at 0 its middle is at -z, positive turns left.
    float picture_yaw = 0;
    /// @brief How fast the picture turns, in degrees per second; positive turns left.
    float picture_speed = 0;
    /// @brief Draw the moving clouds over the picture too, with everything that is set for clouds. Above
    /// about half cover they dim the light, but not the picture.
    bool picture_clouds = false;
  };

  /// @brief Fog that thickens with the distance from the camera. One per scene, on the camera or on an
  /// entity without a parent. It needs no Transform3D.
  struct Fog3D {
    /// @brief Draw the fog.
    bool enabled = true;
    /// @brief Distance in metres where fog begins.
    float start = 10;
    /// @brief Distance in metres where fog hides everything; more than start.
    float end = 40;
    /// @brief Red part of the fog colour, 0 to 255.
    uint32_t r = 150;
    /// @brief Green part of the fog colour, 0 to 255.
    uint32_t g = 165;
    /// @brief Blue part of the fog colour, 0 to 255.
    uint32_t b = 180;
    /// @brief Use the sky's horizon colour instead, when the scene has an enabled Sky3D.
    bool use_sky_color = true;
    /// @brief Do not draw meshes that lie completely past end. Tall ones then vanish against a sky.
    bool skip_hidden = false;
  };

  /// @brief Rain or snow around the camera. One per scene, on the camera or on an entity without a
  /// parent. It stops while the camera is inside a Zone3D that is not always_visible.
  struct Weather3D {
    /// @brief Let it rain or snow.
    bool enabled = true;
    /// @brief Rain or snow.
    WeatherKind3D kind = WeatherKind3D::Rain;
    /// @brief How many drops fall, 0 to 1.
    float amount = .5f;
    /// @brief Wind along world x in metres per second.
    float wind_x = 0;
    /// @brief Wind along world z in metres per second.
    float wind_z = 0;
  };

  /// @brief A soft shaft of light along the entity's -y axis, or its -z axis with `forward`. It lights nothing;
  /// add a Light3D for that.
  struct LightBeam3D {
    /// @brief Draw the beam.
    bool visible = true;
    /// @brief Length in metres.
    float length = 3;
    /// @brief Width at the lamp in metres.
    float start_width = .3f;
    /// @brief Width at the far end in metres.
    float end_width = 1;
    /// @brief Red part of the beam's colour, 0 to 255.
    uint32_t r = 255;
    /// @brief Green part of the beam's colour, 0 to 255.
    uint32_t g = 244;
    /// @brief Blue part of the beam's colour, 0 to 255.
    uint32_t b = 214;
    /// @brief Brightness, 0 to 1.
    float strength = .5f;
    /// @brief Shine along the entity's -z axis, where a spot Light3D on the same entity shines, instead of down.
    bool forward = false;
  };

  /// @brief A level sheet of water that mirrors the sky and sun, centred on the entity. A scene may have
  /// max_water3d of them. Only the turn about y is used; any tilt is ignored.
  struct Water3D {
    /// @brief Draw the water.
    bool visible = true;
    /// @brief An ellipse instead of a rectangle.
    bool round = false;
    /// @brief Size along the entity's x axis in metres.
    float size_x = 4;
    /// @brief Size along the entity's z axis in metres.
    float size_z = 4;
    /// @brief Red part of the water's colour, 0 to 255.
    uint32_t r = 54;
    /// @brief Green part of the water's colour, 0 to 255.
    uint32_t g = 130;
    /// @brief Blue part of the water's colour, 0 to 255.
    uint32_t b = 163;
    /// @brief How much shows through the water, 0 to 1.
    float clarity = .3f;
    /// @brief How much the water mirrors the sky, 0 to 1.
    float reflection = .6f;
    /// @brief How rough the surface is, 0 to 1.
    float ripples = .5f;
    /// @brief Ripple speed multiplier; 0 holds them still.
    float speed = 1;
  };

  /// @brief Grade the rendered 3D image before the game's screen UI is drawn.
  struct PostFx3D {
    /// @brief Apply post effects; false leaves every pixel unchanged.
    bool enabled = true;
    /// @brief Spread bright texels into a soft glow.
    bool bloom_enabled = false;
    /// @brief Minimum brightness for bloom, from zero to one.
    float bloom_threshold = .78f;
    /// @brief Gain of the blurred highlights, from zero to four.
    float bloom_intensity = .5f;
    /// @brief Whole-image colour gain, from zero to eight.
    float exposure = 1;
    /// @brief Strength of darkening toward the screen edges, from zero to one.
    float vignette = 0;
    /// @brief Red channel multiplier, 0 to 255.
    uint32_t tint_r = 255;
    /// @brief Green channel multiplier, 0 to 255.
    uint32_t tint_g = 255;
    /// @brief Blue channel multiplier, 0 to 255.
    uint32_t tint_b = 255;
  };

  /// @brief Fire, smoke, sparks, steam or an explosion at the entity's Transform3D.
  /// Particles fly along the entity's y axis, so turn the entity to aim them. They stay where they are in
  /// the world when the entity moves. Change any field while the game runs, or call
  /// Scene3D::burst_particles() to play the effect once from code. Games without a scene use
  /// ParticleEffect3D (particles_3d.hpp).
  struct ParticleEmitter3D {
    /// @brief The effect plays while this is on. With `loop` off it plays once each time this is turned
    /// on. Particles that are already flying finish when it is turned off.
    bool enabled = true;
    /// @brief The effect.
    ParticlePreset3D preset = ParticlePreset3D::Fire;
    /// @brief Keep going; false plays the effect once.
    bool loop = true;
    /// @brief How many particles, 0 to 4. Room for them is reserved when the scene loads, for this amount
    /// or 1, whichever is larger.
    float amount = 1;
    /// @brief Size of the whole effect, 0.01 to 100. The entity's scale does not change it.
    float size = 1;
    /// @brief How fast particles fly, 0 to 10.
    float speed = 1;
    /// @brief How long each particle lives, 0.1 to 10.
    float life = 1;
    /// @brief How solid the particles are, 0 to 1.
    float opacity = 1;
    /// @brief Use the two colours below instead of the effect's own.
    bool own_colors = false;
    /// @brief Red part of a new particle's colour, 0 to 255.
    uint32_t r = 255;
    /// @brief Green part of a new particle's colour, 0 to 255.
    uint32_t g = 255;
    /// @brief Blue part of a new particle's colour, 0 to 255.
    uint32_t b = 255;
    /// @brief Red part of the colour particles end with, 0 to 255.
    uint32_t end_r = 255;
    /// @brief Green part of the colour particles end with, 0 to 255.
    uint32_t end_g = 255;
    /// @brief Blue part of the colour particles end with, 0 to 255.
    uint32_t end_b = 255;
    /// @brief Start of the random numbers. The same seed always gives the same particles.
    uint32_t seed = 1;
  };

  /// @brief Plays a 3D effect file at the entity's Transform3D: particles, pictures, meshes, lights and sound made
  /// in the editor's VFX panel. Only `size` makes an effect larger; the scale of the entity and its parents does
  /// not. Call Scene3D::play_effect() to play it from code. Change any field but `asset` and `copies` while the
  /// game runs.
  struct Vfx3D {
    /// @brief Project-relative .vfx3d.json effect.
    char asset[path_field_size] = {};
    /// @brief The effect plays while this is on, and starts again each time it is turned on. Turned off, flying
    /// particles finish.
    bool playing = true;
    /// @brief How many of it may play at the same time, 1 to 8, for effects that code starts again and again.
    /// Room for them is reserved when the scene loads.
    uint32_t copies = 1;
    /// @brief Size of the whole effect, 0.01 to 100.
    float size = 1;
    /// @brief How many particles, 0 to 4. Room for them is reserved when the scene loads, for this amount or 1,
    /// whichever is larger.
    float amount = 1;
    /// @brief How fast it plays, 0 to 10. 0 holds it still.
    float speed = 1;
    /// @brief How solid it is, 0 to 1. It also dims the effect's lights.
    float opacity = 1;
    /// @brief Red part of a colour multiplied with the effect's own, 0 to 255.
    uint32_t r = 255;
    /// @brief Green part of that colour, 0 to 255.
    uint32_t g = 255;
    /// @brief Blue part of that colour, 0 to 255.
    uint32_t b = 255;
    /// @brief Start of the random numbers. The same seed always gives the same particles.
    uint32_t seed = 1;
  };

  /// @brief Scroll the textures of this entity's MeshRenderer3D on the simulation clock.
  struct UvScroll3D {
    /// @brief Horizontal scroll speed, in texture repeats per second; negative reverses direction.
    float scroll_u = 0;
    /// @brief Vertical scroll speed, in texture repeats per second; negative reverses direction.
    float scroll_v = 0;
  };

  /// @brief Plays a rig on this entity's MeshRenderer3D, so its mesh deforms instead of moving rigidly.
  /// The mesh must carry a `skin` array (see the rig-file guide); a mesh without one is refused,
  /// because there would be nothing to animate. The scene loads the skeleton and the clips with the
  /// scene, then advances one clip per update() and hands the posed vertices to the renderer: no
  /// file is read and no memory is allocated while the game runs. One rig per entity; an entity
  /// that needs two rigs needs two entities.
  /// The cost is per skinned vertex, not per bone - about 0.77 us a vertex at 1 GHz, so a character
  /// budgeted at 1,000 vertices costs 0.8 ms a frame (docs/3DPerformance.md).
  /// Scene3DStats::skinned_vertices reports what a frame actually paid for.
  struct Animator3D {
    /// @brief Project-relative .skel.json holding the bones the mesh's skin rows name.
    char skeleton[path_field_size] = {};
    /// @brief Project-relative .anim3d.json holding the clips this component can play.
    char animations[path_field_size] = {};
    /// @brief Clip to play, named in that file; empty holds the rig's rest pose.
    /// Live-mutable, so a game switches animation without a reload.
    char clip[string_field_size] = {};
    /// @brief Clip playback speed: 1 plays at authored speed, 0 freezes, negative plays backwards.
    float speed = 1;
    /// @brief Wrap to the start of the clip at the end; false plays once and holds the last keys.
    bool loop = true;
    /// @brief Animate at all. False stops the clock and leaves the mesh as it stands, which is
    /// cheaper than a frozen animation because the vertices are not rewritten.
    bool enabled = true;
    /// @brief Seconds over which a changed clip, or upper_clip, takes over from the pose on show. 0 cuts
    /// to it at once. The old clip keeps running while it fades. Set it before or with the new clip.
    float fade_seconds = 0;
    /// @brief Clip for the upper body only, so a character can aim while `clip` makes it run. It plays
    /// over `clip` on upper_bone and the bones below it; empty lets the whole body follow `clip`.
    char upper_clip[string_field_size] = {};
    /// @brief The bone where the upper body starts, named in the skeleton file: usually the first spine
    /// bone above the hips. Changing it while the game runs takes effect at once, without a fade.
    char upper_bone[string_field_size] = {};
    /// @brief Playback speed of upper_clip, like `speed`.
    float upper_speed = 1;
    /// @brief Start upper_clip again at its end; false plays it once and holds the last pose.
    bool upper_loop = true;
  };

  /// @brief Lets this entity's Animator3D character go limp, and says how its body falls.
  /// Turn `limp` on, from a trigger or any other game code, and the character drops from the pose its
  /// clip is in onto the scene's Collider3D shapes. Turn it off and it goes back to its clip. The other
  /// fields are read when the character drops, so a change shows at the next fall. To add a push, pass
  /// it to Scene3D::start_ragdoll, which uses this tuning. Needs an Animator3D on the same entity.
  struct Ragdoll3D {
    /// @brief The character is limp. Read every fixed step, and kept up to date when code starts or
    /// stops the ragdoll. On in a saved scene, the character falls as soon as the scene starts.
    bool limp = false;
    /// @brief Downward acceleration in metres per second squared. Lower it for a slow, floating fall.
    float gravity = 9.81f;
    /// @brief Share of the speed lost to the air per second. Higher falls more softly.
    float damping = .6f;
    /// @brief Grip on the floor and walls: 0 slides like ice, 1 hardly slides.
    float friction = .7f;
    /// @brief Collision radius of every joint in metres, or 0 to measure each limb from the mesh.
    float radius = 0;
    /// @brief The body comes to rest once every joint is slower than this, in metres per second.
    float rest_speed = .06f;
    /// @brief Seconds after which the body rests wherever it is, even if it is still moving.
    float max_seconds = 8;
    /// @brief The collision categories the body lands on, one bit per category. The default is all of them.
    uint32_t collision_mask = UINT32_MAX;
    /// @brief How far a hit spreads over the body, in metres. Around 1.5 topples a person hit in the
    /// chest; 0 pushes the whole body alike, so it slides.
    float impulse_radius = 0;
  };

  /// @brief Puts this entity in one specific Zone3D rather than in the zone it stands in.
  /// Use it for geometry that straddles a wall, or for an actor that keeps the room it
  /// came from lit as it walks through a doorway. Omitted, a drawn entity belongs to the
  /// zone its position falls inside, and an entity outside every zone stays always drawn -
  /// which is what keeps a scene with no zones at all behaving exactly as it does today.
  struct ZoneMember3D {
    /// @brief The zone to draw with; invalid means unzoned and always drawn.
    Entity zone{};
  };
  /** @var ZoneMember3D::zone
      @brief Zone this entity belongs to. */

  /// @brief A light resolved to world space, ready for the renderer.
  struct Light3DValue {
    /// @brief Directional, point or spot.
    LightKind3D kind = LightKind3D::Directional;
    /// @brief World position, and the unit direction a directional or spot light shines along.
    Vec3D position{}, direction{0, 0, -1};
    /// @brief Light colour.
    Color3D color{};
    /// @brief Brightness multiplier, and a point or spot light's reach in world units.
    float intensity = 1, range = 10;
    /// @brief Contribute light at all.
    bool enabled = true;
    /// @brief Ground shadow settings.
    DirectionalShadow3DValue shadows{};
    /// @brief Scene-wide ambient level from 0 to 2; a directional light's applies to the whole scene.
    float ambient = default_ambient3d;
    /// @brief Width of a spot light's cone in degrees, and how much of it fades toward the edge, from 0 to 1.
    float angle = 40, softness = .5f;
  };
  /** @var Light3DValue::direction
      @brief Unit direction a directional or spot light shines along. */
  /** @var Light3DValue::range
      @brief A point or spot light's reach in world units. */
  /** @var Light3DValue::softness
      @brief How much of a spot light's cone fades toward its edge, from 0 to 1. */

  // These helpers allocate nothing and do not depend on a renderer session.
  // Failure never changes an output value.
  /// @brief Check a Transform3D for values the renderer cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_transform3d(const Transform3D &value) noexcept;
  /// @brief Check a MeshRenderer3D for values the renderer cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_mesh_renderer3d(const MeshRenderer3D &value) noexcept;
  /// @brief Check a Camera3D for values the renderer cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_camera3d(const Camera3D &value) noexcept;
  /// @brief Check a Light3D for values the renderer cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_light3d(const Light3D &value) noexcept;
  /// @brief Check a Motion3D for values the renderer cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_motion3d(const Motion3D &value) noexcept;
  /// @brief Check a Sprite3D for values the renderer cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_sprite3d(const Sprite3D &value) noexcept;
  /// @brief Check a Ui3D for values the renderer cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_ui3d(const Ui3D &value) noexcept;
  /// @brief Check a Zone3D for values the visibility pass cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_zone3d(const Zone3D &value) noexcept;
  /// @brief Check a Portal3D for values the visibility pass cannot use.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_portal3d(const Portal3D &value) noexcept;
  /// @brief Check a Lod3D for values the scene cannot swap between.
  /// Two thresholds that are not ordered would make the farther mesh the nearer one.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_lod3d(const Lod3D &value) noexcept;
  /// @brief Check a ParticleEmitter3D for values that cannot be played.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_particle_emitter3d(const ParticleEmitter3D &value) noexcept;
  /// @brief The effect settings (particle_settings_3d.hpp) of a valid ParticleEmitter3D.
  /// @param value The component.
  /// @return The settings.
  ParticleSettings3D to_particle_settings3d(const ParticleEmitter3D &value) noexcept;
  /// @brief Check a Vfx3D for values that cannot be played.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_vfx3d(const Vfx3D &value) noexcept;
  /// @brief Check a Decal3D for values the renderer cannot draw.
  /// The size and coverage rules are the billboard rules every other quad surface uses.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_decal3d(const Decal3D &value) noexcept;
  /// @brief Check that both texture scroll speeds are finite and bounded.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_uvscroll3d(const UvScroll3D &value) noexcept;
  /// @brief Check finite and bounded 3D post-effect settings.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_post_fx3d(const PostFx3D &value) noexcept;
  /// @brief Check a Sky3D for values that cannot be drawn.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_sky3d(const Sky3D &value) noexcept;
  /// @brief Check a Fog3D for values that cannot be drawn.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_fog3d(const Fog3D &value) noexcept;
  /// @brief Check a Weather3D for values that cannot be drawn.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_weather3d(const Weather3D &value) noexcept;
  /// @brief Check a LightBeam3D for values that cannot be drawn.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_light_beam3d(const LightBeam3D &value) noexcept;
  /// @brief Check a Water3D for values that cannot be drawn.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_water3d(const Water3D &value) noexcept;
  /// @brief Check a RoundShadow3D for values that cannot be drawn.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_round_shadow3d(const RoundShadow3D &value) noexcept;
  /// @brief Validate an emitter's project path, range and gain.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_audio_emitter3d(const AudioEmitter3D &value) noexcept;
  /// @brief Validate an audio zone's occlusion gain.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_audio_zone3d(const AudioZone3D &value) noexcept;
  /// @brief Check a CameraRig3D for values a view cannot be built from.
  /// A pitch window that crosses over, or a negative pivot distance, would put the eye somewhere the
  /// maths cannot aim at; the angles are authored in degrees because that is what an author thinks in.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_camerarig3d(const CameraRig3D &value) noexcept;
  /// @brief Check an Animator3D for values the scene cannot play.
  /// Both rig files are required: a skeleton with no clips has nothing to play, and clips with no
  /// skeleton have nothing to play them on.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_animator3d(const Animator3D &value) noexcept;
  /// @brief Check a Ragdoll3D for values a body cannot fall with.
  /// @param value The component.
  /// @return nullptr when valid, else a static message naming the problem.
  const char *validate_ragdoll3d(const Ragdoll3D &value) noexcept;
  /// @brief Half-extents of a Zone3D box placed at a world pose, scaled like the pose.
  /// A zone's box is axis-aligned, so its rotation does not turn the box; only position
  /// and scale move and size it.
  /// @param pose The zone entity's world pose.
  /// @param source The component.
  /// @param min_x Receives the low corner.
  /// @param min_y Receives the low corner.
  /// @param min_z Receives the low corner.
  /// @param max_x Receives the high corner.
  /// @param max_y Receives the high corner.
  /// @param max_z Receives the high corner.
  /// @return nullptr on success, else the validation message.
  const char *to_zone3d_bounds(const Transform3D &pose, const Zone3D &source,
                               float &min_x, float &min_y, float &min_z,
                               float &max_x, float &max_y, float &max_z) noexcept;
  /// @brief Scale a quaternion to unit length in place.
  /// @param x Quaternion x; updated.
  /// @param y Quaternion y; updated.
  /// @param z Quaternion z; updated.
  /// @param w Quaternion w; updated.
  /// @return false, leaving the values unchanged, for a zero or non-finite quaternion.
  bool normalize_quaternion3d(float &x, float &y, float &z, float &w) noexcept;
  /// @brief Convert a component to the renderer's pose value.
  /// @param source The component.
  /// @param output Receives the pose with a normalised rotation.
  /// @return nullptr on success, else the validation message.
  const char *to_transform3d_value(const Transform3D &source, Transform3DValue &output) noexcept;
  /// @brief Convert a camera component and its pose to the renderer's camera value.
  /// @param pose The camera entity's world pose.
  /// @param source The component.
  /// @param output Receives the camera.
  /// @return nullptr on success, else the validation message.
  const char *to_camera3d_value(const Transform3D &pose, const Camera3D &source, Camera3DValue &output) noexcept;
  /// @brief Convert a light component and its pose to a world-space light.
  /// @param pose The light entity's world pose.
  /// @param source The component.
  /// @param output Receives the light.
  /// @return nullptr on success, else the validation message.
  const char *to_light3d_value(const Transform3D &pose, const Light3D &source, Light3DValue &output) noexcept;
}
