// Compiled once per render size, with that size's BLIT3D_VARIANT; see three_d_variant.hpp.
#include "three_d_variant.hpp"

#ifndef BLIT3D_VARIANT
#error three_d_variant_size.cpp must be compiled through a BlitScene3D_<size> library
#endif

namespace editor {
  namespace {
    class Scene final : public PreviewScene3D {
    public:
      explicit Scene(std::shared_ptr<sdk::Scene3DSession> session) : scene_(std::move(session)) {}
      bool prepare(const sdk::SceneDocument &document, std::shared_ptr<sdk::ProjectAssets> assets,
                   sdk::SceneError &error) override {
        return scene_.prepare(document, std::move(assets), error, false);
      }
      void finish(bool success) noexcept override { scene_.finish(success); }
      bool render(blit::Surface &surface, sdk::Error3D &error, const sdk::Camera3DValue *navigation_camera) override {
        return scene_.render(surface, error, navigation_camera);
      }
      bool preview_transform(uint32_t document_index, const sdk::Transform3DValue &value,
                             sdk::Error3D &error) noexcept override {
        return scene_.preview_transform(document_index, value, error);
      }
      bool preview_particles(uint32_t elapsed_ms) noexcept override { return scene_.preview_particles(elapsed_ms); }
      bool preview_rig(uint32_t document_index, sdk::PreviewRig3D &output) noexcept override {
        return scene_.preview_rig(document_index, output);
      }
      bool preview_effect(uint32_t document_index, uint32_t time_ms) noexcept override { return scene_.preview_effect(document_index, time_ms); }
      EffectCounts3D effect_counts() const noexcept override {
        const auto stats = scene_.stats();
        return {stats.particles, stats.session.particle_pixels, stats.session.particle_image_pixels, stats.effect_triangles};
      }
      bool world_transform(uint32_t document_index, sdk::Affine3D &output) const noexcept override {
        return scene_.world_transform(document_index, output);
      }
      bool parent_transform(uint32_t document_index, sdk::Affine3D &output) const noexcept override {
        return scene_.parent_transform(document_index, output);
      }
      bool pick(const sdk::Camera3DValue &camera, float x, float y, uint16_t width, uint16_t height,
                sdk::ScenePick3D &hit, sdk::Error3D &error) const noexcept override {
        return scene_.pick(camera, x, y, width, height, hit, error);
      }
      bool billboard_corners(uint32_t document_index, sdk::SceneBillboardKind3D kind, const sdk::Camera3DValue &camera,
                             sdk::Vec3D *output) const noexcept override {
        return scene_.billboard_corners(document_index, kind, camera, output);
      }
      size_t zone_debug(const sdk::Camera3DValue *camera, sdk::ZoneDebug3D *output, size_t capacity) const noexcept override {
        return scene_.zone_debug(camera, output, capacity);
      }

    private:
      sdk::Scene3D scene_;
    };

    class Session final : public PreviewSession3D {
    public:
      explicit Session(bool mipmaps) {
        sdk::Scene3DConfig config;
        config.renderer.mipmaps = mipmaps;
        session_ = sdk::Scene3D(config).session();
      }
      sdk::RenderProfile3D size() const noexcept override {
        return {sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height()};
      }
      std::unique_ptr<PreviewScene3D> create_scene() override { return std::make_unique<Scene>(session_); }
      const char *error_text(sdk::Error3D error) const noexcept override { return sdk::error_text(error); }

    private:
      // A Scene3D creates the session; its renderer starts on the first prepare.
      std::shared_ptr<sdk::Scene3DSession> session_;
    };
  }

  namespace BLIT3D_VARIANT {
    std::unique_ptr<PreviewSession3D> create_preview_session3d(bool mipmaps) { return std::make_unique<Session>(mipmaps); }
  }
}
