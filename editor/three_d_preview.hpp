#pragma once

#ifndef __EMSCRIPTEN__
#include <filesystem>
#include <cstdint>
#include <memory>
#include <string_view>

struct SDL_Renderer;

namespace editor {
  class Project;
  class ScenePreview;

  struct ThreeDFrameTiming { uint64_t raster_us=0, upload_us=0; uint32_t passes=0; };
  // One owner per editor/project; retained views share a single Scene3D session.
  class ThreeDPreviewContext {
  public:
    explicit ThreeDPreviewContext(SDL_Renderer *renderer);
    ~ThreeDPreviewContext();
    ThreeDPreviewContext(const ThreeDPreviewContext &) = delete;
    ThreeDPreviewContext &operator=(const ThreeDPreviewContext &) = delete;

    // Call at the start of an ImGui frame, before any panel queues textures.
    void finish_frame();
    ThreeDFrameTiming frame_timing() const noexcept;
    // Explicit asset-generation refresh and SDL device-reset invalidation.
    void invalidate(bool textures = false);
    // Real mesh descriptor preview, orbit/pan/dolly/frame and diagnostics.
    void draw_mesh(const Project &project, std::string_view descriptor);
    // Includes retained scene sources and mesh -> material -> texture dependencies.
    bool depends_on(const std::filesystem::path &file) const;
    void forget_mesh(std::string_view descriptor);

  private:
    friend class ScenePreview;
    void forget_scene(const ScenePreview *scene);
    struct Impl;
    std::unique_ptr<Impl> impl_;
  };
}
#endif
