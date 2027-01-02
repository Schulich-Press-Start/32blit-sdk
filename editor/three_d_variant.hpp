#pragma once

/// @file three_d_variant.hpp
/// @brief Runtime choice between the 3D render sizes compiled into the editor.
///
/// The 3D renderer's size is fixed when it is compiled, so the editor links one copy of the
/// size-dependent 3D runtime for each of sdk::render_profiles3d (see libs/three_d/render_variant.hpp).
/// Editor code is compiled once and reaches those copies only through the interfaces here;
/// three_d_variant_size.cpp implements them once per size.

#include "../libs/game_scene/scene_3d.hpp"
#include "../libs/world/render_profile.hpp"

#include <cstddef>
#include <memory>
#include <string_view>

namespace editor {
  /// @brief What the effects of a view show; see PreviewScene3D::effect_counts().
  struct EffectCounts3D {
    /// Live particles of all effects, and what was drawn of them.
    uint32_t particles = 0, pixels = 0;
    /// The part of `pixels` that images and meshes cover.
    uint32_t image_pixels = 0;
    size_t triangles = 0;
  };

  /// @brief One authoring view of a 3D scene, drawn by one compiled render size.
  ///
  /// Each operation forwards to the same-named sdk::Scene3D operation; see it for the full contract.
  class PreviewScene3D {
  public:
    virtual ~PreviewScene3D() = default;
    /// @brief Stage a scene for authoring; it need not contain a camera.
    /// @param document The scene to stage.
    /// @param assets Asset service for the scene's project. Its loaded assets do not depend on the render size.
    /// @param error Receives the reason on failure.
    /// @return False, with nothing staged, on failure.
    virtual bool prepare(const sdk::SceneDocument &document, std::shared_ptr<sdk::ProjectAssets> assets,
                         sdk::SceneError &error) = 0;
    /// @brief Publish the staged scene, or drop it.
    /// @param success True to make the staged scene active.
    virtual void finish(bool success) noexcept = 0;
    /// @brief Draw the active scene.
    /// @param surface RGB565 target of exactly the session's width() x height().
    /// @param error Receives the reason on failure.
    /// @param navigation_camera The editor camera to draw from, or null for the scene's own.
    /// @return False when nothing could be drawn.
    virtual bool render(blit::Surface &surface, sdk::Error3D &error, const sdk::Camera3DValue *navigation_camera) = 0;
    /// @brief Show an object at a pose without editing the document.
    /// @param document_index Object index in the document.
    /// @param value The pose to show.
    /// @param error Receives the reason on failure.
    /// @return False when the object cannot be previewed.
    virtual bool preview_transform(uint32_t document_index, const sdk::Transform3DValue &value,
                                   sdk::Error3D &error) noexcept = 0;
    /// @brief Play the scene's particle effects for a while.
    /// @param elapsed_ms Time since the last call in milliseconds.
    /// @return True when the scene has an effect, so it must be drawn again.
    virtual bool preview_particles(uint32_t elapsed_ms) noexcept = 0;
    /// @brief Reach the animation player of an Animator3D character, to show it in any pose.
    /// @param document_index Object index in the document.
    /// @param output Receives the character; valid until the next finish().
    /// @return False for an object without a working Animator3D.
    virtual bool preview_rig(uint32_t document_index, sdk::PreviewRig3D &output) noexcept = 0;
    /// @brief Show an entity's effect file at a moment; see sdk::Scene3D::preview_effect().
    /// @param document_index Object index in the document.
    /// @param time_ms Time since the effect started.
    /// @return False when the object has no effect.
    virtual bool preview_effect(uint32_t document_index, uint32_t time_ms) noexcept = 0;
    /// @brief What the scene's effects had in the last rendered frame.
    /// @return Live particles, covered pixels and see-through triangles.
    virtual EffectCounts3D effect_counts() const noexcept = 0;
    /// @brief An object's world transform.
    /// @param document_index Object index in the document.
    /// @param output Receives the transform; unchanged on failure.
    /// @return False for an unknown or untransformed object.
    virtual bool world_transform(uint32_t document_index, sdk::Affine3D &output) const noexcept = 0;
    /// @brief The world transform of an object's parent; identity for a root object.
    /// @param document_index Object index in the document.
    /// @param output Receives the transform; unchanged on failure.
    /// @return False for an unknown or untransformed object.
    virtual bool parent_transform(uint32_t document_index, sdk::Affine3D &output) const noexcept = 0;
    /// @brief The nearest object under a point of a viewport.
    /// @param camera The camera to cast from.
    /// @param x Viewport x in pixels.
    /// @param y Viewport y in pixels.
    /// @param width Viewport width in pixels.
    /// @param height Viewport height in pixels.
    /// @param hit Receives the nearest hit.
    /// @param error Receives the reason when picking failed.
    /// @return True on a hit.
    virtual bool pick(const sdk::Camera3DValue &camera, float x, float y, uint16_t width, uint16_t height,
                      sdk::ScenePick3D &hit, sdk::Error3D &error) const noexcept = 0;
    /// @brief The four world-space corners of an object's sprite, UI panel, decal, light beam or water, as
    /// drawn for `camera`.
    /// @param document_index Object index in the document.
    /// @param kind Which surface.
    /// @param camera The camera it faces.
    /// @param output Receives four corners.
    /// @return False when the object has no such surface.
    virtual bool billboard_corners(uint32_t document_index, sdk::SceneBillboardKind3D kind,
                                   const sdk::Camera3DValue &camera, sdk::Vec3D *output) const noexcept = 0;
    /// @brief The Zone3D boxes and Portal3D openings of this view, for the debug overlay.
    /// @param camera The camera to ask for, or null for the last rendered frame's decision.
    /// @param output Receives up to capacity entries.
    /// @param capacity Entries `output` can hold.
    /// @return How many were written.
    virtual size_t zone_debug(const sdk::Camera3DValue *camera, sdk::ZoneDebug3D *output, size_t capacity) const noexcept = 0;
  };

