#include "three_d_variant.hpp"

#include <iterator>

// The build generates one BLIT_EDITOR_RENDER_VARIANT(namespace, width, height) line per compiled size,
// smallest first; each names the namespace three_d_variant_size.cpp put that size's entry point in.
#define BLIT_EDITOR_RENDER_VARIANT(name, width, height) \
  namespace editor::name { std::unique_ptr<PreviewSession3D> create_preview_session3d(bool mipmaps); }
#include "three_d_variant_list.inc"
#undef BLIT_EDITOR_RENDER_VARIANT

namespace editor {
  namespace {
    constexpr sdk::RenderProfile3D sizes[] = {
#define BLIT_EDITOR_RENDER_VARIANT(name, width, height) {width, height},
#include "three_d_variant_list.inc"
#undef BLIT_EDITOR_RENDER_VARIANT
    };
    std::unique_ptr<PreviewSession3D> (*const factories[])(bool) = {
#define BLIT_EDITOR_RENDER_VARIANT(name, width, height) &name::create_preview_session3d,
#include "three_d_variant_list.inc"
#undef BLIT_EDITOR_RENDER_VARIANT
    };
    constexpr bool compiles_every_profile() {
      if(std::size(sizes) != sdk::render_profiles3d.size()) return false;
      for(size_t i = 0; i < std::size(sizes); ++i)
        if(sizes[i].width != sdk::render_profiles3d[i].width || sizes[i].height != sdk::render_profiles3d[i].height)
          return false;
      return true;
    }
    // Any project, and the user, may pick any supported resolution, so the editor needs a copy of each.
    static_assert(compiles_every_profile(), "the editor must compile every sdk::render_profiles3d size, in order");
  }

  sdk::RenderProfile3D default_preview_size3d() noexcept {
    return {BLIT_EDITOR_DEFAULT_RENDER_WIDTH, BLIT_EDITOR_DEFAULT_RENDER_HEIGHT};
  }

  std::unique_ptr<PreviewSession3D> create_preview_session3d(sdk::RenderProfile3D size, bool mipmaps) {
    for(size_t i = 0; i < std::size(sizes); ++i)
      if(sizes[i].width == size.width && sizes[i].height == size.height) return factories[i](mipmaps);
    return nullptr;
  }

  bool parse_preview_size3d(std::string_view text, sdk::RenderProfile3D &size) {
    if(text == "auto") {size = {};return true;}
    for(const auto candidate : sdk::render_profiles3d)
      if(text == sdk::render_profile3d_key(candidate)) {size = candidate;return true;}
    return false;
  }
}
