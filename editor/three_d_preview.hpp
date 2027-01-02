#pragma once

#ifndef __EMSCRIPTEN__
#include "vfx3d_preview.hpp"
#include "../libs/world/render_profile.hpp"

#include <filesystem>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

struct SDL_Renderer;

namespace editor {
  class Project;
  class ScenePreview;
  class RunningRagdolls;

  /// @brief Time spent rendering 3D previews in the last frame, for the performance overlay.
  struct ThreeDFrameTiming {
    /// Microseconds rasterizing, and uploading pixels to textures.
    uint64_t raster_us=0, upload_us=0;
    /// Number of views rendered.
    uint32_t passes=0;
  };
  /// @brief Renders every 3D view in the editor: mesh previews and 3D scene viewports.
  ///
  /// One owner per editor and project; retained views share a single Scene3D session.
  class ThreeDPreviewContext {
  public:
    /// @param renderer Renderer that owns the view textures.
    explicit ThreeDPreviewContext(SDL_Renderer *renderer);
    ~ThreeDPreviewContext();
    ThreeDPreviewContext(const ThreeDPreviewContext &) = delete;
    ThreeDPreviewContext &operator=(const ThreeDPreviewContext &) = delete;

    /// @brief Releases views not drawn last frame. Call at the start of an ImGui frame, before any panel queues
    /// textures.
    void finish_frame();
    /// @brief Rendering time of the last frame.
    /// @return Timing totals.
    ThreeDFrameTiming frame_timing() const noexcept;
    /// @brief Chooses the render size of every 3D view for this editor session.
    ///
    /// A change takes effect at once: views release their renderer resources and prepare again at the new size,
    /// keeping the project's loaded assets.
    /// @param size One of sdk::render_profiles3d, or 0x0 (Auto) to follow the open project's saved 3D resolution.
    void set_viewport_size(sdk::RenderProfile3D size);
    /// @brief The size chosen with set_viewport_size().
    /// @return The size, or 0x0 for Auto.
    sdk::RenderProfile3D viewport_size() const noexcept;
    /// @brief Draws the View menu's "Viewport resolution" submenu: Auto and every compiled size, applied live.
    /// @param project Open project, whose saved 3D resolution Auto follows.
    void draw_viewport_size_menu(const Project &project);
    /// @brief Lists the project's meshes, materials, images, sprites and layouts again on next use, after files were added,
    /// renamed or removed. Loaded assets stay.
    void refresh_file_lists();
    /// @brief Reloads assets and file lists on next use, after files changed.
    /// @param textures Also recreate every texture, after an SDL render device reset.
    void invalidate(bool textures = false);
    /// @brief Draws a mesh descriptor preview with orbit, pan, dolly and frame controls, and its diagnostics.
    /// @param project Open project.
    /// @param descriptor Project-relative .mesh.json.
    void draw_mesh(const Project &project, std::string_view descriptor);
    /// @brief Draws an effect file with the game's renderer in the rest of the window, with orbit, pan and dolly.
    /// @param project Open project.
    /// @param effect What to show.
    /// @return Its cost and problem.
    EffectResult3D draw_effect(const Project &project, const EffectView3D &effect);
    /// @brief Drops an effect's view, after its tab closed.
    /// @param path Project-relative .vfx3d.json.
    void forget_effect(std::string_view path);
    /// @brief Reports whether any retained view uses a file, so the file is not deleted under it.
    ///
    /// Includes retained scene sources and mesh -> material -> texture dependencies.
    /// @param file Absolute path.
    /// @return True when a view depends on the file.
    bool depends_on(const std::filesystem::path &file) const;
    /// @brief Drops a mesh preview's retained state, after its tab closed.
    /// @param descriptor Project-relative .mesh.json.
    void forget_mesh(std::string_view descriptor);
    /// @brief The inspector's Drop and Stand up requests, for the editor to send to the running game.
    /// @return The queue; lives as long as this context.
    RunningRagdolls &running_ragdolls();

  private:
    friend class ScenePreview;
    void forget_scene(const ScenePreview *scene);
    struct Impl;
    std::unique_ptr<Impl> impl_;
  };
}
#endif