  /// @brief A renderer session at one compiled size; every scene it creates shares its renderer.
  ///
  /// Only one session may hold a renderer at a time: destroy every scene and then the session before creating
  /// another. The renderer itself starts with the first prepared scene.
  class PreviewSession3D {
  public:
    virtual ~PreviewSession3D() = default;
    /// @brief The compiled render size this session draws at.
    /// @return Width and height in pixels.
    virtual sdk::RenderProfile3D size() const noexcept = 0;
    /// @brief Create an empty view sharing this session's renderer. It must not outlive the session.
    /// @return The view.
    virtual std::unique_ptr<PreviewScene3D> create_scene() = 0;
    /// @brief Describe a renderer error.
    /// @param error The error.
    /// @return A static English string.
    virtual const char *error_text(sdk::Error3D error) const noexcept = 0;
  };

  /// @brief Start a session at one of sdk::render_profiles3d.
  /// @param size Width and height in pixels.
  /// @param mipmaps Whether meshes use smaller copies of their textures far away; fixed for the session.
  /// @return The session, or null for any other size.
  std::unique_ptr<PreviewSession3D> create_preview_session3d(sdk::RenderProfile3D size, bool mipmaps = false);

  /// @brief The size Auto previews a project without a saved 3D resolution at: the SDK's configured build size.
  /// @return One of sdk::render_profiles3d.
  sdk::RenderProfile3D default_preview_size3d() noexcept;

  /// @brief Read a viewport size option, such as the --viewport-res command-line value.
  /// @param text "auto", or WIDTHxHEIGHT naming one of sdk::render_profiles3d.
  /// @param size Receives the size, or 0x0 for auto; unchanged on failure.
  /// @return False when the text names neither.
  bool parse_preview_size3d(std::string_view text, sdk::RenderProfile3D &size);
}
